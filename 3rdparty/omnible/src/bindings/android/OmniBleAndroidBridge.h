#pragma once

#include "platform/BleTypes.h"
#include "platform/OperationContext.h"

#include <jni.h>

#include <functional>
#include <string>
#include <vector>

namespace omnible { namespace ble {

// The bridge lives in libOmniBle.so (its only state and its consumers — the
// platform backend and the C API — are in the same library), but the JNI
// wrapper in libOmniBleJni.so also calls it, so the symbols must survive the
// global hidden-visibility preset.
#if defined(_MSC_VER) && !defined(__clang__)
#define OMNIBLE_BRIDGE_API
#else
#define OMNIBLE_BRIDGE_API __attribute__((visibility("default")))
#endif

// Registers the application context and creates the Java bridge singleton.
// Returns a non-zero bridge token on success. Registration may happen either
// from JNI_OnLoad with a cached Application context, or from an explicit
// initialize call made by the Java/Kotlin wrapper once it has a Context.
OMNIBLE_BRIDGE_API long RegisterAndroidBridge(JNIEnv* env, jobject context);
// Deletes the global references held by the bridge.
OMNIBLE_BRIDGE_API void UnregisterAndroidBridge(JNIEnv* env);

OMNIBLE_BRIDGE_API std::string AndroidBridgeLastError();
OMNIBLE_BRIDGE_API bool AndroidBridgeAvailable();

// Realtime scan events. The boolean is true when the address was seen for the
// first time in the current scan window, matching ScanEvent::Found/Updated.
using AndroidScanEventCallback = std::function<void(const DeviceInfo&, bool)>;
OMNIBLE_BRIDGE_API void AndroidBridgeStartScan(const AndroidScanEventCallback& callback,
                                             const OperationContext& context);
// Stops the scan and waits (bounded) for the Java side to confirm it stopped.
// Results stay available through AndroidBridgeScanResults() until the next scan.
OMNIBLE_BRIDGE_API void AndroidBridgeStopScan();
OMNIBLE_BRIDGE_API std::vector<DeviceInfo> AndroidBridgeScanResults();
OMNIBLE_BRIDGE_API bool AndroidBridgeConnect(const std::string& address, const OperationContext& context);
OMNIBLE_BRIDGE_API void AndroidBridgeDisconnect(const std::string& address);
OMNIBLE_BRIDGE_API bool AndroidBridgeIsConnected(const std::string& address);
OMNIBLE_BRIDGE_API std::vector<ServiceInfo> AndroidBridgeServices(const std::string& address, const OperationContext& context);
// Negotiates the ATT MTU and returns what the controller actually granted, or 0
// when negotiation did not happen and the caller should keep the stack default.
// The value is the link MTU (it still carries the 3-byte ATT header).
OMNIBLE_BRIDGE_API std::uint16_t AndroidBridgeRequestMtu(const std::string& address, std::uint16_t requested,
                                      const OperationContext& context);
OMNIBLE_BRIDGE_API std::vector<std::uint8_t> AndroidBridgeRead(const std::string& address, const std::string& service,
                                            const std::string& characteristic, const OperationContext& context);
OMNIBLE_BRIDGE_API void AndroidBridgeWrite(const std::string& address, const std::string& service, const std::string& characteristic,
                        const std::vector<std::uint8_t>& data, bool with_response, const OperationContext& context);
// Registers the value callback for a characteristic, then enables notifications.
// The callback is stored under (address, service, characteristic) and is invoked
// from the Java BLE callback thread until AndroidBridgeUnsubscribe is called.
OMNIBLE_BRIDGE_API void AndroidBridgeSubscribe(const std::string& address, const std::string& service,
                            const std::string& characteristic, bool indicate, ValueCallback callback,
                            const OperationContext& context);
OMNIBLE_BRIDGE_API void AndroidBridgeUnsubscribe(const std::string& address, const std::string& service,
                              const std::string& characteristic);
// Delivers a notification payload to the subscription registered for the key.
// Also used by hosts that drive the bridge directly.
OMNIBLE_BRIDGE_API void AndroidBridgeNotify(const std::string& address, const std::string& service,
                         const std::string& characteristic, const std::vector<std::uint8_t>& data);

} }  // namespace omnible::ble
