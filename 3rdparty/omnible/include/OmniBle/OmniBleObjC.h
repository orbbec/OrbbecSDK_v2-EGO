#ifndef OMNIBLE_OBJC_H_
#define OMNIBLE_OBJC_H_

#if !defined(__OBJC__)
#error "OmniBleObjC.h requires Objective-C or Objective-C++."
#endif

#import <Foundation/Foundation.h>
#import <OmniBle/omnible.h>

NS_ASSUME_NONNULL_BEGIN

#if !defined(OMNIBLE_OBJC_EXPORT)
#if defined(_WIN32)
#define OMNIBLE_OBJC_EXPORT
#else
#define OMNIBLE_OBJC_EXPORT __attribute__((visibility("default")))
#endif
#endif

@class OMNIBLEDeviceInfo;

typedef NS_ENUM(NSInteger, OMNIBLEProvisioningResultCode) {
    OMNIBLEProvisioningResultCodeSuccess = 0,
    OMNIBLEProvisioningResultCodeFailure = 1,
};

typedef NS_ENUM(NSInteger, OMNIBLEIPAddressResultCode) {
    OMNIBLEIPAddressResultCodeSuccess = OMNIBLE_IP_RESULT_SUCCESS,
    OMNIBLEIPAddressResultCodeNotConfigured = OMNIBLE_IP_RESULT_NOT_CONFIGURED,
    OMNIBLEIPAddressResultCodeConfiguring = OMNIBLE_IP_RESULT_CONFIGURING,
    OMNIBLEIPAddressResultCodeConfigureFailed = OMNIBLE_IP_RESULT_CONFIGURE_FAILED,
};

typedef NS_ENUM(NSInteger, OMNIBLEScanEventType) {
    OMNIBLEScanEventTypeFound = OMNIBLE_SCAN_EVENT_FOUND,
    OMNIBLEScanEventTypeUpdated = OMNIBLE_SCAN_EVENT_UPDATED,
};

typedef NS_ENUM(NSInteger, OMNIBLEBatchProvisioningState) {
    OMNIBLEBatchProvisioningStateQueued = OMNIBLE_BATCH_PROVISION_QUEUED,
    OMNIBLEBatchProvisioningStateConnecting = OMNIBLE_BATCH_PROVISION_CONNECTING,
    OMNIBLEBatchProvisioningStateProvisioning = OMNIBLE_BATCH_PROVISION_PROVISIONING,
    OMNIBLEBatchProvisioningStateSucceeded = OMNIBLE_BATCH_PROVISION_SUCCEEDED,
    OMNIBLEBatchProvisioningStateFailed = OMNIBLE_BATCH_PROVISION_FAILED,
    OMNIBLEBatchProvisioningStateRequestingIPAddress = OMNIBLE_BATCH_PROVISION_REQUESTING_IP,
};

typedef void (^OMNIBLEScanResultHandler)(OMNIBLEDeviceInfo *device, OMNIBLEScanEventType eventType);

OMNIBLE_OBJC_EXPORT
@interface OMNIBLEDeviceInfo : NSObject

@property (nonatomic, copy, readonly) NSString *deviceName;
@property (nonatomic, copy, readonly) NSString *deviceAddress;
@property (nonatomic, assign, readonly) NSInteger RSSI;
@property (nonatomic, assign, readonly, getter=isConnectable) BOOL connectable;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

OMNIBLE_OBJC_EXPORT
@interface OMNIBLECharacteristicInfo : NSObject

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

OMNIBLE_OBJC_EXPORT
@interface OMNIBLEWifiProvisioningResult : NSObject

@property (nonatomic, assign, readonly) OMNIBLEProvisioningResultCode resultCode;
@property (nonatomic, assign, readonly, getter=isSuccessful) BOOL successful;
@property (nonatomic, copy, readonly) NSString *reason;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

OMNIBLE_OBJC_EXPORT
@interface OMNIBLEIPAddressResult : NSObject

@property (nonatomic, assign, readonly) OMNIBLEIPAddressResultCode resultCode;
@property (nonatomic, assign, readonly, getter=isSuccessful) BOOL successful;
@property (nonatomic, copy, readonly) NSString *ipAddress;
@property (nonatomic, copy, readonly) NSString *reason;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

OMNIBLE_OBJC_EXPORT
@interface OMNIBLEWifiScanResult : NSObject

@property (nonatomic, copy, readonly) NSString *SSID;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

OMNIBLE_OBJC_EXPORT
@interface OMNIBLEBatchProvisioningResult : NSObject

@property (nonatomic, assign, readonly) NSUInteger deviceIndex;
@property (nonatomic, copy, readonly) NSString *deviceName;
@property (nonatomic, copy, readonly) NSString *deviceAddress;
@property (nonatomic, assign, readonly) OMNIBLEBatchProvisioningState state;
@property (nonatomic, assign, readonly) OmniBleStatus status;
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

