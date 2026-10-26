package com.orb.orbble.demo

import com.orb.orbble.OrbBleBatchProvisionResult
import com.orb.orbble.OrbBleScanDevice
import kotlin.random.Random

// Runs on the JVM without Bluetooth, Android or loading the JNI libraries.
fun main() {
    val first = OrbBleScanDevice("Camera A", "AA:BB:CC:DD:EE:01", -70, true)
    val second = OrbBleScanDevice("Camera B", "AA:BB:CC:DD:EE:02", -50, true)
    var state = DemoUiState().beginScan("Scanning")
        .mergeScanDevice(first, 1000).mergeScanDevice(second, 1001)
        .finishScan("Complete", 1002)
    val firstKey = deviceKey(first.deviceAddress)
    val secondKey = deviceKey(second.deviceAddress)
    state = state.setSelected(firstKey, true).setSelected(secondKey, true)
        .copy(currentDeviceKey = firstKey)
    state = state.replaceDevice(state.currentDevice!!.copy(ipAddress = "192.168.1.42", ipUpdatedAt = 1003, mtu = 247))

    // A repeated advertisement updates its existing row, without discarding connection, selection or IP.
    val priorOrder = state.devices.map { it.key }
    state = state.beginScan("Scanning again")
        .mergeScanDevice(first.copy(deviceAddress = first.deviceAddress.lowercase(), rssi = -40), 2000)
    check(state.devices.size == 2 && state.devices.map { it.key } == priorOrder)
    check(state.currentDevice?.rssi == -40 && state.currentDevice?.ipAddress == "192.168.1.42")
    check(state.currentDevice?.mtu == 247 && state.selectedDevices.size == 2)

    // Only a successful full scan establishes that an older row was not observed.
    val completedGeneration = state.completedScanGeneration
    val failed = state.copy(scanning = false, scanMessage = "Scan failed")
    check(failed.devices.size == 2 && failed.selectedDevices.size == 2)
    check(failed.lastScanAt == 1002L && failed.completedScanGeneration == completedGeneration)
    state = state.finishScan("Complete", 2001)
    check(state.devices.first { it.key == secondKey }.seenInScan < state.completedScanGeneration)
    check(state.devices.first { it.key == secondKey }.selected)

    // The task target list is frozen independently of subsequent checkbox changes.
    state = state.beginBatch(state.selectedDevices.map { it.key })
        .setSelected(firstKey, false).setSelected(secondKey, false)
    check(state.selectedDevices.isEmpty() && state.batchKeys.size == 2)
    check(state.currentDeviceKey == firstKey)
    val result = OrbBleBatchProvisionResult(
        deviceIndex = 17, deviceName = second.deviceName, deviceAddress = second.deviceAddress,
        state = 3, status = 0, wifiResult = 0, reason = "OK", queueElapsedMs = 5,
        connectElapsedMs = 80, configureElapsedMs = 20, ipElapsedMs = 30, totalElapsedMs = 130,
        ipResult = 0, ipAddress = "192.168.1.43"
    )
    state = state.mergeBatchResult(result, 3000)
    check(state.batchDevices.size == 2 && state.batchDevices.count { it.batchResult?.state == 3 } == 1)
    check(state.currentDeviceKey == firstKey && state.currentDevice?.ipAddress == "192.168.1.42")
    val provisioned = state.devices.first { it.key == secondKey }
    check(provisioned.ipAddress == "192.168.1.43" && provisioned.ipUpdatedAt == 3000L)

    // A later failed provisioning attempt retains the last known IP with its original timestamp.
    state = state.beginBatch(listOf(secondKey)).mergeBatchResult(result.copy(state = 4, ipResult = 3, ipAddress = ""), 4000)
    check(state.devices.first { it.key == secondKey }.ipAddress == "192.168.1.43")
    check(state.devices.first { it.key == secondKey }.ipUpdatedAt == 3000L)
    // Preflight failure must leave no task permanently waiting and must preserve historical devices.
    state = state.beginBatch(listOf(firstKey, secondKey)).copy(scanning = true)
        .failBatch("Selected device not found", 5000)
    check(!state.batchRunning && !state.scanning && state.batchDevices.all { it.wifiState == "Failed" })
    check(state.currentDeviceKey == firstKey && state.devices.size == 2)
    check(state.batchError == "Selected device not found")
    // Wi-Fi discovery must honor selection even when an unrelated device is already connected.
    val third = OrbBleScanDevice("Camera C", "AA:BB:CC:DD:EE:03", -60, true)
    val discovery = DemoUiState().beginScan("Scanning")
        .mergeScanDevice(first, 6000).mergeScanDevice(second, 6000).mergeScanDevice(third, 6000)
        .copy(currentDeviceKey = deviceKey(third.deviceAddress))
    check(DemoUiState().chooseWifiScanDevice() == null)
    check(discovery.chooseWifiScanDevice()?.key == deviceKey(third.deviceAddress))
    check(!discovery.wifiScanNeedsDiscovery)
    val single = discovery.setSelected(firstKey, true)
    check(single.chooseWifiScanDevice()?.key == firstKey && single.wifiScanNeedsDiscovery)
    val multiple = single.setSelected(secondKey, true)
    val sampledKeys = (0..31).map { multiple.chooseWifiScanDevice(Random(it))!!.key }.toSet()
    check(sampledKeys == setOf(firstKey, secondKey))
    val unavailable = multiple.replaceDevice(multiple.devices.first { it.key == secondKey }.copy(connectable = false))
    check(unavailable.chooseWifiScanDevice()?.key == firstKey)

    // A scan keeps its chosen source after selection changes, and cached networks survive disconnects
    // so the same SSID can be used to provision the entire selected group.
    val source = multiple.chooseWifiScanDevice(Random(7))!!
    val fetching = multiple.beginWifiScan(source.key).setSelected(firstKey, false).setSelected(secondKey, false)
    check(fetching.wifiScanDevice?.key == source.key && fetching.selectedDevices.isEmpty())
    val fetched = fetching.finishWifiScan(listOf("Factory Wi-Fi"), 7000).copy(currentDeviceKey = null)
    check(fetched.wifiSsids == listOf("Factory Wi-Fi") && fetched.wifiScanDevice?.key == source.key)
    check(fetched.wifiScanUpdatedAt == 7000L && !fetched.wifiScanRunning)
    val retry = fetched.beginWifiScan(secondKey)
    check(retry.wifiSsids.isEmpty() && retry.wifiScanUpdatedAt == 0L)
    val connectionFailed = retry.failWifiScan("Could not connect to Camera B")
    check(!connectionFailed.wifiScanRunning && connectionFailed.wifiScanError.isNotEmpty())
    check(connectionFailed.wifiSsids.isEmpty() && connectionFailed.wifiScanDevice?.key == secondKey)
    checkProvisioningStressTiming()
    checkBatchProvisioningLogs(result)
    checkStressCompletionReport(result)

    // A failed device stops subsequent rounds without a final wait, while preserving the failed round.
    var stressState = multiple.beginBatchStress(listOf(firstKey, secondKey), 5, intervalSeconds = 12)
    val rounds = mutableListOf<Int>()
    var intervals = 0
    runProvisioningStress(5, shouldStop = { stressState.batchStressFailureStopRequested }, runRound = { round ->
        rounds += round
        stressState = stressState.beginBatch(stressState.batchKeys).copy(batchStressCurrentRound = round)
        check(stressState.batchStressIntervalSeconds == 12)
        check(stressState.batchDevices.all { it.batchResult == null })
        stressState = stressState.mergeBatchResult(result, 8000)
        val cameraA = result.copy(deviceName = first.deviceName, deviceAddress = first.deviceAddress,
            state = if (round == 1) 3 else 4, status = if (round == 1) 0 else 10,
            wifiResult = if (round == 1) 0 else 1, reason = if (round == 1) "OK" else "Device rejected Wi-Fi password")
        stressState = stressState.mergeBatchResult(cameraA, 8000)
        if (round == 2) {
            check(stressState.batchStressFailureReason.contains(cameraA.reason)) // Set during the progress callback.
            stressState = stressState.failBatch("Batch provisioning failed", 8001)
            check(stressState.batchStressFailureReason.contains(cameraA.reason)) // Keep the first device reason.
        }
        stressState = stressState.completeBatchStressRound().setSelected(firstKey, false).setSelected(secondKey, false)
    }, waitBetweenRounds = { check(it == 12000L); intervals++ },
        intervalMs = stressState.batchStressIntervalSeconds.toLong() * 1000L)
    check(rounds == listOf(1, 2) && intervals == 1)
    check(stressState.batchKeys == listOf(firstKey, secondKey) && stressState.selectedDevices.isEmpty())
    check(stressState.batchStressCompletedRounds == 2 && stressState.batchStressSucceeded == 3L && stressState.batchStressFailed == 1L)
    check(stressState.batchDevices.first { it.key == firstKey }.batchResult?.reason == "Device rejected Wi-Fi password")
    check(stressState.devices.first { it.key == secondKey }.ipAddress == "192.168.1.43")
    val nextStress = stressState.beginBatchStress(listOf(secondKey), 1)
    check(nextStress.batchStressCompletedRounds == 0 && nextStress.batchStressSucceeded == 0L && nextStress.batchStressFailed == 0L)
    check(nextStress.batchStressFailureReason.isEmpty() && !nextStress.batchStressStopRequested)
    check(nextStress.batchStressStopOnFailure && !nextStress.batchStressFailureStopRequested)
    check(nextStress.batchStressIntervalSeconds == 5)
    check(nextStress.beginBatchStress(listOf(secondKey), 2, intervalSeconds = 0).batchStressIntervalSeconds == 0)

    // Scan/API failures with no device response also stop after the first round.
    var preflight = multiple.beginBatchStress(listOf(firstKey, secondKey), 3)
    runProvisioningStress(3, shouldStop = { preflight.batchStressFailureStopRequested }, runRound = { round ->
        check(round == 1)
        preflight = preflight.beginBatch(preflight.batchKeys).copy(batchStressCurrentRound = round)
            .failBatch("Preflight scan failed", 9000).completeBatchStressRound()
    }, waitBetweenRounds = { error("A failed scan must not wait or retry another round.") })
    check(preflight.batchStressCompletedRounds == 1 && preflight.batchStressFailed == 2L)
    check(preflight.batchStressFailureReason == "Preflight scan failed")
    // Intermediate IP polling states are not terminal failures and must not stop the stress run.
    val pending = multiple.beginBatchStress(listOf(secondKey), 3).beginBatch(listOf(secondKey))
        .mergeBatchResult(result.copy(state = 5, ipResult = 2, reason = "Configuring Wi-Fi"), 9000)
    check(pending.batchStressFailureReason.isEmpty())
    val ipFailed = pending.mergeBatchResult(result.copy(state = 4, ipResult = 3, status = 10,
        reason = "Device could not obtain IP"), 9001)
    check(ipFailed.batchStressFailureReason.contains("Device could not obtain IP"))
    val apiFailed = pending.mergeBatchResult(result, 9002).failBatch("Native API failed", 9003)
    check(apiFailed.batchStressFailureReason == "Native API failed")
    checkContinueFailurePolicy(multiple, firstKey, secondKey, result)
    println("Shared device state checks passed: scan/history, frozen targets, Wi-Fi sources, configurable intervals, cancellation, stop/continue on failure, detailed logs, completion reports and totals.")
}

