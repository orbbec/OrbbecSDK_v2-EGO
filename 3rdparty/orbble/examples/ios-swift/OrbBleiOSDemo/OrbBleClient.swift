import Foundation
import SwiftUI

final class OrbBleClient: ObservableObject {
    private static let defaultValidationMessage = "Tap Validate XCFramework to verify linking."
    private static let defaultScanMessage = "No BLE scan performed yet."
    private static let defaultA004Message = "Run a scan, select named BLE devices, then sync Bluetooth names."
    private static let defaultProvisioningMessage = "Fill the device and Wi-Fi fields, then run provisioning."
    private static let defaultIpMessage = "No IP request performed yet."
    private static let defaultLogMessage = "Demo log output will appear here."
    private static let requestIpRetryIntervalSeconds: TimeInterval = 1.0
    private static let requestIpMaxAttempts = 30

    @Published var validationMessage = defaultValidationMessage
    @Published var scanMessage = defaultScanMessage
    @Published var a004Message = defaultA004Message
    @Published var provisioningMessage = defaultProvisioningMessage
    @Published var ipMessage = defaultIpMessage
    @Published var logMessage = defaultLogMessage
    @Published var isScanning = false
    @Published var isSyncingA004 = false
    @Published var isProvisioning = false
    @Published var version = "v2.0.3"
    @Published var a004DeviceOptions: [A004DeviceOption] = []

    @Published var deviceName = "Orb_S234D6K1"
    @Published var deviceAddress = ""
    @Published var wifiName = ""
    @Published var wifiPassword = ""

    private struct RequestIpOutcome {
        let ipMessage: String
        let logMessage: String
    }

    func validateFramework() {
        var handle: OrbBleHandle? = nil
        let status = OrbBle_Create(&handle)

        if status == ORBBLE_STATUS_OK {
            if let handle = handle {
                OrbBle_Destroy(handle)
            }
            validationMessage = "OrbBle_Create() succeeded. The XCFramework is linked correctly."
        } else {
            validationMessage = "OrbBle_Create() failed with status: \(status)"
        }
    }

    func scanDevices() {
        resetOperationOutputs()
        isScanning = true
        scanMessage = "Scanning for 2 seconds..."
        a004Message = Self.defaultA004Message
        appendLog("Starting BLE scan.")

        let previousA004Selection = Dictionary(
            uniqueKeysWithValues: a004DeviceOptions.map { ($0.name, $0.selected) }
        )

        DispatchQueue.global(qos: .userInitiated).async {
            var handle: OrbBleHandle? = nil
            let createStatus = OrbBle_Create(&handle)
            guard createStatus == ORBBLE_STATUS_OK, let handle = handle else {
                DispatchQueue.main.async {
                    self.isScanning = false
                    self.scanMessage = "Session creation failed: \(createStatus)"
                    self.a004DeviceOptions = []
                }
                return
            }

            defer {
                OrbBle_Destroy(handle)
            }

            var count = 0
            let scanStatus = OrbBle_ScanDevices(handle, 2000, nil, &count)
            let lastError = self.readLastError(from: handle)
            var devices: [OrbBleDeviceInfo] = []
            var detailStatus = scanStatus
            var detailError = lastError

            if scanStatus == ORBBLE_STATUS_OK, count > 0 {
                devices = Array(repeating: OrbBleDeviceInfo(), count: count)
                var itemCount = count
                detailStatus = devices.withUnsafeMutableBufferPointer { buffer in
                    OrbBle_ScanDevices(handle, 2000, buffer.baseAddress, &itemCount)
                }
                detailError = self.readLastError(from: handle)

                if detailStatus == ORBBLE_STATUS_OK {
                    devices = Array(devices.prefix(itemCount))
                } else {
                    devices = []
                }
            }

            let namedOptions = self.makeA004DeviceOptions(
                from: devices,
                previousSelectionByName: previousA004Selection
            )
            let scanSummary = self.formatScanSummary(devices)

            DispatchQueue.main.async {
                self.isScanning = false

                if scanStatus == ORBBLE_STATUS_OK, detailStatus == ORBBLE_STATUS_OK {
                    self.a004DeviceOptions = namedOptions
                    self.scanMessage = scanSummary
                    self.a004Message = namedOptions.isEmpty
                        ? "Scan completed, but no named BLE devices are available for Bluetooth name sync."
                        : "Select 1 to \(Int(ORBBLE_A004_MAX_DEVICE_COUNT)) named BLE devices for Bluetooth name sync."
                    self.appendLog("Scan completed. Device count: \(devices.count), named: \(namedOptions.count)")
                } else if detailError.isEmpty {
                    self.a004DeviceOptions = []
                    self.scanMessage = "Scan failed with status: \(detailStatus)"
                    self.a004Message = "Device list was cleared because scan failed."
                    self.appendLog("Scan failed with status: \(detailStatus)")
                } else {
                    self.a004DeviceOptions = []
                    self.scanMessage = "Scan failed with status: \(detailStatus). Error: \(detailError)"
                    self.a004Message = "Device list was cleared because scan failed."
                    self.appendLog("Scan failed: \(detailError)")
                }
            }
        }
    }

