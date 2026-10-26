package com.orb.orbble

data class OrbBleScanDevice(
    val deviceName: String,
    val deviceAddress: String,
    val rssi: Int,
    val isConnectable: Boolean
)