private fun checkStressCompletionReport(success: OrbBleBatchProvisionResult) {
    val cameraA = success.copy(deviceName = "Camera A", deviceAddress = "AA:BB:CC:DD:EE:01")
    val first = SharedDevice(deviceKey(cameraA.deviceAddress), name = cameraA.deviceName,
        address = cameraA.deviceAddress, batchResult = cameraA)
    val second = SharedDevice(deviceKey(success.deviceAddress), name = success.deviceName,
        address = success.deviceAddress, batchResult = success)
    val report = BatchProvisioningStressReport(5, 12, false)
    report.recordRound(1, listOf(first, second), 1000, "")
    val failure = cameraA.copy(state = 4, status = 10, wifiResult = 1, ipResult = 3, ipAddress = "",
        reason = "设备返回：密码错误")
    report.recordRound(2, listOf(first.copy(name = "Camera A new name", batchResult = failure), second), 2000,
        "Camera A rejected provisioning")
    report.recordRound(3, listOf(first.copy(batchResult = null, reason = "Target not found during scan"),
        second.copy(batchResult = null)), 3000, "Preflight scan failed")
    val lines = report.render("Stopped")
    val text = lines.joinToString("\n") { it.text }
    check(text.contains("Rounds: 3/5 executed, 1 passed, 2 failed, 2 not run"))
    check(text.contains("Device attempts: 3 succeeded, 3 failed; interval=12 s, onFailure=continue"))
    check(text.indexOf("Round 1/5:") < text.indexOf("Round 2/5:") && text.indexOf("Round 2/5:") < text.indexOf("Round 3/5:"))
    check(text.contains("Round 1/5: PASSED, 2/2 succeeded, 0 failed, elapsed=1000 ms"))
    check(text.contains("Round 2/5: FAILED, 1/2 succeeded, 1 failed, elapsed=2000 ms"))
    check(text.contains("Round 3/5: FAILED, 0/2 succeeded, 2 failed, elapsed=3000 ms"))
    val deviceFailure = lines.single { it.text.contains(failure.reason) }
    check(deviceFailure.isError && deviceFailure.text.contains(cameraA.deviceAddress) && deviceFailure.text.contains("wifiResult=1"))
    check(deviceFailure.text.contains("status=10") && deviceFailure.text.contains("ipResult=3"))
    val missing = lines.filter { it.text.contains("no terminal device result") }
    check(missing.size == 2 && missing.all { it.isError && !it.text.contains("ip=") })
    check(missing.single { it.text.contains(first.address) }.text.contains("Target not found during scan"))
    check(missing.single { it.text.contains(second.address) }.text.contains("Preflight scan failed"))
    // Later names/results never overwrite the snapshot for an earlier round.
    val firstRound = text.substring(text.indexOf("Round 1/5:"), text.indexOf("Round 2/5:"))
    check(firstRound.contains("device=Camera A,") && !firstRound.contains("new name") && !firstRound.contains(failure.reason))

    val apiFailure = BatchProvisioningStressReport(1, 0, true)
    apiFailure.recordRound(1, listOf(first, second), 500, "Batch API failed despite device results")
    val apiText = apiFailure.render("Stopped due to failure").joinToString("\n") { it.text }
    check(apiText.contains("Round 1/1: FAILED, 2/2 succeeded, 0 failed") && apiText.contains("Batch API failed despite device results"))
    val noDetails = BatchProvisioningStressReport(1, 5, true)
    noDetails.recordRound(1, listOf(first.copy(batchResult = failure.copy(reason = "")), second.copy(batchResult = null)), 600, "")
    val noDetailsText = noDetails.render("Stopped due to failure").joinToString("\n") { it.text }
    check(noDetailsText.contains("Device failed without error details.") && noDetailsText.contains("No terminal device result returned."))
    check(BatchProvisioningStressReport(2, 5, true).render("Stopped").any {
        it.text.contains("Rounds: 0/2 executed, 0 passed, 0 failed, 2 not run")
    })

    // The completion report includes every round even beyond the live log's 300-entry limit.
    val longRun = BatchProvisioningStressReport(350, 0, false)
    repeat(350) { index -> longRun.recordRound(index + 1, listOf(first), 100, "") }
    val longText = longRun.render("Complete").joinToString("\n") { it.text }
    check(longText.contains("Round 1/350:") && longText.contains("Round 350/350:"))
    check(longText.lines().count { it.startsWith("Round ") } == 350)
}