    func setA004DeviceSelected(_ id: String, isSelected: Bool) {
        guard let index = a004DeviceOptions.firstIndex(where: { $0.id == id }) else {
            return
        }
        guard a004DeviceOptions[index].selectable else {
            a004DeviceOptions[index].selected = false
            return
        }
        a004DeviceOptions[index].selected = isSelected
    }

    func isA004DeviceSelected(_ id: String) -> Bool {
        a004DeviceOptions.first(where: { $0.id == id })?.selected ?? false
    }

    func runA004SyncFlow() {
        let connectionName = trimmed(deviceName)
        let connectionAddress = trimmed(deviceAddress)

        guard !connectionName.isEmpty || !connectionAddress.isEmpty else {
            a004Message = "Enter a device address or device name before syncing."
            return
        }

        let selectedNames: [String]
        do {
            selectedNames = try collectSelectedA004DeviceNames()
        } catch {
            a004Message = error.localizedDescription
            return
        }

        isSyncingA004 = true
        a004Message = "Connecting to the BLE device for Bluetooth name sync..."
        appendLog("Starting Bluetooth name sync with \(selectedNames.count) selected name(s).")

        DispatchQueue.global(qos: .userInitiated).async {
            var handle: OrbBleHandle? = nil
            let createStatus = OrbBle_Create(&handle)
            guard createStatus == ORBBLE_STATUS_OK, let handle = handle else {
                DispatchQueue.main.async {
                    self.isSyncingA004 = false
                    self.a004Message = "Session creation failed: \(createStatus)"
                    self.appendLog("Sync session creation failed: \(createStatus)")
                }
                return
            }

            defer {
                OrbBle_Disconnect(handle)
                OrbBle_Destroy(handle)
            }

            let connectStatus = self.connect(handle: handle, name: connectionName, address: connectionAddress)
            let lastErrorOnConnect = self.readLastError(from: handle)
            guard connectStatus == ORBBLE_STATUS_OK else {
                DispatchQueue.main.async {
                    self.isSyncingA004 = false
                    self.a004Message = lastErrorOnConnect.isEmpty
                        ? "Connect failed with status: \(connectStatus)"
                        : "Connect failed: \(lastErrorOnConnect)"
                    self.appendLog("Connect failed: \(lastErrorOnConnect.isEmpty ? String(describing: connectStatus) : lastErrorOnConnect)")
                }
                return
            }

            self.appendLog("Connected to device. Sending Bluetooth names.")
            let syncStatus = self.syncWristBluetoothNames(handle: handle, names: selectedNames)
            let lastError = self.readLastError(from: handle)

            DispatchQueue.main.async {
                self.isSyncingA004 = false
                if syncStatus == ORBBLE_STATUS_OK {
                    self.a004Message = "Bluetooth name sync succeeded with \(selectedNames.count) name(s)."
                    self.appendLog("Bluetooth name sync succeeded: \(selectedNames.joined(separator: ", "))")
                } else if lastError.isEmpty {
                    self.a004Message = "Bluetooth name sync failed with status: \(syncStatus)"
                    self.appendLog("Bluetooth name sync failed with status: \(syncStatus)")
                } else {
                    self.a004Message = "Bluetooth name sync failed: \(lastError)"
                    self.appendLog("Bluetooth name sync failed: \(lastError)")
                }
            }
        }
    }

