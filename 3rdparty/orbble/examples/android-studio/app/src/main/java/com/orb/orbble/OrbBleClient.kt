package com.orb.orbble

import java.io.Closeable

data class OrbBleOperationResult(
    val status: Int,
    val errorMessage: String = ""
)

data class OrbBleScanResult(
    val status: Int,
    val devices: List<OrbBleScanDevice> = emptyList(),
    val errorMessage: String = ""
)

data class OrbBleReadResult(
    val status: Int,
    val data: ByteArray? = null,
    val errorMessage: String = ""
)

data class OrbBleMtuResult(
    val status: Int,
    val mtu: Int = 0,
    val errorMessage: String = ""
)

data class OrbBleWifiConfigResult(
    val status: Int,
    val response: OrbBleWifiConfigResponse? = null,
    val errorMessage: String = ""
)

data class OrbBleIpResult(
    val status: Int,
    val response: OrbBleIpResponse? = null,
    val errorMessage: String = ""
)

data class OrbBleBatchProvisioningResult(
    val status: Int,
    val results: List<OrbBleBatchProvisionResult> = emptyList(),
    val errorMessage: String = ""
)

class OrbBleClient(context: android.content.Context? = null) : Closeable {
    private val handleLock = Any()
    private var nativeHandle: Long = run {
        if (context != null) {
            OrbBleNative.initialize(context)
        }
        OrbBleNative.nativeCreate()
    }

    fun scanDevices(timeoutMs: Int = DEFAULT_SCAN_TIMEOUT_MS): OrbBleScanResult {
        return withHandle(
            unavailableResult = {
                OrbBleScanResult(
                    status = OrbBleNative.STATUS_OPERATION_FAILED,
                    errorMessage = HANDLE_UNAVAILABLE_MESSAGE
                )
            }
        ) { handle ->
            val devices = OrbBleNative.nativeScanDevices(handle, timeoutMs)
            if (devices != null) {
                OrbBleScanResult(
                    status = OrbBleNative.STATUS_OK,
                    devices = devices.toList()
                )
            } else {
                val status = OrbBleNative.nativeTakeLastOperationStatus()
                OrbBleScanResult(
                    status = status,
                    errorMessage = lastErrorOrFallback(handle, status)
                )
            }
        }
    }

    fun scanDevicesRealtime(
        timeoutMs: Int = DEFAULT_SCAN_TIMEOUT_MS,
        callback: OrbBleScanCallback
    ): OrbBleScanResult {
        return withHandle(
            unavailableResult = {
                OrbBleScanResult(
                    status = OrbBleNative.STATUS_OPERATION_FAILED,
                    errorMessage = HANDLE_UNAVAILABLE_MESSAGE
                )
            }
        ) { handle ->
            val devices = OrbBleNative.nativeScanDevicesRealtime(
                handle,
                timeoutMs,
                OrbBleNativeScanCallback { device, eventType ->
                    callback.onScanResult(device, OrbBleScanEventType.fromNativeValue(eventType))
                }
            )
            if (devices != null) {
                OrbBleScanResult(
                    status = OrbBleNative.STATUS_OK,
                    devices = devices.toList()
                )
            } else {
                val status = OrbBleNative.nativeTakeLastOperationStatus()
                OrbBleScanResult(
                    status = status,
                    errorMessage = lastErrorOrFallback(handle, status)
                )
            }
        }
    }

    fun connectByName(
        deviceName: String,
        timeoutMs: Int = DEFAULT_CONNECT_SCAN_TIMEOUT_MS
    ): OrbBleOperationResult {
        return runOperation { handle ->
            OrbBleNative.nativeConnectByName(handle, deviceName, timeoutMs)
        }
    }

    fun connectByAddress(
        deviceAddress: String,
        timeoutMs: Int = DEFAULT_CONNECT_SCAN_TIMEOUT_MS
    ): OrbBleOperationResult {
        return runOperation { handle ->
            OrbBleNative.nativeConnectByAddress(handle, deviceAddress, timeoutMs)
        }
    }