private fun checkContinueFailurePolicy(initial: DemoUiState, firstKey: String, secondKey: String,
                                       success: OrbBleBatchProvisionResult) {
    val keys = listOf(firstKey, secondKey)
    val cameraA = success.copy(deviceAddress = firstKey, deviceName = "Camera A")
    val failure = cameraA.copy(state = 4, status = 10, wifiResult = 1, reason = "Device rejected password")
    var state = initial.beginBatchStress(keys, 4, intervalSeconds = 12, stopOnFailure = false)
    val rounds = mutableListOf<Int>()
    val waits = mutableListOf<Long>()
    runProvisioningStress(4, shouldStop = { state.batchStressStopRequested || state.batchStressFailureStopRequested },
        runRound = { round ->
            rounds += round
            state = state.beginBatch(keys).copy(batchStressCurrentRound = round)
            check(!state.batchStressStopOnFailure && state.batchStressIntervalSeconds == 12)
            check(state.batchDevices.all { it.batchResult == null })
            state = when (round) {
                1 -> state.mergeBatchResult(success, 10000).mergeBatchResult(failure, 10000)
                    .failBatch("Round 1 failed", 10000)
                2 -> state.failBatch("Preflight scan failed", 10001)
                3 -> state.mergeBatchResult(success, 10002).failBatch("Native API failed", 10002)
                else -> state.mergeBatchResult(success, 10003).mergeBatchResult(cameraA, 10003)
            }.completeBatchStressRound()
            check(!state.batchStressFailureStopRequested)
            check(state.batchStressFailureReason.contains(failure.reason)) // Keep the first error across rounds.
        }, waitBetweenRounds = { waits += it }, intervalMs = state.batchStressIntervalSeconds.toLong() * 1000L)
    check(rounds == listOf(1, 2, 3, 4) && waits == listOf(12000L, 12000L, 12000L))
    check(state.batchStressCompletedRounds == 4 && state.batchStressSucceeded == 4L && state.batchStressFailed == 4L)
    check(state.batchError.isEmpty() && state.batchDevices.all { it.batchResult?.state == 3 })

    // Continue on failure must still honor a manual stop during the interval.
    state = initial.beginBatchStress(keys, 10, stopOnFailure = false)
    rounds.clear()
    runProvisioningStress(10, shouldStop = { state.batchStressStopRequested || state.batchStressFailureStopRequested },
        runRound = { round ->
            rounds += round
            state = state.beginBatch(keys).copy(batchStressCurrentRound = round)
                .failBatch("Scan failed", 10004).completeBatchStressRound()
        }, waitBetweenRounds = { state = state.copy(batchStressStopRequested = true) })
    check(rounds == listOf(1) && state.batchStressStopRequested && !state.batchStressFailureStopRequested)

    // A zero interval continues failed rounds without invoking any wait.
    state = initial.beginBatchStress(keys, 3, intervalSeconds = 0, stopOnFailure = false)
    rounds.clear()
    runProvisioningStress(3, shouldStop = { state.batchStressFailureStopRequested }, runRound = { round ->
        rounds += round
        state = state.beginBatch(keys).copy(batchStressCurrentRound = round)
            .failBatch("API failed", 10005).completeBatchStressRound()
    }, waitBetweenRounds = { error("A zero interval must not wait.") }, intervalMs = 0L)
    check(rounds == listOf(1, 2, 3) && state.batchStressFailed == 6L)
    val reset = state.beginBatchStress(keys, 3)
    check(reset.batchStressStopOnFailure && reset.batchStressFailureReason.isEmpty())
}

