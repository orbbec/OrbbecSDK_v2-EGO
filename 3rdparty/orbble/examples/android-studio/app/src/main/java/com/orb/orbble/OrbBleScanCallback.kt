package com.orb.orbble

fun interface OrbBleScanCallback {
    fun onScanResult(device: OrbBleScanDevice, eventType: OrbBleScanEventType)
}