    fun disconnect(): OrbBleOperationResult {
        return runOperation(OrbBleNative::nativeDisconnect)
    }

    /** Returns the current BLE connection state, or null when it cannot be queried. */
    fun isConnected(): Boolean? = withHandle(unavailableResult = { null }) { handle ->
        when (OrbBleNative.nativeIsConnected(handle)) {
            1 -> true
            0 -> false
            else -> null
        }
    }

    fun getMtu(): OrbBleMtuResult {
        return withHandle(
            unavailableResult = {
                OrbBleMtuResult(
                    status = OrbBleNative.STATUS_OPERATION_FAILED,
                    errorMessage = HANDLE_UNAVAILABLE_MESSAGE
                )
            }
        ) { handle ->
            val mtu = OrbBleNative.nativeGetMtu(handle)
            if (mtu > 0) {
                OrbBleMtuResult(
                    status = OrbBleNative.STATUS_OK,
                    mtu = mtu
                )
            } else {
                val status = OrbBleNative.nativeTakeLastOperationStatus()
                OrbBleMtuResult(
                    status = if (status == OrbBleNative.STATUS_OK) OrbBleNative.STATUS_OPERATION_FAILED else status,
                    errorMessage = lastErrorOrFallback(handle, status)
                )
            }
        }
    }

    fun read(serviceUuid: String, characteristicUuid: String): OrbBleReadResult {
        return withHandle(
            unavailableResult = {
                OrbBleReadResult(
                    status = OrbBleNative.STATUS_OPERATION_FAILED,
                    errorMessage = HANDLE_UNAVAILABLE_MESSAGE
                )
            }
        ) { handle ->
            val data = OrbBleNative.nativeRead(handle, serviceUuid, characteristicUuid)
            if (data != null) {
                OrbBleReadResult(
                    status = OrbBleNative.STATUS_OK,
                    data = data
                )
            } else {
                val status = OrbBleNative.nativeTakeLastOperationStatus()
                OrbBleReadResult(
                    status = status,
                    errorMessage = lastErrorOrFallback(handle, status)
                )
            }
        }
    }

    fun writeRequest(
        serviceUuid: String,
        characteristicUuid: String,
        payload: ByteArray
    ): OrbBleOperationResult {
        return runOperation { handle ->
            OrbBleNative.nativeWriteRequest(handle, serviceUuid, characteristicUuid, payload)
        }
    }

    fun writeCommand(
        serviceUuid: String,
        characteristicUuid: String,
        payload: ByteArray
    ): OrbBleOperationResult {
        return runOperation { handle ->
            OrbBleNative.nativeWriteCommand(handle, serviceUuid, characteristicUuid, payload)
        }
    }

    fun configureWifi(
        ssid: String,
        password: String,
        timeoutMs: Int = DEFAULT_BUSINESS_TIMEOUT_MS
    ): OrbBleWifiConfigResult {
        return withHandle(
            unavailableResult = {
                OrbBleWifiConfigResult(
                    status = OrbBleNative.STATUS_OPERATION_FAILED,
                    errorMessage = HANDLE_UNAVAILABLE_MESSAGE
                )
            }
        ) { handle ->
            val response = OrbBleNative.nativeConfigureWifi(handle, ssid, password, timeoutMs)
            if (response != null) {
                OrbBleWifiConfigResult(
                    status = OrbBleNative.STATUS_OK,
                    response = response
                )
            } else {
                val status = OrbBleNative.nativeTakeLastOperationStatus()
                OrbBleWifiConfigResult(
                    status = status,
                    errorMessage = lastErrorOrFallback(handle, status)
                )
            }
        }
    }

