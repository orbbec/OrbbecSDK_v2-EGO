package com.orb.orbble

/**
 * Terminal result for one device in a bounded-concurrency Wi-Fi provisioning batch.
 * Durations are measured by the native library in milliseconds.
 */
data class OrbBleBatchProvisionResult(
    val deviceIndex: Int,
    val deviceName: String,
    val deviceAddress: String,
    val state: Int,
    val status: Int,
    val wifiResult: Int,
    val reason: String,
    val queueElapsedMs: Long,
    val connectElapsedMs: Long,
    val configureElapsedMs: Long,
    val ipElapsedMs: Long,
    val totalElapsedMs: Long,
    val ipResult: Int,
    val ipAddress: String
)

/**
 * Result of a scan-snapshot based Wi-Fi provisioning batch.
 * The operation is blocking; call it from a worker thread or a coroutine IO dispatcher.
 */
data class OrbBleBatchProvisionResponse(
    val status: Int,
    val results: List<OrbBleBatchProvisionResult> = emptyList(),
    val errorMessage: String = ""
)
