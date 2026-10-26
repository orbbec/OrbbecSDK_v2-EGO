package com.orb.orbble.demo

import com.orb.orbble.OrbBleBatchProvisionResult

internal const val DEFAULT_BATCH_STRESS_INTERVAL_SECONDS = 5

/** Wait only between completed rounds; callers own native work and cooperative cancellation. */
internal fun runProvisioningStress(
    rounds: Int,
    shouldStop: () -> Boolean,
    runRound: (Int) -> Unit,
    waitBetweenRounds: (Long) -> Unit,
    intervalMs: Long = DEFAULT_BATCH_STRESS_INTERVAL_SECONDS * 1_000L
) {
    require(rounds > 0) { "Stress test rounds must be positive." }
    require(intervalMs >= 0) { "Round interval must be zero or greater." }
    for (round in 1..rounds) {
        if (shouldStop()) return
        runRound(round)
        if (round < rounds && intervalMs > 0 && !shouldStop()) waitBetweenRounds(intervalMs)
    }
}

/** Native callbacks and the final response can contain the same terminal result. */
internal class BatchProvisioningRoundLog(
    private val roundLabel: String,
    private val writeLog: (String, Boolean) -> Unit
) {
    private val loggedDevices = mutableSetOf<String>()

    @Synchronized
    fun record(result: OrbBleBatchProvisionResult) {
        if (result.state !in listOf(3, 4) || !loggedDevices.add(deviceKey(result.deviceAddress))) return
        writeLog(
            "$roundLabel device=${result.deviceName.ifBlank { result.deviceAddress }}, address=${result.deviceAddress}, " +
                "state=${batchStateName(result.state)}, status=${result.status}, wifiResult=${result.wifiResult}, " +
                "ipResult=${result.ipResult}, ip=${result.ipAddress}, reason=${result.reason.ifBlank { "<empty>" }}\n" +
                "queue=${result.queueElapsedMs} ms, connect=${result.connectElapsedMs} ms, " +
                "configure=${result.configureElapsedMs} ms, ip=${result.ipElapsedMs} ms, total=${result.totalElapsedMs} ms",
            result.state == 4 || result.status != 0
        )
    }

    @Synchronized
    fun recordMissing(device: SharedDevice, reason: String) {
        if (!loggedDevices.add(device.key)) return
        val deviceReason = device.reason.ifBlank { "" }
        val source = if (deviceReason.isNotBlank()) "reason" else "batchError"
        val finalReason = deviceReason.ifBlank { reason }
        writeLog("$roundLabel device=${device.displayName}, address=${device.address}, state=Failed, " +
            "no terminal device result, $source=${finalReason.ifBlank { "<empty>" }}", true)
    }
}

internal data class BatchStressReportLine(val text: String, val isError: Boolean = false)

private data class BatchStressDeviceSummary(
    val name: String,
    val address: String,
    val succeeded: Boolean,
    val result: OrbBleBatchProvisionResult?,
    val failureReason: String
)

private data class BatchStressRoundSummary(
    val round: Int,
    val elapsedMs: Long,
    val devices: List<BatchStressDeviceSummary>,
    val errorMessage: String
) {
    val succeeded: Int get() = devices.count { it.succeeded }
    val failed: Int get() = devices.size - succeeded
    val passed: Boolean get() = failed == 0 && errorMessage.isBlank()
}

/** Keeps immutable round results independently of the current device rows and the live log limit. */
internal class BatchProvisioningStressReport(
    private val plannedRounds: Int,
    private val intervalSeconds: Int,
    private val stopOnFailure: Boolean
) {
    private val rounds = mutableListOf<BatchStressRoundSummary>()

    fun recordRound(round: Int, devices: List<SharedDevice>, elapsedMs: Long, errorMessage: String) {
        val snapshots = devices.map { device ->
            val result = device.batchResult?.takeIf { it.state in listOf(3, 4) }
            val succeeded = result?.let { it.state == 3 && it.status == 0 } == true
            val reason = if (succeeded) "" else result?.reason?.takeIf { it.isNotBlank() }
                ?: device.reason.takeIf { it.isNotBlank() }
                ?: errorMessage.takeIf { it.isNotBlank() }
                ?: if (result == null) "No terminal device result returned." else "Device failed without error details."
            BatchStressDeviceSummary(device.displayName, device.address, succeeded, result, reason)
        }
        rounds += BatchStressRoundSummary(round, elapsedMs, snapshots, errorMessage)
    }

    fun render(outcome: String): List<BatchStressReportLine> = buildList {
        add(BatchStressReportLine("=== Provisioning stress test report: $outcome ==="))
        add(BatchStressReportLine("Rounds: ${rounds.size}/$plannedRounds executed, ${rounds.count { it.passed }} passed, " +
            "${rounds.count { !it.passed }} failed, ${plannedRounds - rounds.size} not run"))
        add(BatchStressReportLine("Device attempts: ${rounds.sumOf { it.succeeded.toLong() }} succeeded, " +
            "${rounds.sumOf { it.failed.toLong() }} failed; interval=$intervalSeconds s, " +
            "onFailure=${if (stopOnFailure) "stop" else "continue"}"))
        rounds.forEach { round ->
            add(BatchStressReportLine("Round ${round.round}/$plannedRounds: ${if (round.passed) "PASSED" else "FAILED"}, " +
                "${round.succeeded}/${round.devices.size} succeeded, ${round.failed} failed, elapsed=${round.elapsedMs} ms", !round.passed))
            if (round.errorMessage.isNotBlank()) add(BatchStressReportLine("  Round error: ${round.errorMessage}", true))
            round.devices.forEach { device ->
                val result = device.result
                val details = if (result == null) "no terminal device result" else
                    "status=${result.status}, wifiResult=${result.wifiResult}, ipResult=${result.ipResult}, " +
                        "ip=${result.ipAddress}, total=${result.totalElapsedMs} ms"
                add(BatchStressReportLine("  [${if (device.succeeded) "Succeeded" else "Failed"}] " +
                    "device=${device.name}, address=${device.address}, $details" +
                    if (device.succeeded) "" else ", reason=${device.failureReason}", !device.succeeded))
            }
        }
        add(BatchStressReportLine("=== End of provisioning stress test report ==="))
    }
}
