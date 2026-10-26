package com.orb.orbble.demo

import android.os.SystemClock
import android.util.Log
import androidx.lifecycle.ViewModel
import com.orb.orbble.OrbBleClient
import com.orb.orbble.OrbBleNative
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import java.nio.charset.StandardCharsets
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

/** Owns native work and device state independently of the Activity lifetime. */
class DemoViewModel : ViewModel() {
    private val mutableState = MutableStateFlow(DemoUiState())
    val state: StateFlow<DemoUiState> = mutableState.asStateFlow()
    private val nativeClient = lazy { OrbBleClient() }
    private val client get() = nativeClient.value
    private val executor = Executors.newSingleThreadScheduledExecutor()
    @Volatile private var cleared = false
    @Volatile private var batchStopSignal: CountDownLatch? = null
    private val connectionObserver = executor.scheduleWithFixedDelay({
        if (!cleared && state.value.currentDeviceKey != null) {
            try {
                refreshConnection()
            } catch (_: Exception) {
                // Permission changes can temporarily make a connection query unavailable.
            }
        }
    }, 2, 2, TimeUnit.SECONDS)

    init {
        log("Demo ready. Scan and manage devices from any page.")
    }

    @Volatile private var currentLogFilePath: String? = null

    fun enableDiagnostics(logFilePath: String?, enableTrace: Boolean) {
        OrbBleNative.nativeEnableDiagnostics(logFilePath, enableTrace)
        if (enableTrace) {
            currentLogFilePath = logFilePath
            log("Native diagnostics enabled" + (logFilePath?.let { ", log file: $it" } ?: ""))
        } else {
            currentLogFilePath = null
            log("Native diagnostics disabled")
        }
    }

    fun startNewLogFile(dir: java.io.File?) {
        val target = dir ?: run { log("Log directory unavailable."); return }
        val timestamp = java.text.SimpleDateFormat("yyyyMMdd_HHmmss", java.util.Locale.US).format(java.util.Date())
        val logFile = java.io.File(target, "orbble_batch_${timestamp}.log")
        enableDiagnostics(logFile.absolutePath, true)
    }

    fun showTools(show: Boolean) = change { it.copy(toolsPage = show) }
    fun showBatch(show: Boolean) = change { it.copy(batchMode = show) }
    fun setQuery(query: String) = change { it.copy(deviceQuery = query) }
    fun toggleManualConnection() = change { it.copy(manualConnectionVisible = !it.manualConnectionVisible) }
    fun setManualName(name: String) = change { it.copy(manualName = name) }
    fun setManualAddress(address: String) = change { it.copy(manualAddress = address) }
    fun toggleDetails(key: String) = change {
        it.copy(expandedDeviceKeys = if (key in it.expandedDeviceKeys) it.expandedDeviceKeys - key else it.expandedDeviceKeys + key)
    }

    fun selectDevice(key: String, selected: Boolean) = change { it.setSelected(key, selected) }
    fun selectAll(selected: Boolean) = change {
        it.copy(devices = it.devices.map { device -> device.copy(selected = selected && device.selectable) })
    }

    fun scan() = submit("Scan", "Scanning nearby devices") {
        change { it.beginScan("Scanning nearby devices…") }
        val result = client.scanDevicesRealtime(3000) { device, event ->
            change { it.mergeScanDevice(device, System.currentTimeMillis()) }
            log("scan ${event.name.lowercase(Locale.US)}: name=${device.deviceName}, address=${device.deviceAddress}, rssi=${device.rssi}")
        }
        if (result.status != OrbBleNative.STATUS_OK) {
            change { it.copy(scanning = false, scanMessage = "Scan failed · previous results retained") }
            failure("scan", result.status, result.errorMessage)
        } else {
            val now = System.currentTimeMillis()
            change { initial ->
                result.devices.fold(initial) { merged, device -> merged.mergeScanDevice(device, now) }
                    .finishScan("Scan complete · ${result.devices.size} device(s) found", now)
            }
            "scan OK: ${result.devices.size} device(s)"
        }
    }