    func runConfigureWifiFlow() {
        resetOperationOutputs()

        let connectionName = trimmed(deviceName)
        let connectionAddress = trimmed(deviceAddress)
        let wifi = trimmed(wifiName)
        let password = wifiPassword

        guard !connectionName.isEmpty || !connectionAddress.isEmpty else {
            provisioningMessage = "Enter a device address or device name before provisioning."
            return
        }

        guard !wifi.isEmpty else {
            provisioningMessage = "Wi-Fi SSID is required."
            return
        }

        isProvisioning = true
        provisioningMessage = "Connecting to the BLE device..."
        appendLog("Starting Wi-Fi provisioning flow.")

        DispatchQueue.global(qos: .userInitiated).async {
            var handle: OrbBleHandle? = nil
            let createStatus = OrbBle_Create(&handle)
            guard createStatus == ORBBLE_STATUS_OK, let handle = handle else {
                DispatchQueue.main.async {
                    self.isProvisioning = false
                    self.provisioningMessage = "Session creation failed: \(createStatus)"
                    self.ipMessage = "No IP request performed yet."
                    self.appendLog("Session creation failed: \(createStatus)")
                }
                return
            }

            defer {
                OrbBle_Disconnect(handle)
                OrbBle_Destroy(handle)
            }

            let connectStatus = self.connect(handle: handle, name: connectionName, address: connectionAddress)
            let lastErrorOnConnect = self.readLastError(from: handle)
            guard connectStatus == ORBBLE_STATUS_OK else {
                DispatchQueue.main.async {
                    self.isProvisioning = false
                    self.provisioningMessage = lastErrorOnConnect.isEmpty
                        ? "Connect failed with status: \(connectStatus)"
                        : "Connect failed: \(lastErrorOnConnect)"
                    self.ipMessage = "No IP request performed yet."
                    self.appendLog("Connect failed: \(lastErrorOnConnect.isEmpty ? String(describing: connectStatus) : lastErrorOnConnect)")
                }
                return
            }

            self.appendLog("Connected to device. Starting Wi-Fi provision request.")
            var wifiResponse = OrbBleWifiConfigResponse()
            let configureStatus = wifi.withCString { wifiPtr in
                password.withCString { passwordPtr in
                    OrbBle_ConfigureWifi(handle, wifiPtr, passwordPtr, 15_000, &wifiResponse)
                }
            }

            let reason = self.wifiReason(from: wifiResponse)
            guard configureStatus == ORBBLE_STATUS_OK else {
                let lastError = self.readLastError(from: handle)
                DispatchQueue.main.async {
                    self.isProvisioning = false
                    self.provisioningMessage = lastError.isEmpty
                        ? "Wi-Fi provisioning transport failed: \(configureStatus)"
                        : "Wi-Fi provisioning transport failed: \(lastError)"
                    self.ipMessage = "No IP request performed yet."
                    self.appendLog("Wi-Fi provisioning transport failed: \(lastError.isEmpty ? String(describing: configureStatus) : lastError)")
                }
                return
            }

            guard wifiResponse.result == 0 else {
                DispatchQueue.main.async {
                    self.isProvisioning = false
                    self.provisioningMessage = reason.isEmpty
                        ? "Wi-Fi provisioning failed."
                        : "Wi-Fi provisioning failed: \(reason)"
                    self.ipMessage = "No IP request performed yet."
                    self.appendLog("Wi-Fi provisioning failed: \(reason.isEmpty ? "unknown reason" : reason)")
                }
                return
            }

            let provisioningSuccessMessage = reason.isEmpty
                ? "Wi-Fi provisioning succeeded."
                : "Wi-Fi provisioning succeeded: \(reason)"
            self.appendLog("Wi-Fi provisioning succeeded: \(reason.isEmpty ? "success" : reason)")
            self.appendLog("Starting IP query after Wi-Fi provisioning.")

            DispatchQueue.main.async {
                self.provisioningMessage = provisioningSuccessMessage
                self.ipMessage = "Requesting IP from device..."
            }

            let requestIpOutcome = self.queryIpUntilTerminal(handle: handle)

            DispatchQueue.main.async {
                self.isProvisioning = false
                self.provisioningMessage = provisioningSuccessMessage
                self.ipMessage = requestIpOutcome.ipMessage
                self.appendLog(requestIpOutcome.logMessage)
            }
        }
    }