private fun checkBatchProvisioningLogs(success: OrbBleBatchProvisionResult) {
    val entries = mutableListOf<Pair<String, Boolean>>()
    val journal = BatchProvisioningRoundLog("Round 2/5") { message, isError -> entries += message to isError }
    journal.record(success.copy(state = 2)) // Transient states do not produce terminal result logs.
    check(entries.isEmpty())
    val failed = success.copy(deviceName = "Camera A", deviceAddress = "AA:BB:CC:DD:EE:01", state = 4,
        status = 10, wifiResult = 1, ipResult = 3, reason = "设备返回：密码错误")
    val callbacks = List(8) { Thread { journal.record(failed) }.apply { start() } }
    callbacks.forEach { it.join() }
    journal.record(failed) // The final API response repeats the terminal callback.
    journal.record(success)
    journal.recordMissing(SharedDevice(deviceKey(failed.deviceAddress), address = failed.deviceAddress), "Fallback")
    val missing = SharedDevice("AA:BB:CC:DD:EE:03", name = "Camera C", address = "AA:BB:CC:DD:EE:03")
    journal.recordMissing(missing, "Preflight scan failed")
    journal.recordMissing(missing, "Duplicate fallback")
    check(entries.size == 3)
    val failure = entries.single { it.first.contains(failed.deviceAddress) }
    check(failure.second && failure.first.contains("Round 2/5") && failure.first.contains(failed.deviceName))
    check(failure.first.contains(failed.reason) && failure.first.contains("wifiResult=1") && failure.first.contains("ipResult=3"))
    check(failure.first.contains("status=10") && failure.first.contains("total=130 ms"))
    check(!entries.single { it.first.contains(success.deviceAddress) }.second)
    val noResponse = entries.single { it.first.contains(missing.address) }
    check(noResponse.second && noResponse.first.contains("no terminal device result") && noResponse.first.contains("Preflight scan failed"))
}

