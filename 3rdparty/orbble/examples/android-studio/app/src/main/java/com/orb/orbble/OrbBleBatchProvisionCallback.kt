package com.orb.orbble

/**
 * Receives every native state transition for one device in a Wi-Fi provisioning batch.
 * The callback may run on a native BLE worker thread and must return promptly.
 */
fun interface OrbBleBatchProvisionCallback {
    fun onProgress(result: OrbBleBatchProvisionResult)
}