    func runRequestIpFlow() {
        resetOperationOutputs()

        let connectionName = trimmed(deviceName)
        let connectionAddress = trimmed(deviceAddress)

        guard !connectionName.isEmpty || !connectionAddress.isEmpty else {
            ipMessage = "Enter a device address or device name before requesting IP."
            return
        }

        isProvisioning = true
        provisioningMessage = "Connecting to the BLE device..."
        ipMessage = "Requesting IP from device..."
        appendLog("Starting IP request flow.")

        DispatchQueue.global(qos: .userInitiated).async {
            var handle: OrbBleHandle? = nil
            let createStatus = OrbBle_Create(&handle)
            guard createStatus == ORBBLE_STATUS_OK, let handle = handle else {
                DispatchQueue.main.async {
                    self.isProvisioning = false
                    self.provisioningMessage = "Session creation failed: \(createStatus)"
                    self.ipMessage = "IP request not performed."
                    self.appendLog("Session creation failed: \(createStatus)")
                }
                return
            }

            defer {
                OrbBle_Disconnect(handle)
                OrbBle_Destroy(handle)
            }

            let connectStatus = self.connect(handle: handle, name: connectionName, address: connectionAddress)
            let lastErrorOnConnect = self.readLastError(from: handle)
            guard connectStatus == ORBBLE_STATUS_OK else {
                DispatchQueue.main.async {
                    self.isProvisioning = false
                    self.provisioningMessage = lastErrorOnConnect.isEmpty
                        ? "Connect failed with status: \(connectStatus)"
                        : "Connect failed: \(lastErrorOnConnect)"
                    self.ipMessage = "IP request not performed."
                    self.appendLog("Connect failed: \(lastErrorOnConnect.isEmpty ? String(describing: connectStatus) : lastErrorOnConnect)")
                }
                return
            }

            self.appendLog("Connected to device. Starting IP query.")
            let requestIpOutcome = self.queryIpUntilTerminal(handle: handle)

            DispatchQueue.main.async {
                self.isProvisioning = false
                self.provisioningMessage = "Connect completed."
                self.ipMessage = requestIpOutcome.ipMessage
                self.appendLog(requestIpOutcome.logMessage)
            }
        }
    }

    private func connect(handle: OrbBleHandle, name: String, address: String) -> OrbBleStatus {
        if !address.isEmpty {
            return address.withCString { OrbBle_ConnectByAddress(handle, $0, 5000) }
        }
        return name.withCString { OrbBle_ConnectByName(handle, $0, 5000) }
    }

    private func syncWristBluetoothNames(handle: OrbBleHandle, names: [String]) -> OrbBleStatus {
        let nsNames = names.map { $0 as NSString }
        return nsNames.withUnsafeBufferPointer { namesBuffer in
            let namePointers = namesBuffer.map { $0.utf8String }
            return namePointers.withUnsafeBufferPointer { pointerBuffer in
                OrbBle_SyncWristBluetoothNames(handle, pointerBuffer.baseAddress, namePointers.count)
            }
        }
    }

    private func collectSelectedA004DeviceNames() throws -> [String] {
        guard !a004DeviceOptions.isEmpty else {
            throw DemoValidationError("Run a scan before Bluetooth name sync.")
        }

        let names = a004DeviceOptions
            .filter { $0.selected && $0.selectable }
            .map { trimmed($0.name) }
            .filter { !$0.isEmpty }

        guard !names.isEmpty else {
            throw DemoValidationError("Select 1 to \(Int(ORBBLE_A004_MAX_DEVICE_COUNT)) named BLE devices.")
        }
        guard names.count <= Int(ORBBLE_A004_MAX_DEVICE_COUNT) else {
            throw DemoValidationError("At most \(Int(ORBBLE_A004_MAX_DEVICE_COUNT)) names can be synced.")
        }

        for (index, name) in names.enumerated() {
            let byteCount = name.lengthOfBytes(using: .utf8)
            if byteCount > Int(ORBBLE_A004_DEVICE_NAME_MAX_LENGTH) {
                throw DemoValidationError(
                    "Name \(index + 1) exceeds \(Int(ORBBLE_A004_DEVICE_NAME_MAX_LENGTH)) UTF-8 bytes."
                )
            }
        }

        return names
    }