private fun checkProvisioningStressTiming() {
    var now = 0L
    val starts = mutableListOf<Long>()
    val waits = mutableListOf<Long>()
    runProvisioningStress(3, shouldStop = { false }, runRound = { round ->
        starts += now
        now += round * 100L // Each simulated native round has a different duration.
    }, waitBetweenRounds = { interval -> waits += interval; now += interval })
    check(starts == listOf(0L, 5100L, 10300L)) // Exactly 5 s after each round ends.
    check(waits == listOf(5000L, 5000L) && now == 10600L) // No first/final delay.

    now = 0L
    starts.clear()
    waits.clear()
    runProvisioningStress(3, shouldStop = { false }, runRound = { round ->
        starts += now
        now += round * 100L
    }, waitBetweenRounds = { interval -> waits += interval; now += interval }, intervalMs = 12000L)
    check(starts == listOf(0L, 12100L, 24300L) && waits == listOf(12000L, 12000L))
    check(now == 24600L) // The configured interval begins only after a completed round.

    now = 0L
    starts.clear()
    runProvisioningStress(3, shouldStop = { false }, runRound = { round ->
        starts += now
        now += round * 100L
    }, waitBetweenRounds = { error("Zero interval must not wait or enter countdown.") }, intervalMs = 0L)
    check(starts == listOf(0L, 100L, 300L) && now == 600L)

    // Millisecond conversion must stay in Long even for large valid whole-second values.
    val largeInterval = Int.MAX_VALUE.toLong() * 1000L
    var largeWaits = 0
    runProvisioningStress(2, { false }, {}, {
        check(it == 2147483647000L)
        largeWaits++
    }, intervalMs = largeInterval)
    check(largeWaits == 1)
    check(runCatching {
        runProvisioningStress(2, { false }, {}, {}, intervalMs = -1L)
    }.exceptionOrNull() is IllegalArgumentException)

    val single = mutableListOf<Int>()
    runProvisioningStress(1, shouldStop = { false }, runRound = { single += it },
        waitBetweenRounds = { error("A single round must never wait.") })
    check(single == listOf(1))

    var stop = false
    val cancelled = mutableListOf<Int>()
    runProvisioningStress(10, shouldStop = { stop }, runRound = { cancelled += it },
        waitBetweenRounds = { stop = true })
    check(cancelled == listOf(1)) // Cancellation during the interval prevents the next native call.

    stop = false
    cancelled.clear()
    runProvisioningStress(10, shouldStop = { stop }, runRound = { cancelled += it; stop = true },
        waitBetweenRounds = { error("A stopped run must not wait.") })
    check(cancelled == listOf(1))
    stop = false
    cancelled.clear()
    runProvisioningStress(10, shouldStop = { stop }, runRound = { cancelled += it; stop = true },
        waitBetweenRounds = { error("Zero interval must not wait.") }, intervalMs = 0L)
    check(cancelled == listOf(1)) // Cancellation still prevents further rounds without a delay.
    runProvisioningStress(10, shouldStop = { true }, runRound = { error("Stopped before first round.") },
        waitBetweenRounds = { error("Stopped before first round.") })
    check(runCatching { runProvisioningStress(0, { false }, {}, {}) }.exceptionOrNull() is IllegalArgumentException)
}
