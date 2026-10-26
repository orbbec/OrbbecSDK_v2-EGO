package com.orb.orbble

fun interface OrbBleNativeScanCallback {
    fun onScanResult(device: OrbBleScanDevice, eventType: Int)
}