    fun connectByAddress(address: String) {
        val trimmed = address.trim()
        if (trimmed.isEmpty()) return log("Device address is empty.")
        val key = deviceKey(trimmed)
        submit("Connect", "Connecting to ${state.value.devices.firstOrNull { it.key == key }?.displayName ?: trimmed}") {
            change {
                val device = it.devices.firstOrNull { device -> device.key == key }
                    ?: SharedDevice(key = key, address = trimmed, connectable = true)
                it.replaceDevice(device).copy(currentDeviceKey = null, connectingDeviceKey = key)
            }
            val result = client.connectByAddress(trimmed, 2000)
            if (result.status == OrbBleNative.STATUS_OK) {
                markConnected(key)
                "connectByAddress OK: $trimmed"
            } else failure("connectByAddress", result.status, result.errorMessage)
        }
    }

    fun connectByName(name: String) {
        val trimmed = name.trim()
        if (trimmed.isEmpty()) return log("Device name is empty.")
        // ConnectByName does not return the resolved address. Do not infer it from an older advertisement.
        val key = "name:$trimmed"
        submit("Connect", "Connecting to $trimmed") {
            change {
                it.replaceDevice(it.devices.firstOrNull { device -> device.key == key }
                    ?: SharedDevice(key, name = trimmed))
                    .copy(currentDeviceKey = null, connectingDeviceKey = key)
            }
            val result = client.connectByName(trimmed, 2000)
            if (result.status == OrbBleNative.STATUS_OK) {
                markConnected(key)
                "connectByName OK: $trimmed"
            } else failure("connectByName", result.status, result.errorMessage)
        }
    }

    fun disconnect() = submit("Disconnect", "Disconnecting current device") {
        val result = client.disconnect()
        if (result.status == OrbBleNative.STATUS_OK) {
            change { it.copy(currentDeviceKey = null) }
            "disconnect OK"
        } else failure("disconnect", result.status, result.errorMessage)
    }

    fun read(service: String, characteristic: String) = submitConnected("Read") {
        val result = client.read(service, characteristic)
        if (result.status == OrbBleNative.STATUS_OK && result.data != null) {
            "read OK: ${formatPayload(result.data)}"
        } else failure("read", result.status, result.errorMessage)
    }

    fun write(service: String, characteristic: String, payload: ByteArray) = submitConnected("Write") {
        val result = client.writeRequest(service, characteristic, payload)
        if (result.status == OrbBleNative.STATUS_OK) "write OK: ${formatPayload(payload)}"
        else failure("write", result.status, result.errorMessage)
    }

    fun syncNames() {
        val names = state.value.selectedDevices.map { it.name.trim() }.filter { it.isNotEmpty() }
        if (names.isEmpty() || names.size > 8 || names.any { it.toByteArray(StandardCharsets.UTF_8).size > 32 }) {
            return log("Select 1–8 named devices with names of at most 32 UTF-8 bytes.")
        }
        submitConnected("Sync names") {
            val result = client.syncWristBluetoothNames(names)
            if (result.status == OrbBleNative.STATUS_OK) "Bluetooth name sync OK: ${names.size} name(s)"
            else failure("Bluetooth name sync", result.status, result.errorMessage)
        }
    }

    fun configureWifi(ssid: String, password: String) = submitConnected("Configure Wi-Fi") {
        val key = state.value.currentDeviceKey ?: return@submitConnected "No device connected."
        updateDevice(key) { it.copy(wifiState = "Configuring Wi-Fi", reason = "") }
        val result = client.configureWifi(ssid, password, 10000)
        val response = result.response
        val succeeded = result.status == OrbBleNative.STATUS_OK && response?.result == 0
        updateDevice(key) {
            it.copy(wifiState = if (succeeded) "Configured · request IP" else "Failed",
                reason = response?.reason ?: result.errorMessage, resultUpdatedAt = System.currentTimeMillis())
        }
        if (succeeded) "configureWifi OK: ${response?.reason}"
        else failure("configureWifi", if (result.status == OrbBleNative.STATUS_OK) OrbBleNative.STATUS_REMOTE_ERROR else result.status,
            response?.reason ?: result.errorMessage)
    }

