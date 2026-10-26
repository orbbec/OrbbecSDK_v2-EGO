#ifndef ORBBLE_OBJC_H_
#define ORBBLE_OBJC_H_

#if !defined(__OBJC__)
#error "OrbBleObjC.h requires Objective-C or Objective-C++."
#endif

#import <Foundation/Foundation.h>
#import <OrbBle/orbble.h>

NS_ASSUME_NONNULL_BEGIN

#if !defined(ORBBLE_OBJC_EXPORT)
#if defined(_WIN32)
#define ORBBLE_OBJC_EXPORT
#else
#define ORBBLE_OBJC_EXPORT __attribute__((visibility("default")))
#endif
#endif

@class ORBBLEDeviceInfo;

typedef NS_ENUM(NSInteger, ORBBLEProvisioningResultCode) {
    ORBBLEProvisioningResultCodeSuccess = 0,
    ORBBLEProvisioningResultCodeFailure = 1,
};

typedef NS_ENUM(NSInteger, ORBBLEIPAddressResultCode) {
    ORBBLEIPAddressResultCodeSuccess = ORBBLE_IP_RESULT_SUCCESS,
    ORBBLEIPAddressResultCodeNotConfigured = ORBBLE_IP_RESULT_NOT_CONFIGURED,
    ORBBLEIPAddressResultCodeConfiguring = ORBBLE_IP_RESULT_CONFIGURING,
    ORBBLEIPAddressResultCodeConfigureFailed = ORBBLE_IP_RESULT_CONFIGURE_FAILED,
};

typedef NS_ENUM(NSInteger, ORBBLEScanEventType) {
    ORBBLEScanEventTypeFound = ORBBLE_SCAN_EVENT_FOUND,
    ORBBLEScanEventTypeUpdated = ORBBLE_SCAN_EVENT_UPDATED,
};

typedef NS_ENUM(NSInteger, ORBBLEBatchProvisioningState) {
    ORBBLEBatchProvisioningStateQueued = ORBBLE_BATCH_PROVISION_QUEUED,
    ORBBLEBatchProvisioningStateConnecting = ORBBLE_BATCH_PROVISION_CONNECTING,
    ORBBLEBatchProvisioningStateProvisioning = ORBBLE_BATCH_PROVISION_PROVISIONING,
    ORBBLEBatchProvisioningStateSucceeded = ORBBLE_BATCH_PROVISION_SUCCEEDED,
    ORBBLEBatchProvisioningStateFailed = ORBBLE_BATCH_PROVISION_FAILED,
    ORBBLEBatchProvisioningStateRequestingIPAddress = ORBBLE_BATCH_PROVISION_REQUESTING_IP,
};

typedef void (^ORBBLEScanResultHandler)(ORBBLEDeviceInfo *device, ORBBLEScanEventType eventType);

ORBBLE_OBJC_EXPORT
@interface ORBBLEDeviceInfo : NSObject

@property (nonatomic, copy, readonly) NSString *deviceName;
@property (nonatomic, copy, readonly) NSString *deviceAddress;
@property (nonatomic, assign, readonly) NSInteger RSSI;
@property (nonatomic, assign, readonly, getter=isConnectable) BOOL connectable;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

ORBBLE_OBJC_EXPORT
@interface ORBBLECharacteristicInfo : NSObject

@property (nonatomic, copy, readonly) NSString *serviceUUID;
@property (nonatomic, copy, readonly) NSString *characteristicUUID;
@property (nonatomic, assign, readonly) BOOL canRead;
@property (nonatomic, assign, readonly) BOOL canWriteRequest;
@property (nonatomic, assign, readonly) BOOL canWriteCommand;
@property (nonatomic, assign, readonly) BOOL canNotify;
@property (nonatomic, assign, readonly) BOOL canIndicate;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

ORBBLE_OBJC_EXPORT
@interface ORBBLEWifiProvisioningResult : NSObject

@property (nonatomic, assign, readonly) ORBBLEProvisioningResultCode resultCode;
@property (nonatomic, assign, readonly, getter=isSuccessful) BOOL successful;
@property (nonatomic, copy, readonly) NSString *reason;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

ORBBLE_OBJC_EXPORT
@interface ORBBLEIPAddressResult : NSObject

@property (nonatomic, assign, readonly) ORBBLEIPAddressResultCode resultCode;
@property (nonatomic, assign, readonly, getter=isSuccessful) BOOL successful;
@property (nonatomic, copy, readonly) NSString *ipAddress;
@property (nonatomic, copy, readonly) NSString *reason;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

ORBBLE_OBJC_EXPORT
@interface ORBBLEWifiScanResult : NSObject

@property (nonatomic, copy, readonly) NSString *SSID;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

ORBBLE_OBJC_EXPORT
@interface ORBBLEBatchProvisioningResult : NSObject

@property (nonatomic, assign, readonly) NSUInteger deviceIndex;
@property (nonatomic, copy, readonly) NSString *deviceName;
@property (nonatomic, copy, readonly) NSString *deviceAddress;
@property (nonatomic, assign, readonly) ORBBLEBatchProvisioningState state;
@property (nonatomic, assign, readonly) OrbBleStatus status;
@property (nonatomic, assign, readonly) uint8_t wifiResult;
@property (nonatomic, copy, readonly) NSString *reason;
@property (nonatomic, assign, readonly) uint64_t queueElapsedMs;
@property (nonatomic, assign, readonly) uint64_t connectElapsedMs;
@property (nonatomic, assign, readonly) uint64_t configureElapsedMs;
@property (nonatomic, assign, readonly) uint64_t ipElapsedMs;
@property (nonatomic, assign, readonly) uint64_t totalElapsedMs;
@property (nonatomic, assign, readonly) uint8_t ipResult;
@property (nonatomic, copy, readonly) NSString *ipAddress;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

