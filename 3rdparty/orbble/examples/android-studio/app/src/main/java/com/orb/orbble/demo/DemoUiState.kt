package com.orb.orbble.demo

import com.orb.orbble.OrbBleBatchProvisionResult
import com.orb.orbble.OrbBleScanDevice
import java.util.Locale
import kotlin.random.Random

internal fun deviceKey(address: String): String = address.trim().uppercase(Locale.ROOT)

data class SharedDevice(
    val key: String,
    val name: String = "",
    val address: String = "",
    val rssi: Int? = null,
    val connectable: Boolean = false,
    val selected: Boolean = false,
    val lastSeenAt: Long = 0,
    val seenInScan: Int = 0,
    val mtu: Int? = null,
    val wifiState: String = "",
    val reason: String = "",
    val ipAddress: String = "",
    val ipUpdatedAt: Long = 0,
    val resultUpdatedAt: Long = 0,
    val batchResult: OrbBleBatchProvisionResult? = null
) {
    val selectable: Boolean get() = connectable && address.isNotBlank()
    val displayName: String get() = name.ifBlank { address.ifBlank { "Unnamed device" } }
}

data class DemoUiState(
    val devices: List<SharedDevice> = emptyList(),
    val currentDeviceKey: String? = null,
    val connectingDeviceKey: String? = null,
    val scanGeneration: Int = 0,
    val completedScanGeneration: Int = 0,
    val scanning: Boolean = false,
    val scanMessage: String = "No scan yet",
    val lastScanAt: Long = 0,
    val busy: Boolean = false,
    val operationName: String = "",
    val operationPhase: String = "Ready",
    val operationStartedAt: Long = 0,
    val operationElapsedMs: Long = 0,
    val batchKeys: List<String> = emptyList(),
    val batchRunning: Boolean = false,
    val batchError: String = "",
    val batchStressRunning: Boolean = false,
    val batchStressTotalRounds: Int = 1,
    val batchStressIntervalSeconds: Int = DEFAULT_BATCH_STRESS_INTERVAL_SECONDS,
    val batchStressStopOnFailure: Boolean = true,
    val batchStressCurrentRound: Int = 0,
    val batchStressCompletedRounds: Int = 0,
    val batchStressSucceeded: Long = 0,
    val batchStressFailed: Long = 0,
    val batchStressNextRoundAt: Long = 0,
    val batchStressStopRequested: Boolean = false,
    val batchStressFailureReason: String = "",
    val wifiSsids: List<String> = emptyList(),
    val wifiScanDeviceKey: String? = null,
    val wifiScanRunning: Boolean = false,
    val wifiScanError: String = "",
    val wifiScanUpdatedAt: Long = 0,
    val logs: List<String> = emptyList(),
    val toolsPage: Boolean = false,
    val batchMode: Boolean = false,
    val deviceQuery: String = "",
    val manualConnectionVisible: Boolean = false,
    val manualName: String = "",
    val manualAddress: String = "",
    val expandedDeviceKeys: Set<String> = emptySet()
) {
    val selectedDevices: List<SharedDevice> get() = devices.filter { it.selected && it.selectable }
    val currentDevice: SharedDevice? get() = devices.firstOrNull { it.key == currentDeviceKey }
    val batchDevices: List<SharedDevice> get() = batchKeys.mapNotNull { key -> devices.firstOrNull { it.key == key } }
    val batchStressFailureStopRequested: Boolean get() = batchStressStopOnFailure && batchStressFailureReason.isNotBlank()
    val wifiScanCandidates: List<SharedDevice> get() = selectedDevices.ifEmpty { listOfNotNull(currentDevice) }
    val wifiScanNeedsDiscovery: Boolean get() = wifiScanCandidates.any { it.key != currentDeviceKey }
    val wifiScanDevice: SharedDevice? get() = devices.firstOrNull { it.key == wifiScanDeviceKey }

    fun chooseWifiScanDevice(random: Random = Random.Default): SharedDevice? = wifiScanCandidates.randomOrNull(random)

    fun beginWifiScan(key: String): DemoUiState = copy(
        wifiScanDeviceKey = key,
        wifiScanRunning = true,
        wifiScanError = "",
        wifiScanUpdatedAt = 0,
        wifiSsids = emptyList()
    )

    fun finishWifiScan(ssids: List<String>, now: Long): DemoUiState = copy(
        wifiScanRunning = false,
        wifiScanError = "",
        wifiScanUpdatedAt = now,
        wifiSsids = ssids
    )

    fun failWifiScan(reason: String): DemoUiState = copy(
        wifiScanRunning = false,
        wifiScanError = reason,
        wifiScanUpdatedAt = 0,
        wifiSsids = emptyList()
    )

    fun beginScan(message: String): DemoUiState = copy(
        scanGeneration = scanGeneration + 1,
        scanning = true,
        scanMessage = message
    )

    // Retain selection and business results; replace only advertisement information.
    // Existing entries keep their position until the scan finishes.
    fun mergeScanDevice(device: OrbBleScanDevice, now: Long): DemoUiState {
        val address = device.deviceAddress.trim()
        if (address.isEmpty()) return this
        val key = deviceKey(address)
        val existing = devices.firstOrNull { it.key == key } ?: SharedDevice(key)
        val updated = existing.copy(
            name = device.deviceName.trim().ifBlank { existing.name },
            address = address,
            rssi = device.rssi,
            connectable = device.isConnectable,
            lastSeenAt = now,
            seenInScan = scanGeneration
        )
        return replaceDevice(updated)
    }

    fun finishScan(message: String, now: Long): DemoUiState = copy(
        scanning = false,
        completedScanGeneration = scanGeneration,
        scanMessage = message,
        lastScanAt = now,
        devices = devices.sortedWith(
            compareByDescending<SharedDevice> { it.seenInScan == scanGeneration }
                .thenByDescending { it.connectable }
                .thenByDescending { it.rssi ?: Int.MIN_VALUE }
                .thenBy { it.displayName }
        )
    )

    /**
     * True when [key] advertised during the most recently started scan.
     *
     * The device list deliberately outlives a scan — an entry that is not seen
     * again keeps its selection and business results and is only sorted below
     * the fresh ones — so mere presence in [devices] says nothing about whether
     * the peripheral is on the air right now. Callers that need a live
     * advertisement (rather than a remembered one) have to ask this instead.
     */
    fun advertisedInCurrentScan(key: String): Boolean =
        devices.any { it.key == key && it.seenInScan == scanGeneration }

    fun replaceDevice(device: SharedDevice): DemoUiState = copy(
        devices = if (devices.any { it.key == device.key }) {
            devices.map { if (it.key == device.key) device else it }
        } else {
            devices + device
        }
    )

    fun setSelected(key: String, selected: Boolean): DemoUiState = copy(
        devices = devices.map { if (it.key == key && it.selectable) it.copy(selected = selected) else it }
    )

    fun beginBatch(keys: List<String>): DemoUiState = copy(
        batchKeys = keys,
        batchRunning = true,
        batchError = "",
        devices = devices.map {
            if (it.key in keys) it.copy(wifiState = "Waiting", reason = "", batchResult = null) else it
        }
    )

    fun beginBatchStress(keys: List<String>, rounds: Int,
                         intervalSeconds: Int = DEFAULT_BATCH_STRESS_INTERVAL_SECONDS,
                         stopOnFailure: Boolean = true): DemoUiState = copy(
        batchKeys = keys,
        batchStressRunning = true,
        batchStressTotalRounds = rounds,
        batchStressIntervalSeconds = intervalSeconds,
        batchStressStopOnFailure = stopOnFailure,
        batchStressCurrentRound = 0,
        batchStressCompletedRounds = 0,
        batchStressSucceeded = 0,
        batchStressFailed = 0,
        batchStressNextRoundAt = 0,
        batchStressStopRequested = false,
        batchStressFailureReason = ""
    )

    fun recordBatchStressFailure(reason: String): DemoUiState =
        if (!batchStressRunning || batchStressFailureReason.isNotBlank()) this
        else copy(batchStressFailureReason = reason.ifBlank { "Provisioning failed without error details." },
            batchStressNextRoundAt = 0)

    fun completeBatchStressRound(): DemoUiState {
        val succeeded = batchDevices.count { it.batchResult?.let { result -> result.state == 3 && result.status == 0 } == true }
        return copy(
            batchStressCompletedRounds = batchStressCurrentRound,
            batchStressSucceeded = batchStressSucceeded + succeeded,
            batchStressFailed = batchStressFailed + batchKeys.size - succeeded
        )
    }

    fun mergeBatchResult(result: OrbBleBatchProvisionResult, now: Long): DemoUiState {
        val key = deviceKey(result.deviceAddress)
        val existing = devices.firstOrNull { it.key == key } ?: SharedDevice(key, address = result.deviceAddress)
        val hasIp = result.ipResult == 0 && result.ipAddress.isNotBlank()
        val updated = replaceDevice(existing.copy(
            name = result.deviceName.ifBlank { existing.name },
            address = result.deviceAddress,
            seenInScan = scanGeneration,
            lastSeenAt = if (result.state == 0) now else existing.lastSeenAt,
            wifiState = batchStateName(result.state),
            reason = result.reason,
            ipAddress = if (hasIp) result.ipAddress else existing.ipAddress,
            ipUpdatedAt = if (hasIp) now else existing.ipUpdatedAt,
            resultUpdatedAt = now,
            batchResult = result
        ))
        return if (key in batchKeys && (result.state == 4 || (result.state == 3 && result.status != 0))) {
            updated.recordBatchStressFailure(
                "${result.deviceName.ifBlank { existing.displayName }} [${result.deviceAddress}], " +
                    "status=${result.status}, wifiResult=${result.wifiResult}, ipResult=${result.ipResult}: " +
                    result.reason.ifBlank { "No device error details returned." }
            )
        } else updated
    }

    fun failBatch(reason: String, now: Long): DemoUiState = copy(
        batchRunning = false,
        batchError = reason,
        scanning = false,
        scanMessage = if (scanning) "Provisioning scan failed · previous results retained" else scanMessage,
        devices = devices.map { device ->
            // Only stamp devices that have genuinely not produced a terminal
            // result AND have no per-device reason yet. Never overwrite a real
            // native reason with the batch-level message, so a single missing
            // device does not smear its address/error across every other device.
            if (device.key in batchKeys &&
                device.batchResult?.state !in listOf(3, 4) &&
                device.reason.isBlank()) {
                device.copy(wifiState = "Failed", reason = "Batch failed: $reason", resultUpdatedAt = now)
            } else device
        }
    ).recordBatchStressFailure(reason)

    /**
     * Marks only the explicitly missing devices as skipped, leaving every other
     * batch device untouched. Used when the native snapshot did not find one or
     * more requested addresses, so the batch never started for those devices
     * but the remaining devices may still have produced their own terminal results.
     */
    fun markDevicesSkipped(missingAddresses: Set<String>, reason: String, now: Long): DemoUiState = copy(
        batchRunning = false,
        scanning = false,
        devices = devices.map { device ->
            val isMissing = missingAddresses.any { addr -> deviceKey(addr) == device.key }
            if (isMissing && device.batchResult?.state !in listOf(3, 4)) {
                device.copy(wifiState = "Failed", reason = reason, resultUpdatedAt = now)
            } else device
        }
    ).recordBatchStressFailure(reason)
}

internal fun batchStateName(state: Int): String = when (state) {
    0 -> "Waiting"
    1 -> "Connecting"
    2 -> "Configuring Wi-Fi"
    3 -> "Succeeded"
    4 -> "Failed"
    5 -> "Requesting IP"
    else -> "Unknown ($state)"
}