    fun scanWifi(prefix: String?) {
        // Freeze one randomly chosen target at click time, independently of later selection changes.
        val target = state.value.chooseWifiScanDevice() ?: return log("Select a device or connect one before getting device Wi-Fi.")
        submit("Get device Wi-Fi", "Preparing Wi-Fi scan · ${target.displayName}") {
            change { it.beginWifiScan(target.key) }
            log("Wi-Fi source: ${target.displayName}, address=${target.address}")
            if (state.value.currentDeviceKey != target.key || client.isConnected() != true) {
                change { it.copy(operationPhase = "Connecting for Wi-Fi · ${target.displayName}", connectingDeviceKey = target.key) }
                val disconnected = client.disconnect()
                if (disconnected.status != OrbBleNative.STATUS_OK) {
                    val message = failure("disconnect before Wi-Fi scan", disconnected.status, disconnected.errorMessage)
                    change { it.failWifiScan(message) }
                    return@submit message
                }
                change { it.copy(currentDeviceKey = null) }
                val connected = if (target.address.isNotBlank()) client.connectByAddress(target.address, 2000)
                    else client.connectByName(target.name, 2000)
                if (connected.status != OrbBleNative.STATUS_OK) {
                    val message = failure("connect for Wi-Fi scan", connected.status, connected.errorMessage)
                    change { it.failWifiScan(message) }
                    return@submit message
                }
                markConnected(target.key)
            }
            change { it.copy(operationPhase = "Fetching Wi-Fi · ${target.displayName}") }
            val result = client.scanWifi(prefix)
            if (result.status == OrbBleNative.STATUS_OK) {
                val ssids = result.results.map { it.ssid.trim() }.filter { it.isNotEmpty() }.distinct()
                change { it.finishWifiScan(ssids, System.currentTimeMillis()) }
                "scanWifi OK from ${target.displayName} [${target.address}] (${ssids.size}): ${ssids.joinToString()}"
            } else {
                val message = failure("scanWifi", result.status, "${result.errorMessage} (device status=${result.deviceStatusCode})")
                change { it.failWifiScan(message) }
                message
            }
        }
    }

    fun requestIp() = submitConnected("Request IP") {
        val key = state.value.currentDeviceKey ?: return@submitConnected "No device connected."
        val result = client.requestIp(10000)
        val response = result.response
        if (result.status == OrbBleNative.STATUS_OK && response != null) {
            val hasIp = response.result == OrbBleNative.IP_RESULT_SUCCESS && response.ip.isNotBlank()
            val now = System.currentTimeMillis()
            updateDevice(key) {
                it.copy(
                    wifiState = when (response.result) {
                        0 -> if (hasIp) "IP acquired" else "IP unavailable"
                        1 -> "Not configured"
                        2 -> "Configuring Wi-Fi"
                        3 -> "Configuration failed"
                        else -> "Unknown Wi-Fi state (${response.result})"
                    },
                    reason = response.reason,
                    ipAddress = if (hasIp) response.ip else it.ipAddress,
                    ipUpdatedAt = if (hasIp) now else it.ipUpdatedAt,
                    resultUpdatedAt = now
                )
            }
            "requestIp: result=${response.result}, ip=${response.ip}, reason=${response.reason}"
        } else failure("requestIp", result.status, result.errorMessage)
    }