typedef void (^ORBBLEBatchProvisioningProgressHandler)(ORBBLEBatchProvisioningResult *result);
typedef void (^ORBBLEBatchProvisioningCompletionHandler)(
    OrbBleStatus status, NSArray<ORBBLEBatchProvisioningResult *> *results);

ORBBLE_OBJC_EXPORT
@interface ORBBLEClient : NSObject

- (nullable instancetype)initWithStatus:(OrbBleStatus * _Nullable)status NS_DESIGNATED_INITIALIZER;
- (nullable instancetype)init;
+ (instancetype)new NS_UNAVAILABLE;

- (OrbBleStatus)connectByName:(NSString *)deviceName scanTimeoutMs:(int)scanTimeoutMs;
- (OrbBleStatus)connectByAddress:(NSString *)deviceAddress scanTimeoutMs:(int)scanTimeoutMs;
- (OrbBleStatus)disconnect;
- (OrbBleStatus)isConnected:(BOOL *)connected;
- (OrbBleStatus)getMTU:(uint16_t *)mtu;

- (OrbBleStatus)scanDevicesWithTimeoutMs:(int)scanTimeoutMs
                                    devices:(NSArray<ORBBLEDeviceInfo *> * _Nullable * _Nonnull)devices;

- (OrbBleStatus)scanDevicesRealtimeWithTimeoutMs:(int)scanTimeoutMs
                                       resultHandler:(nullable ORBBLEScanResultHandler)resultHandler
                                             devices:(NSArray<ORBBLEDeviceInfo *> * _Nullable * _Nonnull)devices;

- (OrbBleStatus)listCharacteristics:(NSArray<ORBBLECharacteristicInfo *> * _Nullable * _Nonnull)characteristics;

- (OrbBleStatus)readValueForServiceUUID:(NSString *)serviceUUID
                        characteristicUUID:(NSString *)characteristicUUID
                                      data:(NSData * _Nullable * _Nonnull)data;

- (OrbBleStatus)writeRequestForServiceUUID:(NSString *)serviceUUID
                           characteristicUUID:(NSString *)characteristicUUID
                                         data:(nullable NSData *)data;

- (OrbBleStatus)writeCommandForServiceUUID:(NSString *)serviceUUID
                           characteristicUUID:(NSString *)characteristicUUID
                                         data:(nullable NSData *)data;

- (OrbBleStatus)configureWiFiWithSSID:(NSString *)ssid
                                password:(nullable NSString *)password
                               timeoutMs:(int)timeoutMs
                      provisioningResult:(ORBBLEWifiProvisioningResult * _Nullable * _Nonnull)provisioningResult;

- (OrbBleStatus)scanWiFiWithSSIDPrefix:(nullable NSString *)ssidPrefix
                           scanTimeSeconds:(uint16_t)scanTimeSeconds
                              fragmentSize:(uint16_t)fragmentSize
                                 timeoutMs:(int)timeoutMs
                          deviceStatusCode:(uint8_t * _Nullable)deviceStatusCode
                                   results:(NSArray<ORBBLEWifiScanResult *> * _Nullable * _Nonnull)results;

- (OrbBleStatus)requestIPAddressWithTimeoutMs:(int)timeoutMs
                                          result:(ORBBLEIPAddressResult * _Nullable * _Nonnull)result;

/*
 * Scans once, then connects and provisions the selected addresses from that scan snapshot concurrently.
 * Progress and completion are delivered on the main queue. The BLE work runs off the caller's thread.
 * Device addresses must be unique and must identify connectable devices in the new scan snapshot.
 * Concurrency is fixed at min(device count, 5) workers (one worker on Linux), and failed
 * connections are retried a library-defined number of times (3).
 */
- (void)provisionWiFiBatchWithSSID:(NSString *)ssid
                           password:(nullable NSString *)password
                    deviceAddresses:(NSArray<NSString *> *)deviceAddresses
                      scanTimeoutMs:(int)scanTimeoutMs
                    progressHandler:(nullable ORBBLEBatchProvisioningProgressHandler)progressHandler
                         completion:(nullable ORBBLEBatchProvisioningCompletionHandler)completion;

- (OrbBleStatus)syncWristBluetoothNames:(NSArray<NSString *> *)deviceNames;

- (OrbBleStatus)configureWiFiWithServiceUUID:(NSString *)serviceUUID
                      requestCharacteristicUUID:(NSString *)requestCharacteristicUUID
                     responseCharacteristicUUID:(nullable NSString *)responseCharacteristicUUID
                                       wifiName:(NSString *)wifiName
                                       password:(nullable NSString *)password
                              responseTimeoutMs:(int)responseTimeoutMs
                             provisioningResult:(ORBBLEWifiProvisioningResult * _Nullable * _Nonnull)provisioningResult;

- (OrbBleStatus)requestIPAddressForServiceUUID:(NSString *)serviceUUID
                        requestCharacteristicUUID:(NSString *)requestCharacteristicUUID
                       responseCharacteristicUUID:(nullable NSString *)responseCharacteristicUUID
                                responseTimeoutMs:(int)responseTimeoutMs
                                        ipAddress:(NSString * _Nullable * _Nonnull)ipAddress;

- (NSString *)lastErrorMessage;

@end

NS_ASSUME_NONNULL_END

#endif
