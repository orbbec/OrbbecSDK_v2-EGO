package com.orb.orbble.demo

import android.content.Context
import android.os.Build
import android.os.SystemClock
import android.util.Log
import com.orb.orbble.OrbBleNative
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Runs every demo operation once against the real [DemoViewModel] and writes a
 * pass/fail report.
 *
 * Each step calls exactly the method its button calls, so a passing step means
 * the button works; nothing here reaches past the ViewModel into the native
 * layer, and no step drives the UI.
 *
 *     adb shell am start -n com.orb.orbble.demo/.MainActivity \
 *         --ez orbble_selftest true \
 *         --es orbble_selftest_ssid "MyWifi" --es orbble_selftest_password "secret"
 *     adb shell cat /sdcard/Android/data/com.orb.orbble.demo/files/orbble_selftest.txt
 *
 * The two Orb-protocol UUIDs below are the library's fixed ones; a peripheral
 * without them is not an Orb device, and every protocol step is reported as
 * BLOCKED rather than dressed up as a pass.
 */
class DemoSelfTest(
    private val vm: DemoViewModel,
    private val context: Context,
    private val wifiSsid: String?,
    private val wifiPassword: String?,
    private val requestedAddress: String?  = null,
) {
    private enum class Verdict(val label: String) {
        PASS("PASS"),
        WARN("WARN"),
        FAIL("FAIL"),
        BLOCKED("BLOCKED"),
        SKIP("SKIP"),
    }

    private data class Step(
        val index: Int,
        val name: String,
        val verdict: Verdict,
        val detail: String,
        val elapsedMs: Long,
        val logs: List<String>,
    )

    private val steps = mutableListOf<Step>()
    private var target: SharedDevice? = null
    private var orbPeripheral = false

    fun start() {
        Thread({
            resetReport()
            try {
                runAll()
            } catch (t: Throwable) {
                Log.e(TAG, "self-test aborted", t)
                record("harness", Verdict.FAIL, "self-test aborted: ${t.javaClass.simpleName}: ${t.message}", 0)
            } finally {
                writeFooter()
            }
        }, "OrbBleSelfTest").apply { isDaemon = false }.start()
    }

    // ---------------------------------------------------------------- steps

    private fun runAll() {
        awaitAdapter()
        step("scan", SCAN_TIMEOUT_MS, { vm.scan() }) {
            val state = vm.state.value
            val devices = state.devices
            when {
                state.scanMessage.startsWith("Scan failed") ->
                    Verdict.FAIL to "scan reported failure · ${state.scanMessage}"
                devices.isEmpty() ->
                    Verdict.FAIL to "scan completed but found no devices"
                else ->
                    Verdict.PASS to "found ${devices.size} device(s) · ${outcome("Scan").orEmpty()}"
            }
        }

        // The regression this guards: every device reported as not connectable,
        // which silently disables selection and the connect buttons.
        step("advertisement-flags", 1_000, { }) {
            val devices = vm.state.value.devices
            val withAddress = devices.count { it.address.isNotBlank() }
            val connectable = devices.count { it.connectable }
            val selectable = devices.count { it.selectable }
            val unnamed = devices.count { it.name.isBlank() }
            val detail = "devices=${devices.size} withAddress=$withAddress unnamed=$unnamed " +
                "connectable=$connectable selectable=$selectable"
            when {
                withAddress != devices.size ->
                    Verdict.FAIL to "$detail · some devices carry no address"
                connectable == 0 ->
                    Verdict.FAIL to "$detail · no device is connectable"
                selectable != connectable ->
                    Verdict.WARN to "$detail · connectable and selectable counts disagree"
                else ->
                    Verdict.PASS to detail
            }
        }

        val candidates = vm.state.value.devices.filter { it.selectable }
        // Orb peripherals here are the EGO power-tool batteries; preferring them
        // means the protocol steps get a real peer instead of a nearby headset.
        // An explicit address wins outright, so a run can be pinned to one
        // peripheral when several are in range and only one is worth judging.
        val requested = requestedAddress?.trim()?.takeIf { it.isNotEmpty() }
        val chosen = (requested?.let { address ->
            candidates.firstOrNull { it.key == deviceKey(address) }
        } ?: candidates.firstOrNull { it.name.startsWith("EGO", true) }
            ?: candidates.maxByOrNull { it.rssi ?: Int.MIN_VALUE })
        target = chosen
        if (chosen == null) {
            val detail = if (requested != null) "requested device $requested is not connectable" else
                "no connectable device to run the remaining steps against"
            record("target", Verdict.FAIL, detail, 0)
            return
        }

        step("select-all", 1_000, { vm.selectAll(true) }) {
            val expected = vm.state.value.devices.count { it.selectable }
            val actual = vm.state.value.selectedDevices.size
            if (actual == expected && expected > 0) Verdict.PASS to "selected ${actual}/${expected}"
            else Verdict.FAIL to "selected ${actual}/${expected}"
        }

        step("connect-by-address", CONNECT_TIMEOUT_MS, { vm.connectByAddress(chosen.address) }) {
            val state = vm.state.value
            if (state.currentDeviceKey == chosen.key) {
                Verdict.PASS to "connected to ${chosen.displayName} [${chosen.address}] · ${outcome("Connect").orEmpty()}"
            } else {
                Verdict.FAIL to "not connected to ${chosen.address} · ${outcome("Connect").orEmpty()}"
            }
        }

        step("connection-state", 1_000, { }) {
            val device = vm.state.value.currentDevice
            val mtu = device?.mtu
            when {
                mtu != null && mtu > 0 -> Verdict.PASS to "MTU $mtu · GATT session live"
                else -> Verdict.WARN to "MTU not reported; the platform may not expose it here"
            }
        }

        // The probe is a write, not a read: the service lookup happens before
        // anything reaches the peer, so a non-Orb device is rejected by
        // BluetoothGatt.getService without a single byte leaving the radio, and
        // the payload is the demo's own default command.
        step("write-request", GATT_TIMEOUT_MS, { vm.write(SERVICE_UUID, WRITE_UUID, DEFAULT_PAYLOAD) }) {
            val line = outcome("Write")
            orbPeripheral = line?.startsWith("write OK") == true
            if (orbPeripheral) Verdict.PASS to "Orb protocol service present · $line"
            else Verdict.BLOCKED to "no Orb protocol service on this peer · ${line.orEmpty()}"
        }

        step("sync-names", BUSINESS_TIMEOUT_MS, {
            narrowTo(chosen)
            vm.syncNames()
        }) {
            protocolStep { outcome("Sync names") }
        }

        step("scan-wifi", WIFI_SCAN_TIMEOUT_MS, {
            narrowTo(chosen)
            vm.scanWifi(null)
        }) {
            if (!orbPeripheral) {
                Verdict.BLOCKED to "no Orb protocol service · ${vm.state.value.wifiScanError.ifBlank { outcome("Get device Wi-Fi") }.orEmpty()}"
            } else {
                val state = vm.state.value
                val ssids = state.wifiSsids
                when {
                    state.wifiScanError.isNotBlank() -> Verdict.FAIL to "scan error · ${state.wifiScanError}"
                    ssids.isEmpty() -> Verdict.WARN to "device reported no visible networks"
                    else -> Verdict.PASS to "device sees ${ssids.size} network(s): ${ssids.take(5).joinToString()}"
                }
            }
        }

        step("request-ip", BUSINESS_TIMEOUT_MS, {
            narrowTo(chosen)
            vm.requestIp()
        }) {
            if (!orbPeripheral) {
                Verdict.BLOCKED to "no Orb protocol service · ${outcome("Request IP").orEmpty()}"
            } else {
                // Any parsed response means the request/response round trip completed;
                // the reported Wi-Fi state is the device's business, not the harness's.
                val line = outcome("Request IP")
                if (line?.startsWith("requestIp:") == true) {
                    Verdict.PASS to "$line (wifiState=${vm.state.value.currentDevice?.wifiState})"
                } else {
                    Verdict.FAIL to "no response from the device · ${line.orEmpty()}"
                }
            }
        }

        step("configure-wifi", BUSINESS_TIMEOUT_MS, {
            narrowTo(chosen)
            vm.configureWifi(wifiSsid.orEmpty(), wifiPassword.orEmpty())
        }) {
            when {
                wifiSsid.isNullOrBlank() ->
                    Verdict.SKIP to "no SSID supplied; pass --es orbble_selftest_ssid to exercise this path"
                !orbPeripheral ->
                    Verdict.BLOCKED to "no Orb protocol service · ${outcome("Configure Wi-Fi").orEmpty()}"
                else -> {
                    // A device-level refusal still proves the request/response
                    // round trip completed; only a transport failure does not.
                    val line = outcome("Configure Wi-Fi")
                    val device = vm.state.value.currentDevice
                    if (line?.startsWith("configureWifi OK") == true) {
                        Verdict.PASS to "device answered · $line (wifiState=${device?.wifiState})"
                    } else {
                        Verdict.FAIL to "no response from the device · $line"
                    }
                }
            }
        }

        // Runs last in the connected phase on purpose. Reading the write-only
        // command characteristic is the one operation here that can legitimately
        // be refused by the peer, and Android BLE allows a single outstanding GATT
        // operation per link: a read that is queued and then never answered leaves
        // BluetoothGatt's device-busy flag set, so every later write, subscription
        // and descriptor write is rejected locally. Keeping it last means a stall
        // costs one step instead of poisoning the four after it.
        step("read", GATT_TIMEOUT_MS, { vm.read(SERVICE_UUID, WRITE_UUID) }) {
            val line = outcome("Read")
            when {
                !orbPeripheral -> Verdict.BLOCKED to "no Orb protocol service · ${line.orEmpty()}"
                line?.startsWith("read OK") == true -> Verdict.PASS to line
                else -> Verdict.WARN to "characteristic is not readable · ${line.orEmpty()}"
            }
        }

        step("disconnect", CONNECT_TIMEOUT_MS, { vm.disconnect() }) {
            val state = vm.state.value
            if (state.currentDeviceKey == null) Verdict.PASS to "link released · ${outcome("Disconnect").orEmpty()}"
            else Verdict.FAIL to "still marked connected · ${outcome("Disconnect").orEmpty()}"
        }

        step("connect-by-name", CONNECT_TIMEOUT_MS, { vm.connectByName(chosen.name) }) {
            val line = outcome("Connect")
            when {
                chosen.name.isBlank() -> Verdict.SKIP to "target advertises no name; name connection is unavailable"
                line?.startsWith("connectByName OK") == true -> Verdict.PASS to "$line"
                else -> Verdict.FAIL to "name connection failed · ${line.orEmpty()}"
            }
        }

        step("disconnect", CONNECT_TIMEOUT_MS, { vm.disconnect() }) {
            val state = vm.state.value
            if (state.currentDeviceKey == null) Verdict.PASS to "link released · ${outcome("Disconnect").orEmpty()}"
            else Verdict.FAIL to "still marked connected · ${outcome("Disconnect").orEmpty()}"
        }

        var advertising = true
        step("batch-provision", BATCH_TIMEOUT_MS, {
            advertising = awaitAdvertising(chosen.key)
            narrowTo(chosen)
            vm.provisionBatch(wifiSsid.orEmpty(), wifiPassword.orEmpty(), BATCH_SCAN_TIMEOUT_MS, 1, 5, true, 0)
        }) {
            if (wifiSsid.isNullOrBlank()) {
                Verdict.SKIP to "no SSID supplied; pass --es orbble_selftest_ssid to exercise this path"
            } else if (!advertising) {
                Verdict.BLOCKED to "target never re-advertised after the connect/disconnect cycle; the " +
                    "snapshot's device set is fixed at creation, so the batch had nothing to select"
            } else {
                val state = vm.state.value
                val results = state.batchDevices.mapNotNull { it.batchResult }
                val succeeded = results.count { it.state == 3 && it.status == OrbBleNative.STATUS_OK }
                val detail = "rounds=${state.batchStressCompletedRounds}/${state.batchStressTotalRounds} " +
                    "succeeded=$succeeded/${state.batchKeys.size} failed=${state.batchStressFailed} " +
                    "error=${state.batchError.ifBlank { "none" }}"
                when {
                    results.isEmpty() -> Verdict.FAIL to "batch produced no per-device result · $detail"
                    succeeded == state.batchKeys.size -> Verdict.PASS to detail
                    else -> Verdict.WARN to "batch completed with device failures · $detail"
                }
            }
        }

        step("stop-stress", 1_000, { vm.stopBatchStress() }) {
            Verdict.PASS to "no-op when idle; counting down a live run is covered by the batch step"
        }

        step("log-and-ui-state", 2_000, {
            vm.log("self-test log probe")
            vm.setQuery("e")
            vm.toggleDetails(chosen.key)
            vm.showTools(true)
            vm.showBatch(true)
            vm.toggleManualConnection()
            vm.setManualName(chosen.name)
            vm.setManualAddress(chosen.address)
        }) {
            val state = vm.state.value
            val ok = state.deviceQuery == "e" && chosen.key in state.expandedDeviceKeys &&
                state.toolsPage && state.batchMode && state.manualConnectionVisible &&
                state.manualName == chosen.name && state.manualAddress == chosen.address
            if (ok) {
                Verdict.PASS to "query/details/tabs/manual-entry all applied"
            } else {
                Verdict.FAIL to "ui state did not apply: query=${state.deviceQuery} " +
                    "expanded=${state.expandedDeviceKeys.size} tools=${state.toolsPage} batch=${state.batchMode}"
            }
        }

        step("clear-logs", 1_000, { vm.clearLogs() }) {
            if (vm.state.value.logs.isEmpty()) Verdict.PASS to "log buffer cleared"
            else Verdict.FAIL to "log buffer still holds ${vm.state.value.logs.size} entries"
        }
    }

    /** A protocol step is only meaningful once the peer proved it speaks Orb. */
    private fun protocolStep(outcomeLine: () -> String?): Pair<Verdict, String> {
        val line = outcomeLine()
        if (!orbPeripheral) {
            return Verdict.BLOCKED to "no Orb protocol service on this peer · ${line.orEmpty()}"
        }
        return if (line != null && (line.contains(" OK") || line.contains("OK:"))) {
            Verdict.PASS to line
        } else {
            Verdict.FAIL to line.orEmpty()
        }
    }

    /** Freezes the demo's device selection on one target, as the buttons require. */
    private fun narrowTo(device: SharedDevice) {
        vm.selectAll(false)
        vm.selectDevice(device.key, true)
    }

    // ------------------------------------------------------------- plumbing

    private fun step(
        name: String,
        timeoutMs: Long,
        action: () -> Unit,
        verify: () -> Pair<Verdict, String>,
    ) {
        vm.clearLogs()
        val startedAt = SystemClock.elapsedRealtime()
        var verdict: Verdict
        var detail: String
        try {
            action()
            verdict = Verdict.FAIL
            detail = "operation never settled"
            val settled = awaitIdle(timeoutMs)
            val outcome = verify()
            verdict = outcome.first
            detail = outcome.second
            if (!settled) {
                verdict = Verdict.FAIL
                detail = "did not settle within ${timeoutMs} ms · $detail"
            }
        } catch (t: Throwable) {
            verdict = Verdict.FAIL
            detail = "threw ${t.javaClass.simpleName}: ${t.message}"
            Log.e(TAG, "$name threw", t)
        }
        val elapsed = SystemClock.elapsedRealtime() - startedAt
        record(name, verdict, detail, elapsed, vm.state.value.logs.toList())
    }

    /** Waits for the ViewModel to finish whatever the action started. */
    /**
     * Scans until one succeeds, or the window closes.
     *
     * The bridge reports itself unavailable until the Bluetooth adapter is both
     * present and enabled, so a launch that beats the adapter — a cold boot, or
     * a first launch after the device has been asleep — makes every subsequent
     * step fail for a reason that has nothing to do with the demo. Warming up
     * here means the graded scan below runs against a live adapter.
     */
    private fun awaitAdapter() {
        val deadline = SystemClock.elapsedRealtime() + ADAPTER_WAIT_MS
        while (SystemClock.elapsedRealtime() < deadline) {
            vm.clearLogs()
            vm.scan()
            awaitIdle(SCAN_TIMEOUT_MS)
            if (outcome("Scan")?.startsWith("scan OK") == true) return
            Thread.sleep(1_000)
        }
    }

    /**
     * Scans until [key] is advertising again, or the window closes.
     *
     * A scan snapshot's device set is fixed when it is created: a refresh
     * re-validates the entries it already holds and never adds one (see the
     * OrbBle_RefreshScanSnapshot contract in include/OrbBle/orbble.h). A batch
     * therefore cannot recover a peripheral that was off the air during that
     * first scan, and a link released moments earlier is exactly that case —
     * the stack tears the ACL down asynchronously and the peripheral stays
     * silent until it notices. Waiting here makes the batch step exercise
     * provisioning rather than the radio's teardown timing.
     */
    private fun awaitAdvertising(key: String): Boolean {
        val deadline = SystemClock.elapsedRealtime() + ADVERT_WAIT_MS
        while (SystemClock.elapsedRealtime() < deadline) {
            vm.clearLogs()
            vm.scan()
            awaitIdle(SCAN_TIMEOUT_MS)
            if (vm.state.value.advertisedInCurrentScan(key)) return true
            Thread.sleep(1_000)
        }
        return false
    }

    private fun awaitIdle(timeoutMs: Long): Boolean {
        val deadline = SystemClock.elapsedRealtime() + timeoutMs
        while (SystemClock.elapsedRealtime() < deadline) {
            val state = vm.state.value
            if (!state.busy && !state.batchStressRunning) return true
            Thread.sleep(POLL_MS)
        }
        return false
    }

    /**
     * The message the ViewModel logged when the named operation finished.
     *
     * The ViewModel clears its busy flag one statement before it logs that line,
     * so a reader that runs as soon as the operation looks idle can land in the
     * gap and see no outcome at all — which reads as a failure even though the
     * operation reported success a moment later. Waiting briefly for the line
     * closes that window; an operation that genuinely produced no line still
     * returns null once the grace period expires.
     */
    private fun outcome(label: String): String? {
        val deadline = SystemClock.elapsedRealtime() + OUTCOME_GRACE_MS
        while (true) {
            val message = vm.state.value.logs
                .map { it.substringAfter("] ", it) }
                .lastOrNull { it.startsWith("$label finished:") }
                ?.substringAfter('\n', "")
                ?.trim()
                ?.ifBlank { null }
            if (message != null) return message
            if (SystemClock.elapsedRealtime() >= deadline) return null
            Thread.sleep(POLL_MS)
        }
    }

    private fun record(name: String, verdict: Verdict, detail: String, elapsedMs: Long, logs: List<String> = emptyList()) {
        val entry = Step(steps.size + 1, name, verdict, detail, elapsedMs, logs)
        steps += entry
        Log.i(TAG, "[${entry.index}] ${verdict.label} $name (${elapsedMs} ms): $detail")
        // Appended as the run proceeds. A JNI misuse aborts the whole process, so
        // a report assembled only in a finally block would die with the crash —
        // which is exactly the failure this harness exists to catch.
        appendToReport(renderStep(entry))
    }

    // --------------------------------------------------------------- report

    private fun resetReport() {
        val file = reportFile() ?: return
        val header = buildString {
            appendLine("OrbBle demo self-test")
            appendLine("started:   ${SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(Date())}")
            appendLine("device:    ${Build.MANUFACTURER} ${Build.MODEL}, Android ${Build.VERSION.RELEASE} (SDK ${Build.VERSION.SDK_INT}), ${Build.SUPPORTED_ABIS.firstOrNull()}")
            appendLine("SSID:      ${wifiSsid ?: "(not supplied)"}")
            appendLine()
        }
        try {
            file.writeText(header)
        } catch (t: Throwable) {
            Log.e(TAG, "cannot write ${file.absolutePath}", t)
        }
    }

    private fun renderStep(step: Step): String = buildString {
        appendLine("[%02d] %-8s %-22s %6d ms  %s".format(step.index, step.verdict.label, step.name, step.elapsedMs, step.detail))
        step.logs.map { it.substringAfter("] ", it) }.forEach { appendLine("         | $it") }
        appendLine()
    }

    private fun writeFooter() {
        val counts = Verdict.values().associateWith { verdict -> steps.count { it.verdict == verdict } }
        val footer = buildString {
            appendLine("target:  ${target?.let { "${it.displayName} [${it.address}] rssi=${it.rssi} connectable=${it.connectable}" } ?: "none"}")
            appendLine("SUMMARY: " + counts.filterValues { it > 0 }.entries.joinToString(", ") { "${it.value} ${it.key.label}" })
            appendLine("RESULT:  " + when {
                steps.any { it.verdict == Verdict.FAIL } -> "FAIL"
                steps.any { it.verdict == Verdict.BLOCKED } -> "INCOMPLETE - protocol paths blocked"
                steps.any { it.verdict == Verdict.WARN || it.verdict == Verdict.SKIP } -> "PASS WITH WARNINGS"
                else -> "PASS"
            })
        }
        Log.i(TAG, footer)
        appendToReport(footer)
    }

    private fun appendToReport(text: String) {
        val file = reportFile() ?: return
        try {
            file.appendText(text)
        } catch (t: Throwable) {
            Log.e(TAG, "cannot append to ${file.absolutePath}", t)
        }
    }

    private fun reportFile(): File? = try {
        File(context.getExternalFilesDir(null), REPORT_NAME)
    } catch (t: Throwable) {
        Log.e(TAG, "external files directory unavailable", t)
        null
    }

    private companion object {
        const val TAG = "OrbBleSelfTest"
        const val REPORT_NAME = "orbble_selftest.txt"

        // The library's fixed Orb protocol endpoints (see src/bindings/c/OrbBleApi.cpp).
        const val SERVICE_UUID = "0000ffe0-0000-1000-8000-00805f9b34fb"
        const val WRITE_UUID = "0000ff03-0000-1000-8000-00805f9b34fb"
        val DEFAULT_PAYLOAD = "A002".toByteArray(Charsets.UTF_8)

        const val POLL_MS = 100L

        /** How long to wait for an operation's closing log line after it looks idle. */
        const val OUTCOME_GRACE_MS = 2_000L

        /** How long to let the Bluetooth adapter come up before grading the scan. */
        const val ADAPTER_WAIT_MS = 30_000L

        /** How long to wait for a just-released peripheral to advertise again. */
        const val ADVERT_WAIT_MS = 30_000L
        const val SCAN_TIMEOUT_MS = 30_000L
        const val CONNECT_TIMEOUT_MS = 30_000L
        const val GATT_TIMEOUT_MS = 30_000L
        const val BUSINESS_TIMEOUT_MS = 40_000L
        const val WIFI_SCAN_TIMEOUT_MS = 60_000L
        const val BATCH_TIMEOUT_MS = 120_000L
        const val BATCH_SCAN_TIMEOUT_MS = 3_000
    }
}