    @Synchronized
    fun provisionBatch(ssid: String, password: String, scanTimeout: Int,
                       stressRounds: Int = 1, stressIntervalSeconds: Int = DEFAULT_BATCH_STRESS_INTERVAL_SECONDS,
                       stopOnFailure: Boolean = true, connectionLimit: Int = 0) {
        if (cleared) return
        if (state.value.busy) return log("Batch provisioning skipped: another BLE operation is running.")
        if (stressRounds <= 0) return log("Stress test rounds must be positive.")
        if (stressIntervalSeconds < 0) return log("Round interval must be zero or greater.")
        if (connectionLimit < 0) return log("Connection limit must be zero (platform default) or a positive number; values above the default are clamped.")
        val intervalMs = stressIntervalSeconds.toLong() * 1_000L
        val selected = state.value.selectedDevices
        if (selected.isEmpty()) return log("Select at least one connectable device.")
        val keys = selected.map { it.key }
        val addresses = selected.map { it.address }
        val stopSignal = CountDownLatch(1)
        batchStopSignal = stopSignal
        submit("Batch provisioning", "Preparing $stressRounds provisioning round(s)") {
            change { it.beginBatchStress(keys, stressRounds, stressIntervalSeconds, stopOnFailure) }
            val report = BatchProvisioningStressReport(stressRounds, stressIntervalSeconds, stopOnFailure)
            var outcome = "Interrupted"
            try {
                runProvisioningStress(
                    rounds = stressRounds,
                    intervalMs = intervalMs,
                    shouldStop = { cleared || stopSignal.count == 0L || state.value.batchStressFailureStopRequested },
                    runRound = { round ->
                        val startedAt = SystemClock.elapsedRealtime()
                        val roundLabel = "Round $round/$stressRounds"
                        val roundLog = BatchProvisioningRoundLog(roundLabel) { message, isError -> log(message, isError) }
                        change {
                            it.beginBatch(keys).copy(batchStressCurrentRound = round, batchStressNextRoundAt = 0,
                                scanning = true, scanMessage = "$roundLabel · refreshing selected devices…",
                                operationPhase = "$roundLabel · refreshing devices")
                        }
                        // Connection retries remain fixed inside the library; concurrency is user-tunable.
                        val limitLabel = if (connectionLimit == 0) "auto" else connectionLimit.toString()
                        log("$roundLabel started: ${keys.size} device(s), " +
                            "concurrency=$limitLabel, interval=$stressIntervalSeconds s, " +
                            "onFailure=${if (stopOnFailure) "stop" else "continue"}")
                        val message = try {
                            provisionBatchRound(addresses, ssid, password, scanTimeout, connectionLimit, roundLabel, roundLog)
                        } catch (ex: Exception) {
                            val reason = "$roundLabel failed: ${ex.message ?: ex.javaClass.simpleName}"
                            failBatch(reason)
                            reason
                        } finally {
                            // The stress loop occupies the native executor; check retained connections each round.
                            if (nativeClient.isInitialized()) {
                                try { refreshConnection() } catch (_: Exception) { }
                            }
                        }
                        val finished = state.value
                        finished.batchDevices.forEach { device ->
                            val terminal = device.batchResult?.takeIf { it.state in listOf(3, 4) }
                            if (terminal != null) roundLog.record(terminal)
                            else roundLog.recordMissing(device, finished.batchError.ifBlank { message })
                        }
                        val elapsedMs = SystemClock.elapsedRealtime() - startedAt
                        report.recordRound(round, finished.batchDevices, elapsedMs, finished.batchError)
                        change { it.completeBatchStressRound() }
                        log("$roundLabel finished in $elapsedMs ms: $message",
                            isError = state.value.batchError.isNotBlank())
                        if (!stopOnFailure && state.value.batchError.isNotBlank() && round < stressRounds &&
                            !cleared && stopSignal.count != 0L) {
                            log("$roundLabel failed; continuing according to the selected failure policy.")
                        }
                    },
                    waitBetweenRounds = { interval ->
                        change { it.copy(batchStressNextRoundAt = SystemClock.elapsedRealtime() + interval,
                            operationPhase = "Waiting $stressIntervalSeconds s before the next provisioning round") }
                        log("Waiting $stressIntervalSeconds s before the next provisioning round.")
                        // Cancellation wakes the wait immediately; active native work finishes normally.
                        stopSignal.await(interval, TimeUnit.MILLISECONDS)
                    }
                )
                val result = state.value
                outcome = when {
                    result.batchStressFailureStopRequested -> "Stopped due to failure"
                    cleared || stopSignal.count == 0L -> "Stopped"
                    result.batchStressFailureReason.isNotBlank() -> "Complete with failures"
                    else -> "Complete"
                }
                "$outcome: ${result.batchStressCompletedRounds}/$stressRounds round(s), " +
                    "${result.batchStressSucceeded} device attempt(s) succeeded, ${result.batchStressFailed} failed" +
                    result.batchStressFailureReason.takeIf { it.isNotBlank() }?.let { "\nFirst failure: $it" }.orEmpty()
            } finally {
                batchStopSignal = null
                change { it.copy(batchStressRunning = false, batchStressNextRoundAt = 0, batchRunning = false, scanning = false) }
                logStressReport(report.render(outcome))
            }
        }
    }

