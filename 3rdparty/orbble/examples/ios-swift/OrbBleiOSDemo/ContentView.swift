import SwiftUI

struct ContentView: View {
    @StateObject private var client = OrbBleClient()

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                HStack {
                    Text("OrbBle iOS Demo")
                        .font(.title2)
                        .fontWeight(.semibold)
                    Spacer()
                    Text(client.version)
                        .font(.footnote)
                        .foregroundColor(.secondary)
                }

                Text("Validate the packaged XCFramework, scan nearby BLE devices, sync Bluetooth names, and run the Wi-Fi provisioning flow.")
                    .font(.subheadline)
                    .foregroundColor(.secondary)

                VStack(alignment: .leading, spacing: 12) {
                    Text("Framework Check")
                        .font(.headline)

                    Button("Validate XCFramework") {
                        client.validateFramework()
                    }
                    .buttonStyle(.borderedProminent)

                    Text(client.validationMessage)
                        .font(.footnote)
                        .textSelection(.enabled)
                }

                Divider()

                VStack(alignment: .leading, spacing: 12) {
                    Text("BLE Scan")
                        .font(.headline)

                    Button(client.isScanning ? "Scanning..." : "Run 2s Scan") {
                        client.scanDevices()
                    }
                    .buttonStyle(.bordered)
                    .disabled(client.isScanning || client.isProvisioning || client.isSyncingA004)

                    Text(client.scanMessage)
                        .font(.footnote)
                        .textSelection(.enabled)
                }

                Divider()

                VStack(alignment: .leading, spacing: 12) {
                    Text("Bluetooth Name Sync")
                        .font(.headline)

                    Text("The selected BLE names are sent to the device configured in the Device Name / Device Address fields below.")
                        .font(.footnote)
                        .foregroundColor(.secondary)

                    VStack(alignment: .leading, spacing: 8) {
                        if client.a004DeviceOptions.isEmpty {
                            Text("Run a BLE scan to list named devices.")
                                .font(.footnote)
                                .foregroundColor(.secondary)
                        } else {
                            ForEach(client.a004DeviceOptions) { option in
                                Button {
                                    client.setA004DeviceSelected(
                                        option.id,
                                        isSelected: !client.isA004DeviceSelected(option.id)
                                    )
                                } label: {
                                    HStack(alignment: .top, spacing: 10) {
                                        Image(systemName: client.isA004DeviceSelected(option.id) ? "checkmark.square.fill" : "square")
                                            .font(.title3)
                                        VStack(alignment: .leading, spacing: 4) {
                                            Text(option.name)
                                                .font(.subheadline)
                                                .fontWeight(.medium)
                                            Text(a004DeviceSubtitle(option))
                                                .font(.caption)
                                                .foregroundColor(option.selectable ? .secondary : .red)
                                        }
                                        Spacer(minLength: 0)
                                    }
                                }
                                .buttonStyle(.plain)
                                .disabled(!option.selectable || client.isScanning || client.isProvisioning || client.isSyncingA004)
                            }
                        }
                    }
                    .padding(12)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .background(Color(.secondarySystemBackground))
                    .clipShape(RoundedRectangle(cornerRadius: 10))

                    Button(client.isSyncingA004 ? "Syncing..." : "Sync Bluetooth Names") {
                        client.runA004SyncFlow()
                    }
                    .buttonStyle(.bordered)
                    .disabled(client.isScanning || client.isProvisioning || client.isSyncingA004)

                    Text(client.a004Message)
                        .font(.footnote)
                        .textSelection(.enabled)
                }

                Divider()

                VStack(alignment: .leading, spacing: 12) {
                    Text("Provisioning Flow")
                        .font(.headline)

                    Text("The demo uses device address when provided; otherwise it falls back to device name.")
                        .font(.footnote)
                        .foregroundColor(.secondary)

                    Group {
                        TextField("Device Name", text: $client.deviceName)
                        TextField("Device Address", text: $client.deviceAddress)
                        TextField("Wi-Fi SSID", text: $client.wifiName)
                        SecureField("Wi-Fi Password", text: $client.wifiPassword)
                    }
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .padding(.horizontal, 12)
                    .padding(.vertical, 10)
                    .background(Color(.secondarySystemBackground))
                    .clipShape(RoundedRectangle(cornerRadius: 10))

                    HStack(spacing: 12) {
                        Button(client.isProvisioning ? "Provisioning..." : "Connect + Provision Wi-Fi") {
                            client.runConfigureWifiFlow()
                        }
                        .buttonStyle(.borderedProminent)
                        .disabled(client.isProvisioning || client.isScanning || client.isSyncingA004)

                        Button(client.isProvisioning ? "Requesting IP..." : "Connect + Request IP") {
                            client.runRequestIpFlow()
                        }
                        .buttonStyle(.bordered)
                        .disabled(client.isProvisioning || client.isScanning || client.isSyncingA004)
                    }

                    Text(client.provisioningMessage)
                        .font(.footnote)
                        .textSelection(.enabled)

                    Text(client.ipMessage)
                        .font(.footnote)
                        .textSelection(.enabled)
                }

                VStack(alignment: .leading, spacing: 12) {
                    Text("Log Output")
                        .font(.headline)

                    ScrollView {
                        Text(client.logMessage)
                            .font(.footnote)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .textSelection(.enabled)
                            .padding(12)
                    }
                    .frame(minHeight: 160)
                    .background(Color(.secondarySystemBackground))
                    .clipShape(RoundedRectangle(cornerRadius: 10))
                }
            }
            .padding(24)
        }
    }

    private func a004DeviceSubtitle(_ option: A004DeviceOption) -> String {
        var parts: [String] = []
        if !option.address.isEmpty {
            parts.append(option.address)
        }
        parts.append("RSSI=\(option.rssi)")
        if !option.connectable {
            parts.append("not connectable")
        }
        if !option.selectable {
            parts.append("\(option.byteCount)/\(Int(ORBBLE_A004_DEVICE_NAME_MAX_LENGTH)) bytes")
        }
        return parts.joined(separator: "  ")
    }
}

struct ContentView_Previews: PreviewProvider {
    static var previews: some View {
        ContentView()
    }
}