typedef void (^OMNIBLEBatchProvisioningProgressHandler)(OMNIBLEBatchProvisioningResult *result);
typedef void (^OMNIBLEBatchProvisioningCompletionHandler)(
    OmniBleStatus status, NSArray<OMNIBLEBatchProvisioningResult *> *results);

OMNIBLE_OBJC_EXPORT
@interface OMNIBLEClient : NSObject

- (nullable instancetype)initWithStatus:(OmniBleStatus * _Nullable)status NS_DESIGNATED_INITIALIZER;
- (nullable instancetype)init;
+ (instancetype)new NS_UNAVAILABLE;

- (OmniBleStatus)connectByName:(NSString *)deviceName scanTimeoutMs:(int)scanTimeoutMs;
- (OmniBleStatus)connectByAddress:(NSString *)deviceAddress scanTimeoutMs:(int)scanTimeoutMs;
- (OmniBleStatus)disconnect;
- (OmniBleStatus)isConnected:(BOOL *)connected;
- (OmniBleStatus)getMTU:(uint16_t *)mtu;

- (OmniBleStatus)scanDevicesWithTimeoutMs:(int)scanTimeoutMs
                                    devices:(NSArray<OMNIBLEDeviceInfo *> * _Nullable * _Nonnull)devices;

- (OmniBleStatus)scanDevicesRealtimeWithTimeoutMs:(int)scanTimeoutMs
                                       resultHandler:(nullable OMNIBLEScanResultHandler)resultHandler
                                             devices:(NSArray<OMNIBLEDeviceInfo *> * _Nullable * _Nonnull)devices;

- (OmniBleStatus)listCharacteristics:(NSArray<OMNIBLECharacteristicInfo *> * _Nullable * _Nonnull)characteristics;

- (OmniBleStatus)readValueForServiceUUID:(NSString *)serviceUUID
                        characteristicUUID:(NSString *)characteristicUUID
                                      data:(NSData * _Nullable * _Nonnull)data;

- (OmniBleStatus)writeRequestForServiceUUID:(NSString *)serviceUUID
                           characteristicUUID:(NSString *)characteristicUUID
                                         data:(nullable NSData *)data;

- (OmniBleStatus)writeCommandForServiceUUID:(NSString *)serviceUUID
                           characteristicUUID:(NSString *)characteristicUUID
                                         data:(nullable NSData *)data;

- (OmniBleStatus)configureWiFiWithSSID:(NSString *)ssid
                                password:(nullable NSString *)password
                               timeoutMs:(int)timeoutMs
                      provisioningResult:(OMNIBLEWifiProvisioningResult * _Nullable * _Nonnull)provisioningResult;

- (OmniBleStatus)scanWiFiWithSSIDPrefix:(nullable NSString *)ssidPrefix
                           scanTimeSeconds:(uint16_t)scanTimeSeconds
                              fragmentSize:(uint16_t)fragmentSize
                                 timeoutMs:(int)timeoutMs
                          deviceStatusCode:(uint8_t * _Nullable)deviceStatusCode
                                   results:(NSArray<OMNIBLEWifiScanResult *> * _Nullable * _Nonnull)results;

- (OmniBleStatus)requestIPAddressWithTimeoutMs:(int)timeoutMs
                                          result:(OMNIBLEIPAddressResult * _Nullable * _Nonnull)result;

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
                    progressHandler:(nullable OMNIBLEBatchProvisioningProgressHandler)progressHandler
                         completion:(nullable OMNIBLEBatchProvisioningCompletionHandler)completion;

- (OmniBleStatus)syncWristBluetoothNames:(NSArray<NSString *> *)deviceNames;

- (OmniBleStatus)configureWiFiWithServiceUUID:(NSString *)serviceUUID
                      requestCharacteristicUUID:(NSString *)requestCharacteristicUUID
                     responseCharacteristicUUID:(nullable NSString *)responseCharacteristicUUID
                                       wifiName:(NSString *)wifiName
                                       password:(nullable NSString *)password
                              responseTimeoutMs:(int)responseTimeoutMs
                             provisioningResult:(OMNIBLEWifiProvisioningResult * _Nullable * _Nonnull)provisioningResult;

- (OmniBleStatus)requestIPAddressForServiceUUID:(NSString *)serviceUUID
                        requestCharacteristicUUID:(NSString *)requestCharacteristicUUID
                       responseCharacteristicUUID:(nullable NSString *)responseCharacteristicUUID
                                responseTimeoutMs:(int)responseTimeoutMs
                                        ipAddress:(NSString * _Nullable * _Nonnull)ipAddress;

- (NSString *)lastErrorMessage;

@end

NS_ASSUME_NONNULL_END

#endif
