package com.orb.orbble

/** Result of an A003 device-side Wi-Fi scan. */
data class OrbBleWifiScanResponse(
    val status: Int,
    val results: List<OrbBleWifiScanResult> = emptyList(),
    val deviceStatusCode: Int = 0,
    val errorMessage: String = ""
)