    /**
     * Runs the A003 Wi-Fi scan on the connected BLE device.
     *
     * This is a blocking operation. Invoke it from a worker thread rather than the Android UI thread.
     */
    fun scanWifi(
        ssidPrefix: String? = null,
        scanTimeSeconds: Int = DEFAULT_WIFI_SCAN_TIME_SECONDS,
        fragmentSize: Int = DEFAULT_WIFI_SCAN_FRAGMENT_SIZE,
        timeoutMs: Int = DEFAULT_WIFI_SCAN_TIMEOUT_MS
    ): OrbBleWifiScanResponse {
        return withHandle(
            unavailableResult = {
                OrbBleWifiScanResponse(
                    status = OrbBleNative.STATUS_OPERATION_FAILED,
                    errorMessage = HANDLE_UNAVAILABLE_MESSAGE
                )
            }
        ) { handle ->
            val response = OrbBleNative.nativeScanWifi(
                handle,
                ssidPrefix,
                scanTimeSeconds,
                fragmentSize,
                timeoutMs
            )
            when {
                response == null -> {
                    val status = OrbBleNative.nativeTakeLastOperationStatus()
                    OrbBleWifiScanResponse(
                        status = status,
                        errorMessage = lastErrorOrFallback(handle, status)
                    )
                }
                response.status == OrbBleNative.STATUS_OK -> response
                else -> response.copy(
                    errorMessage = response.errorMessage.ifEmpty {
                        lastErrorOrFallback(handle, response.status)
                    }
                )
            }
        }
    }

    fun requestIp(timeoutMs: Int = DEFAULT_BUSINESS_TIMEOUT_MS): OrbBleIpResult {
        return withHandle(
            unavailableResult = {
                OrbBleIpResult(
                    status = OrbBleNative.STATUS_OPERATION_FAILED,
                    errorMessage = HANDLE_UNAVAILABLE_MESSAGE
                )
            }
        ) { handle ->
            val response = OrbBleNative.nativeRequestIp(handle, timeoutMs)
            if (response != null) {
                OrbBleIpResult(
                    status = OrbBleNative.STATUS_OK,
                    response = response
                )
            } else {
                val status = OrbBleNative.nativeTakeLastOperationStatus()
                OrbBleIpResult(
                    status = status,
                    errorMessage = lastErrorOrFallback(handle, status)
                )
            }
        }
    }

    /**
     * Scans once, connects selected devices from that native scan snapshot, and provisions Wi-Fi concurrently.
     *
     * Device addresses must come from BLE scan results and identify distinct devices. This operation blocks until
     * every selected device reaches a terminal state, so invoke it from a worker thread or coroutine IO dispatcher.
     * Concurrency is fixed at min(device count, 5) workers (one worker on Linux); failed connections are retried a
     * library-defined number of times (3). Pass [connectionLimit] = 0 (default) to keep the platform
     * default (5 on all platforms, 1 on Linux); values above the default are clamped to it.
     */
    fun provisionWifiBatch(
        deviceAddresses: List<String>,
        ssid: String,
        password: String,
        scanTimeoutMs: Int = DEFAULT_BATCH_SCAN_TIMEOUT_MS,
        connectionLimit: Int = 0
    ): OrbBleBatchProvisioningResult {
        return provisionWifiBatchInternal(deviceAddresses, ssid, password, scanTimeoutMs, connectionLimit, null)
    }

    /**
     * Performs [provisionWifiBatch] and emits each native device state transition while it runs.
     *
     * The callback may run on native BLE worker threads and should return promptly.
     */
    fun provisionWifiBatchWithProgress(
        deviceAddresses: List<String>,
        ssid: String,
        password: String,
        scanTimeoutMs: Int = DEFAULT_BATCH_SCAN_TIMEOUT_MS,
        connectionLimit: Int = 0,
        progressCallback: (OrbBleBatchProvisionResult) -> Unit
    ): OrbBleBatchProvisioningResult {
        return provisionWifiBatchInternal(deviceAddresses, ssid, password, scanTimeoutMs, connectionLimit, progressCallback)
    }

