package com.orb.orbble

object OrbBleNative {
    const val STATUS_OK = 0
    const val STATUS_INVALID_ARGUMENT = 1
    const val STATUS_ADAPTER_NOT_FOUND = 2
    const val STATUS_DEVICE_NOT_FOUND = 3
    const val STATUS_NOT_CONNECTED = 4
    const val STATUS_BUFFER_TOO_SMALL = 5
    const val STATUS_BLUETOOTH_UNAVAILABLE = 6
    const val STATUS_OPERATION_FAILED = 7
    const val STATUS_TIMEOUT = 8
    const val STATUS_PROTOCOL_ERROR = 9
    const val STATUS_REMOTE_ERROR = 10
    const val STATUS_NOT_CONFIGURED = 11
    const val IP_RESULT_SUCCESS = 0
    const val IP_RESULT_NOT_CONFIGURED = 1
    const val IP_RESULT_CONFIGURING = 2
    const val IP_RESULT_CONFIGURE_FAILED = 3
    const val SCAN_EVENT_FOUND = 0
    const val SCAN_EVENT_UPDATED = 1

    @Volatile
    private var bridgeInitialized = false

    init {
        System.loadLibrary("OrbBle")
        System.loadLibrary("OrbBleJni")
        nativeInitialize()
    }

    /**
     * Registers the self-developed Android BLE bridge with the Application
     * Context. Call once, before creating [OrbBleClient]. The vendor backend
     * keeps working if this is never called, so the call is idempotent and
     * safe for every backend.
     */
    @Synchronized
    fun initialize(context: android.content.Context): Int {
        if (bridgeInitialized) return STATUS_OK
        val status = nativeInitializeBridge(context.applicationContext)
        if (status == STATUS_OK || status == STATUS_NOT_CONFIGURED) {
            bridgeInitialized = true
        }
        return status
    }

    external fun nativeEnableDiagnostics(logFilePath: String?, enableTrace: Boolean)
    external fun nativeInitialize(): Int
    external fun nativeInitializeBridge(context: android.content.Context): Int
    external fun nativeCreate(): Long
    external fun nativeDestroy(nativeHandle: Long)
    external fun nativeScanDevices(nativeHandle: Long, timeoutMs: Int): Array<OrbBleScanDevice>?
    external fun nativeScanDevicesRealtime(
        nativeHandle: Long,
        timeoutMs: Int,
        callback: OrbBleNativeScanCallback
    ): Array<OrbBleScanDevice>?
    external fun nativeConnectByName(nativeHandle: Long, deviceName: String, timeoutMs: Int): Int
    external fun nativeConnectByAddress(nativeHandle: Long, deviceAddress: String, timeoutMs: Int): Int
    external fun nativeDisconnect(nativeHandle: Long): Int
    // 1 = connected, 0 = disconnected, -1 = unable to query the connection.
    external fun nativeIsConnected(nativeHandle: Long): Int
    external fun nativeGetMtu(nativeHandle: Long): Int
    external fun nativeRead(nativeHandle: Long, serviceUuid: String, characteristicUuid: String): ByteArray?
    external fun nativeWriteRequest(
        nativeHandle: Long,
        serviceUuid: String,
        characteristicUuid: String,
        payload: ByteArray
    ): Int
    external fun nativeWriteCommand(
        nativeHandle: Long,
        serviceUuid: String,
        characteristicUuid: String,
        payload: ByteArray
    ): Int
    external fun nativeConfigureWifi(
        nativeHandle: Long,
        ssid: String,
        password: String,
        timeoutMs: Int
    ): OrbBleWifiConfigResponse?
    external fun nativeScanWifi(
        nativeHandle: Long,
        ssidPrefix: String?,
        scanTimeSeconds: Int,
        fragmentSize: Int,
        timeoutMs: Int
    ): OrbBleWifiScanResponse?
    external fun nativeRequestIp(nativeHandle: Long, timeoutMs: Int): OrbBleIpResponse?
    external fun nativeProvisionWifiBatch(
        deviceAddresses: Array<String>,
        ssid: String,
        password: String,
        scanTimeoutMs: Int,
        connectionLimit: Int
    ): OrbBleBatchProvisionResponse?
    external fun nativeProvisionWifiBatchWithProgress(
        deviceAddresses: Array<String>,
        ssid: String,
        password: String,
        scanTimeoutMs: Int,
        connectionLimit: Int,
        progressCallback: OrbBleBatchProvisionCallback?
    ): OrbBleBatchProvisionResponse?
    external fun nativeSyncWristBluetoothNames(nativeHandle: Long, deviceNames: Array<String>): Int
    external fun nativeGetLastError(nativeHandle: Long): String

    /**
     * Returns the status of the most recent object-returning call made on the
     * calling thread, and resets it. Call this immediately after a native
     * method returns null to recover the real failure reason instead of
     * assuming STATUS_OPERATION_FAILED.
     */
    external fun nativeTakeLastOperationStatus(): Int

    fun statusName(status: Int): String {
        return when (status) {
            STATUS_OK -> "OK"
            STATUS_INVALID_ARGUMENT -> "INVALID_ARGUMENT"
            STATUS_ADAPTER_NOT_FOUND -> "ADAPTER_NOT_FOUND"
            STATUS_DEVICE_NOT_FOUND -> "DEVICE_NOT_FOUND"
            STATUS_NOT_CONNECTED -> "NOT_CONNECTED"
            STATUS_BUFFER_TOO_SMALL -> "BUFFER_TOO_SMALL"
            STATUS_BLUETOOTH_UNAVAILABLE -> "BLUETOOTH_UNAVAILABLE"
            STATUS_OPERATION_FAILED -> "OPERATION_FAILED"
            STATUS_TIMEOUT -> "TIMEOUT"
            STATUS_PROTOCOL_ERROR -> "PROTOCOL_ERROR"
            STATUS_REMOTE_ERROR -> "REMOTE_ERROR"
            STATUS_NOT_CONFIGURED -> "NOT_CONFIGURED"
            else -> "UNKNOWN($status)"
        }
    }
}