    private func makeA004DeviceOptions(
        from devices: [OrbBleDeviceInfo],
        previousSelectionByName: [String: Bool]
    ) -> [A004DeviceOption] {
        let sortedDevices = devices.sorted { lhs, rhs in
            if lhs.is_connectable != rhs.is_connectable {
                return lhs.is_connectable > rhs.is_connectable
            }
            if lhs.rssi != rhs.rssi {
                return lhs.rssi > rhs.rssi
            }
            let lhsName = deviceName(from: lhs)
            let rhsName = deviceName(from: rhs)
            if lhsName != rhsName {
                return lhsName < rhsName
            }
            return deviceAddress(from: lhs) < deviceAddress(from: rhs)
        }

        var seenNames = Set<String>()
        var defaultSelectedCount = 0
        var options: [A004DeviceOption] = []

        for device in sortedDevices {
            let name = trimmed(deviceName(from: device))
            guard !name.isEmpty, !seenNames.contains(name) else {
                continue
            }
            seenNames.insert(name)

            let byteCount = name.lengthOfBytes(using: .utf8)
            let selectable = byteCount <= Int(ORBBLE_A004_DEVICE_NAME_MAX_LENGTH)
            let selected: Bool
            if !selectable {
                selected = false
            } else if let previousSelection = previousSelectionByName[name] {
                selected = previousSelection
            } else if defaultSelectedCount < Int(ORBBLE_A004_MAX_DEVICE_COUNT) {
                selected = true
                defaultSelectedCount += 1
            } else {
                selected = false
            }

            options.append(
                A004DeviceOption(
                    name: name,
                    address: deviceAddress(from: device),
                    rssi: Int(device.rssi),
                    connectable: device.is_connectable != 0,
                    byteCount: byteCount,
                    selectable: selectable,
                    selected: selected
                )
            )
        }

        return options
    }

    private func formatScanSummary(_ devices: [OrbBleDeviceInfo]) -> String {
        if devices.isEmpty {
            return "Scan completed: no BLE devices found."
        }

        var namedCount = 0
        let deviceLines = devices.map { device in
            let rawName = deviceName(from: device)
            let rawAddress = deviceAddress(from: device)
            if !rawName.isEmpty {
                namedCount += 1
            }
            let name = rawName.isEmpty ? "(empty)" : rawName
            let address = rawAddress.isEmpty ? "(empty)" : rawAddress
            let connectable = device.is_connectable != 0 ? "yes" : "no"
            return "name=\(name), address=\(address), rssi=\(device.rssi), connectable=\(connectable)"
        }

        return "Scan completed: \(devices.count) device(s), \(namedCount) named\n"
            + deviceLines.joined(separator: "\n")
    }

    private func queryIpUntilTerminal(handle: OrbBleHandle) -> RequestIpOutcome {
        for attempt in 1...Self.requestIpMaxAttempts {
            var ipResponse = OrbBleIpResponse()
            let requestIpStatus = OrbBle_RequestIp(handle, 1000, &ipResponse)
            let ipText = normalizedIpAddress(ipAddress(from: ipResponse))
            let reason = ipReason(from: ipResponse)
            let lastError = readLastError(from: handle)

            if requestIpStatus != ORBBLE_STATUS_OK {
                let finalMessage = lastError.isEmpty
                    ? "IP request failed with status: \(requestIpStatus)"
                    : "IP request failed: \(lastError)"
                return RequestIpOutcome(ipMessage: finalMessage, logMessage: finalMessage)
            }

            switch ipResponse.result {
            case 0:
                let successMessage = ipText.isEmpty ? "IP response was empty." : "Device IP: \(ipText)"
                return RequestIpOutcome(
                    ipMessage: successMessage,
                    logMessage: "IP request succeeded: \(successMessage)"
                )

            case 2:
                let progressMessage = requestIpProgressMessage(
                    attempt: attempt,
                    maxAttempts: Self.requestIpMaxAttempts,
                    reason: reason
                )
                appendLog(progressMessage)
                DispatchQueue.main.async {
                    self.ipMessage = progressMessage
                }

                if attempt == Self.requestIpMaxAttempts {
                    let timeoutMessage = "IP 查询结束：设备仍在配网中，等待超时。"
                    return RequestIpOutcome(ipMessage: timeoutMessage, logMessage: timeoutMessage)
                }

                Thread.sleep(forTimeInterval: Self.requestIpRetryIntervalSeconds)
                continue

            default:
                let finalMessage = requestIpFailureMessage(result: ipResponse.result, reason: reason)
                return RequestIpOutcome(ipMessage: finalMessage, logMessage: finalMessage)
            }
        }

        let fallbackMessage = "IP request finished without a terminal result."
        return RequestIpOutcome(ipMessage: fallbackMessage, logMessage: fallbackMessage)
    }

    private func requestIpFailureMessage(result: UInt8, reason: String) -> String {
        let stateDescription = requestIpStateDescription(for: result)
        let normalizedReason = trimmed(reason)

        if normalizedReason.isEmpty {
            return "IP 请求失败：\(stateDescription)。"
        }

        return "IP 请求失败：\(stateDescription)（\(normalizedReason)）。"
    }