    private fun provisionWifiBatchInternal(
        deviceAddresses: List<String>,
        ssid: String,
        password: String,
        scanTimeoutMs: Int,
        connectionLimit: Int,
        progressCallback: ((OrbBleBatchProvisionResult) -> Unit)?
    ): OrbBleBatchProvisioningResult {
        val deviceAddressArray = deviceAddresses.toTypedArray()
        val response = if (progressCallback == null) {
            OrbBleNative.nativeProvisionWifiBatch(
                deviceAddressArray,
                ssid,
                password,
                scanTimeoutMs,
                connectionLimit
            )
        } else {
            OrbBleNative.nativeProvisionWifiBatchWithProgress(
                deviceAddressArray,
                ssid,
                password,
                scanTimeoutMs,
                connectionLimit,
                OrbBleBatchProvisionCallback { result -> progressCallback(result) }
            )
        }
        return if (response != null) {
            OrbBleBatchProvisioningResult(
                status = response.status,
                results = response.results,
                errorMessage = response.errorMessage
            )
        } else {
            val status = OrbBleNative.nativeTakeLastOperationStatus()
            OrbBleBatchProvisioningResult(
                status = status,
                errorMessage = "Failed to create the native batch provisioning result (status=" +
                    "${OrbBleNative.statusName(status)})."
            )
        }
    }

    fun syncWristBluetoothNames(deviceNames: List<String>): OrbBleOperationResult {
        return runOperation { handle ->
            OrbBleNative.nativeSyncWristBluetoothNames(handle, deviceNames.toTypedArray())
        }
    }

    fun getLastError(): String {
        return withHandle(
            unavailableResult = { "" }
        ) { handle ->
            OrbBleNative.nativeGetLastError(handle).trim()
        }
    }

    override fun close() {
        val handle = synchronized(handleLock) {
            val currentHandle = nativeHandle
            nativeHandle = 0L
            currentHandle
        }

        if (handle != 0L) {
            OrbBleNative.nativeDestroy(handle)
        }
    }

    private inline fun <T> withHandle(unavailableResult: () -> T, block: (Long) -> T): T {
        synchronized(handleLock) {
            val handle = nativeHandle
            if (handle == 0L) {
                return unavailableResult()
            }
            return block(handle)
        }
    }

    private fun runOperation(block: (Long) -> Int): OrbBleOperationResult {
        return withHandle(
            unavailableResult = {
                OrbBleOperationResult(
                    status = OrbBleNative.STATUS_OPERATION_FAILED,
                    errorMessage = HANDLE_UNAVAILABLE_MESSAGE
                )
            }
        ) { handle ->
            val status = block(handle)
            if (status == OrbBleNative.STATUS_OK) {
                OrbBleOperationResult(status = status)
            } else {
                OrbBleOperationResult(
                    status = status,
                    errorMessage = lastErrorOrFallback(handle, status)
                )
            }
        }
    }

    private fun lastErrorOrFallback(handle: Long, status: Int): String {
        val nativeError = OrbBleNative.nativeGetLastError(handle).trim()
        return if (nativeError.isNotEmpty()) {
            nativeError
        } else {
            "BLE operation failed with status=${OrbBleNative.statusName(status)}."
        }
    }

    companion object {
        private const val DEFAULT_SCAN_TIMEOUT_MS = 3000
        private const val DEFAULT_CONNECT_SCAN_TIMEOUT_MS = 2000
        private const val DEFAULT_BUSINESS_TIMEOUT_MS = 10000
        private const val DEFAULT_WIFI_SCAN_TIME_SECONDS = 2
        private const val DEFAULT_WIFI_SCAN_FRAGMENT_SIZE = 64
        private const val DEFAULT_WIFI_SCAN_TIMEOUT_MS = 0
        private const val DEFAULT_BATCH_SCAN_TIMEOUT_MS = 3000
        private const val HANDLE_UNAVAILABLE_MESSAGE = "Failed to create native BLE handle."
    }
}