    fun stopBatchStress() {
        val signal = batchStopSignal ?: return
        signal.countDown()
        change { it.copy(batchStressStopRequested = true) }
        log("Stopping provisioning stress test after the current round.")
    }

    private fun provisionBatchRound(addresses: List<String>, ssid: String, password: String,
                                    scanTimeout: Int, connectionLimit: Int, roundLabel: String,
                                    roundLog: BatchProvisioningRoundLog): String {
        // Avoid opening a second GATT session for the currently connected target.
        val current = state.value.currentDevice
        if (current?.key in state.value.batchKeys || current?.key?.startsWith("name:") == true) {
            log("Releasing current connection before batch provisioning.")
            val disconnected = client.disconnect()
            if (disconnected.status != OrbBleNative.STATUS_OK) {
                val message = failure("disconnect before batch", disconnected.status, disconnected.errorMessage)
                failBatch(message)
                return message
            }
            change { it.copy(currentDeviceKey = null) }
        }
        val result = client.provisionWifiBatchWithProgress(
            addresses, ssid, password, scanTimeout, connectionLimit
        ) { progress ->
            change { initial ->
                // This API refreshes only the frozen targets, not the entire discovery list.
                val scanned = if (initial.scanning) initial.copy(scanning = false,
                    scanMessage = "$roundLabel · provisioning scan complete", lastScanAt = System.currentTimeMillis()) else initial
                val updated = scanned.mergeBatchResult(progress, System.currentTimeMillis())
                val completed = updated.batchDevices.count { it.batchResult?.state in listOf(3, 4) }
                updated.copy(operationPhase = "$roundLabel · $completed/${addresses.size} devices complete")
            }
            roundLog.record(progress)
        }
        result.results.forEach { progress ->
            change { it.mergeBatchResult(progress, System.currentTimeMillis()) }
            roundLog.record(progress)
        }
        if (result.status == OrbBleNative.STATUS_DEVICE_NOT_FOUND) {
            // The native snapshot did not find one or more requested
            // addresses, so the batch never started for any device.
            // Do NOT smear the batch-level reason across all devices;
            // mark every selected-but-missing device as skipped with
            // the native reason instead.
            val missingReason = result.errorMessage.ifBlank { "One or more devices were not found in the scan snapshot." }
            val found = result.results.map { deviceKey(it.deviceAddress) }.toSet()
            val missing = addresses.filter { deviceKey(it) !in found }.toSet()
            change { it.markDevicesSkipped(missing, missingReason, System.currentTimeMillis()) }
            return "0/${addresses.size} started (${OrbBleNative.statusName(result.status)}, code=${result.status}): $missingReason"
        }
        val succeeded = state.value.batchDevices.count {
            it.batchResult?.let { device -> device.state == 3 && device.status == OrbBleNative.STATUS_OK } == true
        }
        if (result.status != OrbBleNative.STATUS_OK || result.results.size != addresses.size || succeeded != addresses.size) {
            val failedDevice = state.value.batchDevices.firstOrNull {
                it.batchResult?.let { device -> device.state == 4 || (device.state == 3 && device.status != 0) } == true
            }
            failBatch(result.errorMessage.ifBlank {
                failedDevice?.let {
                    "${it.displayName} [${it.address}]: " + it.reason.ifBlank { "Device failed without error details." }
                } ?: run {
                    "Some devices could not complete provisioning (${OrbBleNative.statusName(result.status)}, " +
                        "code=${result.status}, results=${result.results.size}/${addresses.size})."
                }
            })
        } else change { it.copy(batchRunning = false, scanning = false) }
        return "$succeeded/${addresses.size} succeeded (${OrbBleNative.statusName(result.status)}, code=${result.status})" +
            state.value.batchError.takeIf { it.isNotBlank() }?.let { ": $it" }.orEmpty()
    }

    private fun failBatch(reason: String) = change { it.failBatch(reason, System.currentTimeMillis()) }

    private fun markConnected(key: String) {
        val mtu = client.getMtu().mtu.takeIf { it > 0 }
        change { it.copy(currentDeviceKey = key, connectingDeviceKey = null) }
        updateDevice(key) { it.copy(mtu = mtu) }
    }