    private func requestIpProgressMessage(attempt: Int, maxAttempts: Int, reason: String) -> String {
        let normalizedReason = trimmed(reason)
        if normalizedReason.isEmpty {
            return "IP 查询结果：配网中，继续查询（\(attempt)/\(maxAttempts)）。"
        }
        return "IP 查询结果：配网中（\(normalizedReason)），继续查询（\(attempt)/\(maxAttempts)）。"
    }

    private func requestIpStateDescription(for result: UInt8) -> String {
        switch result {
        case 1:
            return "未配网"
        case 2:
            return "配网中"
        case 3:
            return "配网失败"
        default:
            return "result:\(result)"
        }
    }

    private func normalizedIpAddress(_ text: String) -> String {
        guard !text.isEmpty else {
            return text
        }

        let segments = text.split(separator: ".", omittingEmptySubsequences: false)
        guard !segments.isEmpty else {
            return text
        }

        var normalizedSegments: [String] = []
        normalizedSegments.reserveCapacity(segments.count)

        for segment in segments {
            let value = String(segment)
            guard !value.isEmpty, value.allSatisfy(\.isNumber) else {
                return text
            }

            let trimmed = value.drop { $0 == "0" }
            normalizedSegments.append(trimmed.isEmpty ? "0" : String(trimmed))
        }

        return normalizedSegments.joined(separator: ".")
    }

    private func wifiReason(from response: OrbBleWifiConfigResponse) -> String {
        stringFromFixedBuffer(response.reason)
    }

    private func ipAddress(from response: OrbBleIpResponse) -> String {
        stringFromFixedBuffer(response.ip)
    }

    private func ipReason(from response: OrbBleIpResponse) -> String {
        stringFromFixedBuffer(response.reason)
    }

    private func deviceName(from device: OrbBleDeviceInfo) -> String {
        stringFromFixedBuffer(device.device_name)
    }

    private func deviceAddress(from device: OrbBleDeviceInfo) -> String {
        stringFromFixedBuffer(device.device_address)
    }

    private func stringFromFixedBuffer<T>(_ buffer: T) -> String {
        var copy = buffer
        return withUnsafeBytes(of: &copy) { rawBuffer in
            let bytes = Array(rawBuffer)
            let end = bytes.firstIndex(of: 0) ?? bytes.count
            guard end > 0 else {
                return ""
            }
            return String(bytes: Array(bytes.prefix(end)), encoding: .utf8) ?? ""
        }
    }

    private func readLastError(from handle: OrbBleHandle) -> String {
        var requiredSize = 0
        _ = OrbBle_GetLastError(handle, nil, 0, &requiredSize)
        guard requiredSize > 1 else {
            return ""
        }

        let buffer = UnsafeMutablePointer<CChar>.allocate(capacity: requiredSize)
        defer {
            buffer.deallocate()
        }

        let status = OrbBle_GetLastError(handle, buffer, requiredSize, &requiredSize)
        guard status == ORBBLE_STATUS_OK else {
            return ""
        }

        return String(cString: buffer)
    }

    private func resetOperationOutputs() {
        scanMessage = Self.defaultScanMessage
        a004Message = Self.defaultA004Message
        provisioningMessage = Self.defaultProvisioningMessage
        ipMessage = Self.defaultIpMessage
        logMessage = Self.defaultLogMessage
    }

    private func appendLog(_ message: String) {
        DispatchQueue.main.async {
            let timestamp = Self.timestampFormatter.string(from: Date())
            if self.logMessage == Self.defaultLogMessage {
                self.logMessage = "[\(timestamp)] \(message)"
            } else {
                self.logMessage += "\n[\(timestamp)] \(message)"
            }
        }
    }

    private static let timestampFormatter: DateFormatter = {
        let formatter = DateFormatter()
        formatter.dateFormat = "HH:mm:ss"
        return formatter
    }()

    private func trimmed(_ text: String) -> String {
        text.trimmingCharacters(in: .whitespacesAndNewlines)
    }
}

struct A004DeviceOption: Identifiable, Equatable {
    let name: String
    let address: String
    let rssi: Int
    let connectable: Bool
    let byteCount: Int
    let selectable: Bool
    var selected: Bool

    var id: String {
        name
    }
}

private struct DemoValidationError: LocalizedError {
    let message: String

    init(_ message: String) {
        self.message = message
    }

    var errorDescription: String? {
        message
    }
}
