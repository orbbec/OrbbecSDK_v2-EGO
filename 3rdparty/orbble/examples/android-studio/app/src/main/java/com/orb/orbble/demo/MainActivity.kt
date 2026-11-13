package com.orb.orbble.demo

import android.bluetooth.BluetoothManager
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Rect
import android.graphics.Typeface
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import android.provider.Settings
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.widget.AppCompatRadioButton
import androidx.core.widget.doAfterTextChanged
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.doOnLayout
import androidx.lifecycle.ViewModelProvider
import com.orb.orbble.OrbBleBatchProvisionResult
import com.orb.orbble.OrbBleNative
import com.orb.orbble.OrbBlePermissions
import com.orb.orbble.demo.databinding.ActivityMainBinding
import com.orb.orbble.demo.databinding.DeviceSheetBinding
import com.orb.orbble.demo.databinding.ItemSharedDeviceBinding
import com.google.android.material.bottomsheet.BottomSheetBehavior
import com.google.android.material.bottomsheet.BottomSheetDialog
import com.google.android.material.button.MaterialButton
import com.google.android.material.snackbar.Snackbar
import kotlinx.coroutines.Job
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.nio.charset.StandardCharsets
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class MainActivity : AppCompatActivity() {
    private lateinit var binding: ActivityMainBinding
    private lateinit var model: DemoViewModel
    private val uiScope = MainScope()
    private var stateCollector: Job? = null
    private var timer: Job? = null
    private var deviceDialog: BottomSheetDialog? = null
    private var deviceSheet: DeviceSheetBinding? = null
    private val deviceRows = linkedMapOf<String, ItemSharedDeviceBinding>()
    private var logDialog: BottomSheetDialog? = null
    private var logSheetText: TextView? = null
    private var lastWifiSsids: List<String>? = null
    private var lastBatchRows: List<String>? = null
    private var permissionsGranted = false
    private var scanAvailable = false
    private var keyboardVisible = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)
        configureInputLayout()
        // Register the self-developed Android BLE bridge before any native
        // client is created; the vendor backend ignores this registration.
        OrbBleNative.initialize(applicationContext)
        model = ViewModelProvider(this)[DemoViewModel::class.java]

        // Enable native diagnostics: logcat (tag OrbBle) + file for offline analysis.
        val logFile = java.io.File(getExternalFilesDir(null), "orbble_trace.log")
        model.enableDiagnostics(logFile.absolutePath, true)
        // Headless coverage run: exercises every ViewModel operation once and writes a
        // report beside the native trace. Launch with --ez orbble_selftest true.
        if (savedInstanceState == null && intent?.getBooleanExtra(EXTRA_SELF_TEST, false) == true) {
            DemoSelfTest(
                model,
                applicationContext,
                intent.getStringExtra(EXTRA_SELF_TEST_SSID),
                intent.getStringExtra(EXTRA_SELF_TEST_PASSWORD),
                intent.getStringExtra(EXTRA_SELF_TEST_TARGET)
            ).start()
        }
        savedInstanceState?.getBoolean("batchStopOnFailure", true)?.let { stopOnFailure ->
            binding.batchFailurePolicyTabs.check(if (stopOnFailure) R.id.batchFailureStopButton else R.id.batchFailureContinueButton)
        }
        bindActions()
        binding.mainNavigationTabs.addOnButtonCheckedListener { _, id, checked ->
            if (checked) model.showTools(id == R.id.toolsTabButton)
        }
        binding.provisioningModeTabs.addOnButtonCheckedListener { _, id, checked ->
            if (checked) model.showBatch(id == R.id.batchProvisionModeButton)
        }
        render(model.state.value)
        if (savedInstanceState == null) {
            model.log("Android BLE runtime: sdk=${Build.VERSION.SDK_INT}, manufacturer=${Build.MANUFACTURER}, model=${Build.MODEL}")
            requestBluetoothPermissionsIfNeeded()
        }
        if (savedInstanceState?.getBoolean("deviceSheetOpen") == true) showDeviceSheet()
        if (savedInstanceState?.getBoolean("logSheetOpen") == true) showLogSheet()
    }

    private fun configureInputLayout() {
        WindowCompat.setDecorFitsSystemWindows(window, false)
        ViewCompat.setOnApplyWindowInsetsListener(binding.root) { view, insets ->
            val bars = insets.getInsets(WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout())
            val keyboard = insets.getInsets(WindowInsetsCompat.Type.ime())
            keyboardVisible = insets.isVisible(WindowInsetsCompat.Type.ime())
            view.setPadding(bars.left, bars.top, bars.right, maxOf(bars.bottom, keyboard.bottom))

            // Keep scan controls and the current device fixed, but reserve space for the form.
            val detailsVisibility = if (keyboardVisible) View.GONE else View.VISIBLE
            listOf(
                binding.topAppBar, binding.operationStatusBar, binding.runtimeStateText,
                binding.scanStateText, binding.currentDeviceDetailsText,
                binding.sharedDeviceActions, binding.logActions
            ).forEach { it.visibility = detailsVisibility }
            binding.currentDeviceText.maxLines = if (keyboardVisible) 1 else 2
            binding.mainNavigationTabs.visibility = if (keyboardVisible) View.GONE else View.VISIBLE

            if (keyboardVisible) view.doOnLayout { scrollFocusedInputIntoView(it) }
            insets
        }
        binding.root.viewTreeObserver.addOnGlobalFocusChangeListener { _, focused ->
            if (focused is EditText) {
                focused.post {
                    if (keyboardVisible) scrollFocusedInputIntoView(binding.root)
                }
            }
        }
        ViewCompat.requestApplyInsets(binding.root)
    }

    private fun scrollFocusedInputIntoView(root: View) {
        val input = root.findFocus() as? EditText ?: return
        val rectangle = Rect(0, -12.dp, input.width, input.height + 12.dp)
        input.requestRectangleOnScreen(rectangle, true)
    }

    override fun onStart() {
        super.onStart()
        updateRuntimeIndicators()
        stateCollector = uiScope.launch { model.state.collect { render(it) } }
        timer = uiScope.launch {
            while (isActive) {
                renderOperation(model.state.value)
                updateRuntimeIndicators()
                updateActionControls(model.state.value)
                renderDeviceSheet(model.state.value)
                delay(1000)
            }
        }
    }

    override fun onStop() {
        stateCollector?.cancel()
        timer?.cancel()
        super.onStop()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        outState.putBoolean("deviceSheetOpen", deviceDialog?.isShowing == true)
        outState.putBoolean("logSheetOpen", logDialog?.isShowing == true)
        outState.putBoolean("batchStopOnFailure", binding.batchFailurePolicyTabs.checkedButtonId == R.id.batchFailureStopButton)
        super.onSaveInstanceState(outState)
    }

    override fun onDestroy() {
        deviceDialog?.dismiss()
        logDialog?.dismiss()
        uiScope.cancel()
        super.onDestroy()
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode != REQUEST_PERMISSIONS_CODE) return
        val granted = grantResults.isNotEmpty() && grantResults.all { it == PackageManager.PERMISSION_GRANTED }
        model.log(if (granted) "Bluetooth permissions granted." else "Bluetooth permissions denied. Grant permissions to scan and connect.")
        updateRuntimeIndicators()
        updateActionControls(model.state.value)
    }

    private fun bindActions() {
        binding.wifiSsidInput.doAfterTextChanged { renderWifiResults(model.state.value) }
        binding.requestPermissionsButton.setOnClickListener { requestBluetoothPermissionsIfNeeded() }
        binding.scanButton.setOnClickListener { if (ensureScanReady()) model.scan() }
        binding.manageDevicesButton.setOnClickListener { showDeviceSheet() }
        binding.runtimeStateText.setOnClickListener {
            if (!permissionsGranted) requestBluetoothPermissionsIfNeeded()
            else {
                val state = OrbBlePermissions.evaluateScanAvailability(this)
                val action = if (state.locationServiceRequired && !state.locationServiceEnabled) {
                    Settings.ACTION_LOCATION_SOURCE_SETTINGS
                } else Settings.ACTION_BLUETOOTH_SETTINGS
                startActivity(Intent(action))
            }
        }
        binding.connectSelectedDeviceButton.setOnClickListener {
            model.state.value.selectedDevices.singleOrNull()?.let { if (ensureScanReady()) model.connectByAddress(it.address) }
        }
        binding.disconnectButton.setOnClickListener { if (ensureBlePermissions()) model.disconnect() }
        binding.readButton.setOnClickListener {
            val target = validateGattInputs() ?: return@setOnClickListener
            if (ensureBlePermissions()) model.read(target.first, target.second)
        }
        binding.writeButton.setOnClickListener {
            val target = validateGattInputs() ?: return@setOnClickListener
            val payload = try {
                parsePayload(binding.writePayloadInput.text?.toString().orEmpty())
            } catch (ex: IllegalArgumentException) {
                reportValidation(ex.message.orEmpty())
                return@setOnClickListener
            }
            if (ensureBlePermissions()) model.write(target.first, target.second, payload)
        }
        binding.validateA004Button.setOnClickListener { if (ensureBlePermissions()) model.syncNames() }
        binding.configureWifiButton.setOnClickListener {
            val wifi = validateWifiInputs() ?: return@setOnClickListener
            if (ensureBlePermissions()) model.configureWifi(wifi.first, wifi.second)
        }
        binding.scanWifiButton.setOnClickListener {
            val ready = if (model.state.value.wifiScanNeedsDiscovery) ensureScanReady() else ensureBlePermissions()
            if (ready) model.scanWifi(binding.wifiScanPrefixInput.text?.toString()?.trim()?.ifEmpty { null })
        }
        binding.requestIpButton.setOnClickListener { if (ensureBlePermissions()) model.requestIp() }
        binding.batchProvisionButton.setOnClickListener {
            val wifi = validateWifiInputs() ?: return@setOnClickListener
            val timeout = binding.batchScanTimeoutInput.text?.toString()?.toIntOrNull()
            val rounds = binding.batchStressRoundsInput.text?.toString()?.toIntOrNull()
            if (rounds == null || rounds <= 0) {
                binding.batchStressRoundsInput.error = getString(R.string.batch_stress_rounds_invalid)
                reportValidation(getString(R.string.batch_stress_rounds_invalid))
                return@setOnClickListener
            }
            binding.batchStressRoundsInput.error = null
            val intervalSeconds = binding.batchStressIntervalInput.text?.toString()?.toIntOrNull()
            if (intervalSeconds == null || intervalSeconds < 0) {
                binding.batchStressIntervalInput.error = getString(R.string.batch_stress_interval_invalid)
                reportValidation(getString(R.string.batch_stress_interval_invalid))
                return@setOnClickListener
            }
            binding.batchStressIntervalInput.error = null
            val connectionLimit = binding.batchConcurrencyInput.text?.toString()?.toIntOrNull()
            if (connectionLimit == null || connectionLimit < 0) {
                binding.batchConcurrencyInput.error = getString(R.string.batch_concurrency_invalid)
                reportValidation(getString(R.string.batch_concurrency_invalid))
                return@setOnClickListener
            }
            binding.batchConcurrencyInput.error = null
            if (timeout == null || timeout <= 0) {
                reportValidation("Scan duration must be positive.")
                return@setOnClickListener
            }
            val stopOnFailure = binding.batchFailurePolicyTabs.checkedButtonId == R.id.batchFailureStopButton
            if (ensureScanReady()) {
                model.startNewLogFile(getExternalFilesDir(null))
                model.provisionBatch(wifi.first, wifi.second, timeout, rounds, intervalSeconds, stopOnFailure, connectionLimit)
            }
        }
        binding.stopBatchStressButton.setOnClickListener { model.stopBatchStress() }
        binding.logButton.setOnClickListener { showLogSheet() }
        binding.clearLogButton.setOnClickListener { model.clearLogs() }
        binding.openLogDirButton.setOnClickListener { openLogFileDir() }
    }

    private fun render(state: DemoUiState) {
        val tab = if (state.toolsPage) R.id.toolsTabButton else R.id.provisioningTabButton
        if (binding.mainNavigationTabs.checkedButtonId != tab) binding.mainNavigationTabs.check(tab)
        binding.provisioningPage.visibility = if (state.toolsPage) View.GONE else View.VISIBLE
        binding.toolsPage.visibility = if (state.toolsPage) View.VISIBLE else View.GONE
        val mode = if (state.batchMode) R.id.batchProvisionModeButton else R.id.singleProvisionModeButton
        if (binding.provisioningModeTabs.checkedButtonId != mode) binding.provisioningModeTabs.check(mode)
        binding.singleProvisionSection.visibility = if (state.batchMode) View.GONE else View.VISIBLE
        binding.batchProvisionSection.visibility = if (state.batchMode) View.VISIBLE else View.GONE
        binding.deviceSummaryText.text = getString(R.string.shared_device_counts, state.devices.count { it.address.isNotBlank() }, state.selectedDevices.size)
        binding.scanStateText.text = state.scanMessage + if (!state.scanning && state.lastScanAt > 0) " · ${timeOf(state.lastScanAt)}" else ""
        val current = state.currentDevice
        val connecting = state.devices.firstOrNull { it.key == state.connectingDeviceKey }
        binding.connectionStatusText.text = when {
            current != null -> getString(R.string.connection_connected)
            connecting != null -> "Connecting"
            else -> getString(R.string.connection_idle)
        }
        binding.currentDeviceText.text = if (current == null) {
            connecting?.let { "Connecting: ${it.displayName}" } ?: getString(R.string.current_device_empty)
        } else getString(R.string.current_device_label, current.displayName)
        binding.currentDeviceDetailsText.text = current?.let {
            advertisementText(it) + listOf(it.mtu?.let { mtu -> "MTU $mtu" }, ipText(it).takeIf { text -> text.isNotBlank() })
                .filterNotNull().joinToString(prefix = if (it.mtu != null || it.ipAddress.isNotBlank()) "\n" else "", separator = " · ")
        } ?: getString(R.string.current_device_hint)
        val target = current?.displayName ?: "connect a device first"
        binding.singleTargetText.text = getString(R.string.single_device_target, target)
        binding.toolsTargetText.text = getString(R.string.single_device_target, target)
        binding.batchTargetText.text = if (state.batchStressRunning || state.batchRunning) {
            "This run: ${state.batchKeys.size} device(s)\nSelected for next run: ${state.selectedDevices.size}"
        } else getString(R.string.batch_device_target, state.selectedDevices.size) + "\n" + getString(R.string.batch_provision_hint)
        binding.nameSyncTargetText.text = "Receiver: $target\nSources: ${state.selectedDevices.count { it.name.isNotBlank() }} selected named device(s)"
        renderOperation(state)
        updateActionControls(state)
        renderDeviceSheet(state)
        renderBatchResults(state)
        renderWifiResults(state)
        binding.logButton.text = getString(R.string.open_logs_with_count, state.logs.size)
        logSheetText?.text = formatLogs(state)
    }

    private fun renderOperation(state: DemoUiState) {
        binding.operationProgress.visibility = if (state.busy) View.VISIBLE else View.GONE
        val elapsed = if (state.busy) SystemClock.elapsedRealtime() - state.operationStartedAt else state.operationElapsedMs
        val waitingSeconds = ((state.batchStressNextRoundAt - SystemClock.elapsedRealtime() + 999) / 1000).coerceAtLeast(0)
        val phase = when {
            state.batchStressRunning && state.batchStressFailureStopRequested -> getString(R.string.batch_stress_failing)
            state.batchStressRunning && state.batchStressStopRequested -> getString(R.string.batch_stress_stopping)
            state.batchStressRunning && state.batchStressNextRoundAt > 0 -> getString(R.string.batch_stress_waiting, waitingSeconds)
            else -> state.operationPhase
        }
        binding.operationStateText.text = if (state.operationName.isEmpty()) getString(R.string.operation_idle)
        else "$phase · ${String.format(Locale.US, "%.1f", elapsed / 1000.0)} s"
        binding.batchStressProgressText.visibility = if (state.batchStressCurrentRound > 0 || state.batchStressRunning || state.batchStressStopRequested) View.VISIBLE else View.GONE
        val status = when {
            state.batchStressRunning && state.batchStressFailureStopRequested -> getString(R.string.batch_stress_failing)
            state.batchStressFailureStopRequested -> getString(R.string.batch_stress_failed) + "\n${state.batchStressFailureReason}"
            state.batchStressRunning && state.batchStressStopRequested -> getString(R.string.batch_stress_stopping)
            state.batchStressRunning && state.batchStressNextRoundAt > 0 -> getString(R.string.batch_stress_waiting, waitingSeconds)
            state.batchStressRunning -> ""
            state.batchStressStopRequested -> getString(R.string.batch_stress_stopped)
            state.batchStressFailureReason.isNotBlank() -> getString(R.string.batch_stress_complete_with_failures) + "\n${state.batchStressFailureReason}"
            else -> getString(R.string.batch_stress_complete)
        }
        val failurePolicy = getString(if (state.batchStressStopOnFailure) R.string.batch_failure_stop else R.string.batch_failure_continue)
        binding.batchStressProgressText.text = getString(R.string.batch_stress_progress,
            state.batchStressCurrentRound, state.batchStressTotalRounds, state.batchStressCompletedRounds,
            state.batchStressSucceeded, state.batchStressFailed, state.batchStressIntervalSeconds) +
            "\n" + getString(R.string.batch_failure_policy_progress, failurePolicy) + if (status.isNotBlank()) "\n$status" else ""
    }

    private fun updateActionControls(state: DemoUiState) {
        val idle = !state.busy
        val connected = idle && permissionsGranted && state.currentDevice != null
        binding.scanButton.isEnabled = idle
        binding.requestPermissionsButton.isEnabled = idle
        binding.connectSelectedDeviceButton.isEnabled = idle && scanAvailable && state.selectedDevices.singleOrNull()?.key != state.currentDeviceKey && state.selectedDevices.size == 1
        binding.disconnectButton.isEnabled = connected
        listOf(binding.readButton, binding.writeButton, binding.configureWifiButton, binding.requestIpButton)
            .forEach { it.isEnabled = connected }
        binding.scanWifiButton.isEnabled = idle && permissionsGranted && state.wifiScanCandidates.isNotEmpty() &&
            (!state.wifiScanNeedsDiscovery || scanAvailable)
        binding.validateA004Button.isEnabled = connected && state.selectedDevices.map { it.name }.filter { it.isNotBlank() }.let { names ->
            names.isNotEmpty() && names.size <= 8 && names.all { it.toByteArray(StandardCharsets.UTF_8).size <= 32 }
        }
        binding.batchProvisionButton.isEnabled = idle && state.selectedDevices.isNotEmpty()
        binding.batchStressRoundsInput.isEnabled = idle
        binding.batchStressIntervalInput.isEnabled = idle
        binding.batchConcurrencyInput.isEnabled = idle
        binding.batchFailureStopButton.isEnabled = idle
        binding.batchFailureContinueButton.isEnabled = idle
        binding.stopBatchStressButton.visibility = if (state.batchStressRunning) View.VISIBLE else View.GONE
        binding.stopBatchStressButton.isEnabled = state.batchStressRunning && !state.batchStressStopRequested && !state.batchStressFailureStopRequested
        deviceSheet?.let { sheet ->
            sheet.connectByAddressButton.isEnabled = idle && scanAvailable && state.manualAddress.isNotBlank()
            sheet.connectByNameButton.isEnabled = idle && scanAvailable && state.manualName.isNotBlank()
        }
    }

    private fun showDeviceSheet() {
        if (deviceDialog != null) return
        val sheet = DeviceSheetBinding.inflate(layoutInflater)
        deviceSheet = sheet
        val state = model.state.value
        sheet.deviceSearchInput.setText(state.deviceQuery)
        sheet.deviceNameInput.setText(state.manualName)
        sheet.deviceAddressInput.setText(state.manualAddress)
        sheet.deviceSearchInput.doAfterTextChanged { model.setQuery(it?.toString().orEmpty()) }
        sheet.deviceNameInput.doAfterTextChanged { model.setManualName(it?.toString().orEmpty()) }
        sheet.deviceAddressInput.doAfterTextChanged { model.setManualAddress(it?.toString().orEmpty()) }
        sheet.selectAllButton.setOnClickListener { model.selectAll(true) }
        sheet.clearSelectionButton.setOnClickListener { model.selectAll(false) }
        sheet.useSelectedDevicesButton.setOnClickListener {
            if (model.state.value.selectedDevices.size > 1) model.showBatch(true)
            model.showTools(false)
            deviceDialog?.dismiss()
        }
        sheet.manualConnectionToggleButton.setOnClickListener { model.toggleManualConnection() }
        sheet.connectByAddressButton.setOnClickListener { if (ensureScanReady()) model.connectByAddress(model.state.value.manualAddress) }
        sheet.connectByNameButton.setOnClickListener { if (ensureScanReady()) model.connectByName(model.state.value.manualName) }
        val dialog = BottomSheetDialog(this)
        dialog.setContentView(sheet.root)
        sheet.root.layoutParams.height = (resources.displayMetrics.heightPixels * 0.82f).toInt()
        dialog.setOnDismissListener {
            deviceDialog = null
            deviceSheet = null
            deviceRows.clear()
        }
        deviceDialog = dialog
        renderDeviceSheet(state)
        updateActionControls(state)
        dialog.show()
        dialog.behavior.state = BottomSheetBehavior.STATE_EXPANDED
    }

    private fun renderDeviceSheet(state: DemoUiState) {
        val sheet = deviceSheet ?: return
        sheet.selectionSummaryText.text = getString(R.string.device_selection_summary, state.selectedDevices.size)
        sheet.useSelectedDevicesButton.text = getString(R.string.use_selected_devices, state.selectedDevices.size)
        sheet.manualConnectionSection.visibility = if (state.manualConnectionVisible) View.VISIBLE else View.GONE
        sheet.manualConnectionToggleButton.setText(if (state.manualConnectionVisible) R.string.hide_manual_connection else R.string.show_manual_connection)
        val query = state.deviceQuery.trim()
        val devices = state.devices.filter { query.isEmpty() || it.name.contains(query, true) || it.address.contains(query, true) }
        sheet.deviceListEmpty.visibility = if (devices.isEmpty()) View.VISIBLE else View.GONE
        sheet.deviceListEmpty.setText(if (state.devices.isEmpty()) R.string.a004_device_list_empty else R.string.no_matching_devices)
        val keys = devices.map { it.key }
        if (deviceRows.keys.toList() != keys) {
            val oldRows = deviceRows.toMap()
            sheet.deviceList.removeAllViews()
            deviceRows.clear()
            devices.forEach { device ->
                val row = oldRows[device.key] ?: ItemSharedDeviceBinding.inflate(layoutInflater, sheet.deviceList, false)
                deviceRows[device.key] = row
                sheet.deviceList.addView(row.root)
            }
        }
        devices.forEach { device ->
            val row = deviceRows.getValue(device.key)
            row.deviceSelection.setOnCheckedChangeListener(null)
            row.deviceSelection.text = device.displayName
            row.deviceSelection.isChecked = device.selected
            row.deviceSelection.isEnabled = device.selectable
            row.deviceSelection.setOnCheckedChangeListener { _, selected -> model.selectDevice(device.key, selected) }
            row.deviceConnectionState.text = when (device.key) {
                state.currentDeviceKey -> "Connected"
                state.connectingDeviceKey -> "Connecting"
                else -> if (state.batchRunning && device.key in state.batchKeys && device.batchResult?.state in listOf(2, 5)) "Batch session" else ""
            }
            val freshness = when {
                device.lastSeenAt == 0L -> ""
                state.scanning && device.seenInScan != state.scanGeneration -> " · Not seen yet"
                !state.scanning && device.seenInScan < state.completedScanGeneration -> " · Not seen in latest discovery scan"
                else -> ""
            }
            row.deviceAdvertisement.text = advertisementText(device) + freshness
            row.deviceBusinessState.text = listOf(device.wifiState, ipText(device)).filter { it.isNotBlank() }.joinToString("\n")
                .ifBlank { "No provisioning result" }
            val expanded = device.key in state.expandedDeviceKeys
            row.deviceDetails.visibility = if (expanded) View.VISIBLE else View.GONE
            row.deviceDetails.text = buildString {
                if (device.lastSeenAt > 0) append("Last seen: ${timeOf(device.lastSeenAt)}\n")
                device.mtu?.let { append("Last negotiated MTU: $it\n") }
                if (device.resultUpdatedAt > 0) append("Result updated: ${timeOf(device.resultUpdatedAt)}\n")
                device.batchResult?.let { append(formatBatchRow(it)); append("\n") }
                if (device.batchResult == null && device.reason.isNotBlank()) append(device.reason + "\n")
                if (device.name.isBlank()) append("Name sync unavailable: unnamed device.")
                else if (device.name.toByteArray(StandardCharsets.UTF_8).size > 32) append("Name sync unavailable: name exceeds 32 UTF-8 bytes.")
            }.ifBlank { "No additional device information." }
            row.deviceDetailsButton.setText(if (expanded) R.string.hide_details else R.string.device_details)
            row.deviceDetailsButton.setOnClickListener { model.toggleDetails(device.key) }
            row.connectDeviceButton.isEnabled = !state.busy && scanAvailable && device.selectable && device.key != state.currentDeviceKey
            row.connectDeviceButton.setOnClickListener { if (ensureScanReady()) model.connectByAddress(device.address) }
        }
    }

    private fun advertisementText(device: SharedDevice): String = buildString {
        append(device.address.ifBlank { "Address unavailable for name connection" })
        device.rssi?.let { append(" · RSSI $it dBm") }
        if (device.address.isNotBlank() && !device.connectable) append(" · Not connectable")
    }

    private fun ipText(device: SharedDevice): String = if (device.ipAddress.isBlank()) ""
    else "Last IP: ${device.ipAddress} (${timeOf(device.ipUpdatedAt)})"

    private fun renderBatchResults(state: DemoUiState) {
        val devices = state.batchDevices
        val succeeded = devices.count { it.batchResult?.state == 3 }
        val completed = devices.count { it.batchResult?.state in listOf(3, 4) || (!state.batchRunning && it.wifiState == "Failed") }
        val summary = if (devices.isEmpty()) getString(R.string.batch_result_empty)
        else getString(R.string.batch_progress_count, completed, state.batchKeys.size, succeeded)
        val roundPrefix = if (state.batchStressCurrentRound > 0) "Round ${state.batchStressCurrentRound}/${state.batchStressTotalRounds} · " else ""
        binding.batchResultSummary.text = roundPrefix + summary + if (state.batchError.isNotBlank()) "\n${state.batchError}" else ""
        val rows = devices.map { device ->
            device.batchResult?.let { formatBatchRow(it) } ?: "[${device.wifiState}] ${device.displayName}\n${device.address}\n${device.reason}"
        }
        if (lastBatchRows == rows) return
        lastBatchRows = rows
        binding.batchResultList.removeAllViews()
        rows.forEach { text ->
            val row = TextView(this).apply {
                typeface = Typeface.MONOSPACE
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                setTextColor(themeColor(com.google.android.material.R.attr.colorOnSurfaceVariant))
                setBackgroundColor(themeColor(com.google.android.material.R.attr.colorSurfaceVariant))
                setPadding(12.dp, 10.dp, 12.dp, 10.dp)
                this.text = text
                setTextIsSelectable(true)
            }
            binding.batchResultList.addView(row, LinearLayout.LayoutParams(-1, -2).apply { bottomMargin = 8.dp })
        }
    }

    private fun formatBatchRow(result: OrbBleBatchProvisionResult): String = buildString {
        append("[${batchStateName(result.state)}] ${result.deviceName.ifBlank { result.deviceAddress }}\n")
        append(result.deviceAddress)
        if (result.ipAddress.isNotBlank()) append(" · IP=${result.ipAddress}")
        append("\nstatus=${result.status} · wifiResult=${result.wifiResult} · ipResult=${result.ipResult}")
        append("\nqueue=${result.queueElapsedMs} ms · connect=${result.connectElapsedMs} ms")
        append("\nconfigure=${result.configureElapsedMs} ms · ip=${result.ipElapsedMs} ms")
        append("\ntotal=${result.totalElapsedMs} ms")
        if (result.reason.isNotBlank()) append("\n${result.reason}")
    }

    private fun renderWifiResults(state: DemoUiState) {
        binding.wifiScanTargetText.text = when {
            state.selectedDevices.size > 1 -> getString(R.string.wifi_scan_random_hint, state.selectedDevices.size)
            state.selectedDevices.size == 1 -> getString(R.string.wifi_scan_selected_hint, state.selectedDevices.single().displayName)
            state.currentDevice != null -> getString(R.string.wifi_scan_current_hint, state.currentDevice!!.displayName)
            else -> getString(R.string.wifi_scan_results_empty)
        }
        val source = state.wifiScanDevice
        binding.wifiScanSourceText.visibility = if (source == null) View.GONE else View.VISIBLE
        binding.wifiScanSourceText.text = source?.let {
            getString(R.string.wifi_scan_source, it.displayName) +
                it.address.takeIf { address -> address.isNotBlank() && address != it.displayName }?.let { address -> "\n$address" }.orEmpty()
        }.orEmpty()
        binding.wifiScanResultsSummary.visibility = if (state.wifiScanUpdatedAt > 0) View.VISIBLE else View.GONE
        binding.wifiScanResultsSummary.text = if (state.wifiScanUpdatedAt > 0) {
            getString(R.string.wifi_scan_results_summary, state.wifiSsids.size, timeOf(state.wifiScanUpdatedAt))
        } else ""
        binding.wifiScanResultsEmpty.text = when {
            state.wifiScanRunning && state.connectingDeviceKey != null -> getString(R.string.wifi_scan_connecting)
            state.wifiScanRunning -> getString(R.string.wifi_scan_fetching)
            state.wifiScanError.isNotBlank() -> state.wifiScanError
            state.wifiScanUpdatedAt > 0 -> getString(R.string.wifi_scan_no_results)
            else -> getString(R.string.wifi_scan_results_empty)
        }
        binding.wifiScanResultsEmpty.setTextColor(themeColor(if (state.wifiScanError.isNotBlank()) {
            com.google.android.material.R.attr.colorError
        } else com.google.android.material.R.attr.colorOnSurfaceVariant))
        if (lastWifiSsids != state.wifiSsids) {
            lastWifiSsids = state.wifiSsids
            binding.wifiScanResultsList.removeAllViews()
            state.wifiSsids.forEach { ssid ->
                val radio = AppCompatRadioButton(this).apply {
                    id = View.generateViewId()
                    text = ssid
                    minHeight = 48.dp
                    setOnClickListener {
                        binding.wifiSsidInput.setText(ssid)
                        model.log("Selected Wi-Fi SSID: $ssid")
                    }
                }
                binding.wifiScanResultsList.addView(radio)
            }
            if (state.wifiSsids.size == 1 && binding.wifiSsidInput.text.isNullOrBlank() && !binding.wifiSsidInput.hasFocus()) {
                binding.wifiSsidInput.setText(state.wifiSsids.single())
            }
        }
        val resultsHeight = if (state.wifiSsids.size > 4) 208.dp else LinearLayout.LayoutParams.WRAP_CONTENT
        if (binding.wifiScanResultsScroll.layoutParams.height != resultsHeight) {
            binding.wifiScanResultsScroll.layoutParams = binding.wifiScanResultsScroll.layoutParams.apply { height = resultsHeight }
        }
        binding.wifiScanResultsScroll.visibility = if (state.wifiSsids.isEmpty()) View.GONE else View.VISIBLE
        binding.wifiScanResultsEmpty.visibility = if (state.wifiSsids.isEmpty()) View.VISIBLE else View.GONE
        val selected = binding.wifiSsidInput.text?.toString().orEmpty()
        for (index in 0 until binding.wifiScanResultsList.childCount) {
            val radio = binding.wifiScanResultsList.getChildAt(index) as AppCompatRadioButton
            radio.isEnabled = !state.busy
            radio.isChecked = radio.text.toString() == selected
        }
    }

    private fun showLogSheet() {
        if (logDialog != null) return
        val content = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setPadding(16.dp, 12.dp, 16.dp, 16.dp) }
        val actions = LinearLayout(this).apply { gravity = Gravity.CENTER_VERTICAL }
        val title = TextView(this).apply { setText(R.string.log_title); textSize = 20f }
        actions.addView(title, LinearLayout.LayoutParams(0, -2, 1f))
        val copy = MaterialButton(this, null, com.google.android.material.R.attr.materialButtonOutlinedStyle).apply {
            setText(R.string.copy_logs)
            setOnClickListener {
                val clipboard = getSystemService(CLIPBOARD_SERVICE) as ClipboardManager
                clipboard.setPrimaryClip(ClipData.newPlainText(getString(R.string.log_title), formatLogs(model.state.value)))
                model.log("Logs copied to clipboard.")
            }
        }
        val clear = MaterialButton(this, null, com.google.android.material.R.attr.materialButtonOutlinedStyle).apply {
            setText(R.string.clear_log_button)
            setOnClickListener { model.clearLogs() }
        }
        actions.addView(copy)
        actions.addView(clear)
        val text = TextView(this).apply {
            typeface = Typeface.MONOSPACE
            textSize = 12f
            setPadding(0, 12.dp, 0, 0)
            setTextIsSelectable(true)
            this.text = formatLogs(model.state.value)
        }
        val scroll = ScrollView(this).apply { addView(text) }
        content.addView(actions)
        content.addView(scroll, LinearLayout.LayoutParams(-1, (resources.displayMetrics.heightPixels * 0.6f).toInt()))
        val dialog = BottomSheetDialog(this)
        dialog.setContentView(content)
        dialog.setOnDismissListener { logDialog = null; logSheetText = null }
        logSheetText = text
        logDialog = dialog
        dialog.show()
    }

    private fun openLogFileDir() {
        val dir = getExternalFilesDir(null) ?: run {
            model.log("External files directory unavailable.")
            return
        }
        val logFile = dir.listFiles()
            ?.filter { f -> f.name.startsWith("orbble_") && f.name.endsWith(".log") }
            ?.maxByOrNull { f -> f.lastModified() }
            ?: run {
                model.log("No log file found. Start a batch stress test first.")
                model.log("Log directory: ${dir.absolutePath}")
                return
            }
        try {
            val authority = "$packageName.fileprovider"
            val uri = androidx.core.content.FileProvider.getUriForFile(this, authority, logFile)
            val viewIntent = android.content.Intent(android.content.Intent.ACTION_VIEW).apply {
                setDataAndType(uri, "text/plain")
                addFlags(android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            startActivity(android.content.Intent.createChooser(viewIntent, "Open log file"))
        } catch (ex: Exception) {
            model.log("Cannot open log file: ${ex.message}. Path: ${logFile.absolutePath}")
        }
    }

    private fun formatLogs(state: DemoUiState) = state.logs.joinToString("\n").ifEmpty { getString(R.string.log_empty) }
    private fun timeOf(timestamp: Long): String = SimpleDateFormat("HH:mm:ss", Locale.US).format(Date(timestamp))
    private val Int.dp: Int get() = (this * resources.displayMetrics.density).toInt()
    private fun themeColor(attribute: Int): Int = TypedValue().also { theme.resolveAttribute(attribute, it, true) }.data

    private fun validateGattInputs(): Pair<String, String>? {
        val service = binding.gattServiceUuidInput.text?.toString().orEmpty().trim()
        val characteristic = binding.gattCharacteristicUuidInput.text?.toString().orEmpty().trim()
        if (service.isEmpty() || characteristic.isEmpty()) {
            reportValidation("Enter a service UUID and characteristic UUID.")
            return null
        }
        return service to characteristic
    }

    private fun validateWifiInputs(): Pair<String, String>? {
        val ssid = binding.wifiSsidInput.text?.toString().orEmpty().trim()
        if (ssid.isEmpty()) { reportValidation("Enter a Wi-Fi SSID."); return null }
        return ssid to binding.wifiPasswordInput.text?.toString().orEmpty()
    }

    private fun parsePayload(text: String): ByteArray {
        val trimmed = text.trim()
        if (!trimmed.startsWith("hex:", true)) return trimmed.toByteArray(StandardCharsets.UTF_8)
        val compact = trimmed.substring(4).replace(Regex("[^0-9A-Fa-f]"), "")
        require(compact.isNotEmpty() && compact.length % 2 == 0) { "Hex payload must contain complete byte pairs." }
        return ByteArray(compact.length / 2) { compact.substring(it * 2, it * 2 + 2).toInt(16).toByte() }
    }

    private fun reportValidation(message: String) {
        model.log(message)
        Snackbar.make(binding.root, message, Snackbar.LENGTH_LONG).show()
    }

    private fun updateRuntimeIndicators() {
        val state = OrbBlePermissions.evaluateScanAvailability(this)
        permissionsGranted = state.granted
        val adapter = (getSystemService(BLUETOOTH_SERVICE) as? BluetoothManager)?.adapter
        val bluetooth = if (!permissionsGranted) null else try { adapter?.isEnabled == true } catch (_: SecurityException) { null }
        scanAvailable = state.canScan && bluetooth == true
        binding.runtimeStateText.text = when {
            adapter == null -> "Bluetooth adapter unavailable"
            !permissionsGranted -> "Bluetooth permissions needed · tap to grant"
            bluetooth != true -> "Bluetooth is off · tap to enable"
            !state.canScan -> "Location services needed · tap to enable"
            else -> "Bluetooth on · permissions granted"
        }
        binding.requestPermissionsButton.visibility = if (permissionsGranted) View.GONE else View.VISIBLE
        binding.scanButton.visibility = if (permissionsGranted) View.VISIBLE else View.GONE
    }

    private fun ensureBlePermissions(): Boolean {
        if (OrbBlePermissions.missingRuntimePermissions(this).isEmpty()) return true
        requestBluetoothPermissionsIfNeeded()
        return false
    }

    private fun ensureScanReady(): Boolean {
        updateRuntimeIndicators()
        if (!ensureBlePermissions()) return false
        if (!scanAvailable) {
            reportValidation(binding.runtimeStateText.text.toString())
            return false
        }
        return true
    }

    private fun requestBluetoothPermissionsIfNeeded() {
        if (OrbBlePermissions.missingRuntimePermissions(this).isNotEmpty()) OrbBlePermissions.requestPermissions(this, REQUEST_PERMISSIONS_CODE)
        else updateRuntimeIndicators()
    }

    companion object {
        private const val REQUEST_PERMISSIONS_CODE = 1001
        private const val EXTRA_SELF_TEST = "orbble_selftest"
        private const val EXTRA_SELF_TEST_SSID = "orbble_selftest_ssid"
        private const val EXTRA_SELF_TEST_PASSWORD = "orbble_selftest_password"
        private const val EXTRA_SELF_TEST_TARGET = "orbble_selftest_target"
    }
}