    private fun refreshConnection() {
        if (state.value.currentDeviceKey != null && client.isConnected() == false) {
            change { it.copy(currentDeviceKey = null) }
            log("Current device disconnected.")
        }
    }

    private fun submitConnected(label: String, block: () -> String) {
        val target = state.value.currentDevice
        if (target == null) return log("Connect a device before $label.")
        submit(label, "$label · ${target.displayName}", block)
    }

    @Synchronized
    private fun submit(label: String, phase: String, block: () -> String) {
        if (cleared) return
        if (state.value.busy) return log("$label skipped: another BLE operation is running.")
        val startedAt = SystemClock.elapsedRealtime()
        change { it.copy(busy = true, operationName = label, operationPhase = phase, operationStartedAt = startedAt) }
        executor.execute {
            log("$label start: thread=${Thread.currentThread().name}")
            val message = try {
                block()
            } catch (ex: Throwable) {
                val message = "$label failed: ${ex.message ?: ex.javaClass.simpleName}"
                if (state.value.batchRunning) failBatch(message)
                if (state.value.wifiScanRunning) change { it.failWifiScan(message) }
                if (state.value.scanning) change { it.copy(scanning = false, scanMessage = "Scan failed · previous results retained") }
                message
            } finally {
                if (nativeClient.isInitialized()) {
                    try { refreshConnection() } catch (_: Exception) { }
                }
            }
            val elapsed = SystemClock.elapsedRealtime() - startedAt
            change { it.copy(busy = false, connectingDeviceKey = null,
                operationPhase = "$label finished", operationElapsedMs = elapsed) }
            log("$label finished: elapsedMs=$elapsed\n$message")
        }
    }

    private fun failure(operation: String, status: Int, reason: String): String {
        if (status == OrbBleNative.STATUS_NOT_CONNECTED) change { it.copy(currentDeviceKey = null) }
        return "$operation failed (${OrbBleNative.statusName(status)}, code=$status): " +
            reason.ifBlank { "No error details returned." }
    }

    private fun updateDevice(key: String, transform: (SharedDevice) -> SharedDevice) = change { initial ->
        initial.devices.firstOrNull { it.key == key }?.let { initial.replaceDevice(transform(it)) } ?: initial
    }

    fun log(message: String, isError: Boolean = false) {
        if (isError) Log.e("OrbBleDemo", message) else Log.i("OrbBleDemo", message)
        appendLog(message)
    }

    private fun logStressReport(lines: List<BatchStressReportLine>) {
        // A single UI entry retains the entire report even when more than 300 lines were generated.
        appendLog(lines.joinToString("\n") { it.text })
        // Logcat limits each message; emit lines separately instead of one large report message.
        lines.forEach { line ->
            line.text.chunked(1000).forEach { part ->
                if (line.isError) Log.e("OrbBleDemo", part) else Log.i("OrbBleDemo", part)
            }
        }
    }

    private fun appendLog(message: String) {
        val timestamp = SimpleDateFormat("HH:mm:ss", Locale.US).format(Date())
        change { it.copy(logs = (it.logs + "[$timestamp] $message").takeLast(300)) }
    }

    fun clearLogs() = change { it.copy(logs = emptyList()) }
    private fun change(transform: (DemoUiState) -> DemoUiState) = mutableState.update(transform)

    override fun onCleared() {
        cleared = true
        batchStopSignal?.countDown()
        connectionObserver.cancel(false)
        // Wait behind native work; never destroy a handle while a native operation is using it.
        executor.execute { if (nativeClient.isInitialized()) client.close() }
        executor.shutdown()
        super.onCleared()
    }
}

internal fun formatPayload(data: ByteArray): String {
    val hex = data.joinToString(" ") { String.format(Locale.US, "%02X", it.toInt() and 0xFF) }
    val text = if (data.isNotEmpty() && data.all { (it.toInt() and 0xFF) in 32..126 || it.toInt() in listOf(9, 10, 13) }) {
        ", text=${String(data, StandardCharsets.UTF_8)}"
    } else ""
    return "len=${data.size}, hex=$hex$text"
}
