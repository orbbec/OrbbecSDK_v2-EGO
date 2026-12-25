#import <OmniBle/OmniBleObjC.h>

#include <algorithm>
#include <vector>

NS_ASSUME_NONNULL_BEGIN

static NSString *OMNIBLEStringFromCString(const char *text) {
    if (text == nullptr) {
        return @"";
    }

    NSString *value = [NSString stringWithUTF8String:text];
    return value != nil ? value : @"";
}

static NSString *OMNIBLEStringFromFixedCString(const char *text, size_t maxLength) {
    if (text == nullptr || maxLength == 0) {
        return @"";
    }

    size_t length = 0;
    while (length < maxLength && text[length] != '\0') {
        ++length;
    }

    NSString *value = [[NSString alloc] initWithBytes:text length:length encoding:NSUTF8StringEncoding];
    return value != nil ? value : @"";
}

static NSString *OMNIBLELastErrorMessage(OmniBleHandle handle) {
    if (handle == nullptr) {
        return @"";
    }

    size_t requiredSize = 0;
    OmniBleStatus status = OmniBle_GetLastError(handle, nullptr, 0, &requiredSize);
    if (status != OMNIBLE_STATUS_OK || requiredSize <= 1) {
        return @"";
    }

    std::vector<char> buffer(requiredSize, '\0');
    status = OmniBle_GetLastError(handle, buffer.data(), buffer.size(), &requiredSize);
    if (status != OMNIBLE_STATUS_OK) {
        return @"";
    }

    return OMNIBLEStringFromCString(buffer.data());
}

@interface OMNIBLEDeviceInfo ()

- (instancetype)initWithNativeDeviceInfo:(const OmniBleDeviceInfo&)deviceInfo;

@property (nonatomic, copy, readwrite) NSString *deviceName;
@property (nonatomic, copy, readwrite) NSString *deviceAddress;
@property (nonatomic, assign, readwrite) NSInteger RSSI;
@property (nonatomic, assign, readwrite, getter=isConnectable) BOOL connectable;

@end

static OMNIBLEDeviceInfo * _Nullable OMNIBLECreateDeviceInfo(const OmniBleDeviceInfo *deviceInfo) {
    if (deviceInfo == nullptr) {
        return nil;
    }

    return [[OMNIBLEDeviceInfo alloc] initWithNativeDeviceInfo:*deviceInfo];
}

static NSArray<OMNIBLEDeviceInfo *> *OMNIBLECreateDeviceInfoArray(const OmniBleDeviceInfo *deviceInfos,
                                                                      size_t count) {
    NSMutableArray<OMNIBLEDeviceInfo *> *results = [NSMutableArray arrayWithCapacity:count];
    for (size_t index = 0; index < count; ++index) {
        OMNIBLEDeviceInfo *item = OMNIBLECreateDeviceInfo(&deviceInfos[index]);
        if (item != nil) {
            [results addObject:item];
        }
    }
    return [results copy];
}

static void OMNIBLERealtimeScanCallback(const OmniBleDeviceInfo *device,
                                          OmniBleScanEventType eventType,
                                          void *userData) {
    if (device == nullptr || userData == nullptr) {
        return;
    }

    OMNIBLEScanResultHandler handler = (__bridge OMNIBLEScanResultHandler)userData;
    OMNIBLEDeviceInfo *wrappedDevice = OMNIBLECreateDeviceInfo(device);
    if (wrappedDevice == nil) {
        return;
    }

    handler(wrappedDevice, static_cast<OMNIBLEScanEventType>(eventType));
}

@implementation OMNIBLEDeviceInfo

- (instancetype)initWithNativeDeviceInfo:(const OmniBleDeviceInfo&)deviceInfo {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _deviceName = OMNIBLEStringFromFixedCString(deviceInfo.device_name, sizeof(deviceInfo.device_name));
    _deviceAddress = OMNIBLEStringFromFixedCString(deviceInfo.device_address, sizeof(deviceInfo.device_address));
    _RSSI = deviceInfo.rssi;
    _connectable = deviceInfo.is_connectable != 0;
    return self;
}

@end

@interface OMNIBLECharacteristicInfo ()

- (instancetype)initWithNativeCharacteristicInfo:(const OmniBleCharacteristicInfo&)characteristicInfo;

@property (nonatomic, copy, readwrite) NSString *serviceUUID;
@property (nonatomic, copy, readwrite) NSString *characteristicUUID;
@property (nonatomic, assign, readwrite) BOOL canRead;
@property (nonatomic, assign, readwrite) BOOL canWriteRequest;
@property (nonatomic, assign, readwrite) BOOL canWriteCommand;
@property (nonatomic, assign, readwrite) BOOL canNotify;
@property (nonatomic, assign, readwrite) BOOL canIndicate;

@end

@implementation OMNIBLECharacteristicInfo

- (instancetype)initWithNativeCharacteristicInfo:(const OmniBleCharacteristicInfo&)characteristicInfo {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _serviceUUID = OMNIBLEStringFromFixedCString(characteristicInfo.service_uuid,
                                                   sizeof(characteristicInfo.service_uuid));
    _characteristicUUID = OMNIBLEStringFromFixedCString(characteristicInfo.characteristic_uuid,
                                                          sizeof(characteristicInfo.characteristic_uuid));
    _canRead = characteristicInfo.can_read != 0;
    _canWriteRequest = characteristicInfo.can_write_request != 0;
    _canWriteCommand = characteristicInfo.can_write_command != 0;
    _canNotify = characteristicInfo.can_notify != 0;
    _canIndicate = characteristicInfo.can_indicate != 0;
    return self;
}

@end

@interface OMNIBLEWifiProvisioningResult ()

- (instancetype)initWithResultCode:(OMNIBLEProvisioningResultCode)resultCode reason:(NSString *)reason;

@property (nonatomic, assign, readwrite) OMNIBLEProvisioningResultCode resultCode;
@property (nonatomic, assign, readwrite, getter=isSuccessful) BOOL successful;
@property (nonatomic, copy, readwrite) NSString *reason;

@end

@implementation OMNIBLEWifiProvisioningResult

- (instancetype)initWithResultCode:(OMNIBLEProvisioningResultCode)resultCode reason:(NSString *)reason {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _resultCode = resultCode;
    _successful = resultCode == OMNIBLEProvisioningResultCodeSuccess;
    _reason = [reason copy];
    return self;
}

@end

@interface OMNIBLEIPAddressResult ()

- (instancetype)initWithResultCode:(OMNIBLEIPAddressResultCode)resultCode
                         ipAddress:(NSString *)ipAddress
                            reason:(NSString *)reason;

@property (nonatomic, assign, readwrite) OMNIBLEIPAddressResultCode resultCode;
@property (nonatomic, assign, readwrite, getter=isSuccessful) BOOL successful;
@property (nonatomic, copy, readwrite) NSString *ipAddress;
@property (nonatomic, copy, readwrite) NSString *reason;

@end

@implementation OMNIBLEIPAddressResult

- (instancetype)initWithResultCode:(OMNIBLEIPAddressResultCode)resultCode
                         ipAddress:(NSString *)ipAddress
                            reason:(NSString *)reason {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _resultCode = resultCode;
    _successful = resultCode == OMNIBLEIPAddressResultCodeSuccess;
    _ipAddress = [ipAddress copy];
    _reason = [reason copy];
    return self;
}

@end

@interface OMNIBLEWifiScanResult ()

- (instancetype)initWithSSID:(NSString *)SSID;

@property (nonatomic, copy, readwrite) NSString *SSID;

@end

@implementation OMNIBLEWifiScanResult

- (instancetype)initWithSSID:(NSString *)SSID {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _SSID = [SSID copy];
    return self;
}

@end

@interface OMNIBLEBatchProvisioningResult ()

- (instancetype)initWithNativeResult:(const OmniBleBatchProvisionResult&)result;

@property (nonatomic, assign, readwrite) NSUInteger deviceIndex;
@property (nonatomic, copy, readwrite) NSString *deviceName;
@property (nonatomic, copy, readwrite) NSString *deviceAddress;
@property (nonatomic, assign, readwrite) OMNIBLEBatchProvisioningState state;
@property (nonatomic, assign, readwrite) OmniBleStatus status;
@property (nonatomic, assign, readwrite) uint8_t wifiResult;
@property (nonatomic, copy, readwrite) NSString *reason;
@property (nonatomic, assign, readwrite) uint64_t queueElapsedMs;
@property (nonatomic, assign, readwrite) uint64_t connectElapsedMs;
@property (nonatomic, assign, readwrite) uint64_t configureElapsedMs;
@property (nonatomic, assign, readwrite) uint64_t ipElapsedMs;
@property (nonatomic, assign, readwrite) uint64_t totalElapsedMs;
@property (nonatomic, assign, readwrite) uint8_t ipResult;
@property (nonatomic, copy, readwrite) NSString *ipAddress;

@end

@implementation OMNIBLEBatchProvisioningResult

- (instancetype)initWithNativeResult:(const OmniBleBatchProvisionResult&)result {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _deviceIndex = result.device_index;
    _deviceName = OMNIBLEStringFromFixedCString(result.device.device_name, sizeof(result.device.device_name));
    _deviceAddress = OMNIBLEStringFromFixedCString(result.device.device_address,
                                                     sizeof(result.device.device_address));
    _state = static_cast<OMNIBLEBatchProvisioningState>(result.state);
    _status = result.status;
    _wifiResult = result.wifi_result;
    _reason = OMNIBLEStringFromFixedCString(result.reason, sizeof(result.reason));
    _queueElapsedMs = result.queue_elapsed_ms;
    _connectElapsedMs = result.connect_elapsed_ms;
    _configureElapsedMs = result.configure_elapsed_ms;
    _ipElapsedMs = result.ip_elapsed_ms;
    _totalElapsedMs = result.total_elapsed_ms;
    _ipResult = result.ip_result;
    _ipAddress = OMNIBLEStringFromFixedCString(result.ip, sizeof(result.ip));
    return self;
}

@end

@interface OMNIBLEBatchProvisioningContext : NSObject

@property (nonatomic, copy, nullable) OMNIBLEBatchProvisioningProgressHandler progressHandler;

@end

@implementation OMNIBLEBatchProvisioningContext
@end

static void OMNIBLEBatchProvisioningCallback(const OmniBleBatchProvisionResult *result, void *userData) {
    if (result == nullptr || userData == nullptr) {
        return;
    }

    @autoreleasepool {
        OMNIBLEBatchProvisioningContext *context =
            (__bridge OMNIBLEBatchProvisioningContext *)userData;
        OMNIBLEBatchProvisioningResult *wrappedResult =
            [[OMNIBLEBatchProvisioningResult alloc] initWithNativeResult:*result];
        if (wrappedResult == nil) {
            return;
        }

        OMNIBLEBatchProvisioningProgressHandler progressHandler = context.progressHandler;
        if (progressHandler != nil) {
            dispatch_async(dispatch_get_main_queue(), ^{
                progressHandler(wrappedResult);
            });
        }
    }
}

static NSArray<OMNIBLEWifiScanResult *> *OMNIBLECreateWifiScanResultArray(
    const OmniBleWifiScanResult *nativeResults, size_t count) {
    NSMutableArray<OMNIBLEWifiScanResult *> *results = [NSMutableArray arrayWithCapacity:count];
    for (size_t index = 0; index < count; ++index) {
        NSString *ssid = OMNIBLEStringFromFixedCString(nativeResults[index].ssid, sizeof(nativeResults[index].ssid));
        OMNIBLEWifiScanResult *result = [[OMNIBLEWifiScanResult alloc] initWithSSID:ssid];
        if (result != nil) {
            [results addObject:result];
        }
    }
    return [results copy];
}

@interface OMNIBLEClient () {
    OmniBleHandle _handle;
}

@end

@implementation OMNIBLEClient

- (nullable instancetype)init {
    return [self initWithStatus:nullptr];
}

- (nullable instancetype)initWithStatus:(OmniBleStatus * _Nullable)status {
    self = [super init];
    if (self == nil) {
        if (status != nullptr) {
            *status = OMNIBLE_STATUS_OPERATION_FAILED;
        }
        return nil;
    }

    OmniBleStatus createStatus = OmniBle_Create(&_handle);
    if (status != nullptr) {
        *status = createStatus;
    }

    if (createStatus != OMNIBLE_STATUS_OK) {
        return nil;
    }

    return self;
}

- (void)dealloc {
    if (_handle != nullptr) {
        OmniBle_Destroy(_handle);
        _handle = nullptr;
    }
#if !__has_feature(objc_arc)
    [super dealloc];
#endif
}

- (OmniBleStatus)connectByName:(NSString *)deviceName scanTimeoutMs:(int)scanTimeoutMs {
    return OmniBle_ConnectByName(_handle, deviceName.UTF8String, scanTimeoutMs);
}

- (OmniBleStatus)connectByAddress:(NSString *)deviceAddress scanTimeoutMs:(int)scanTimeoutMs {
    return OmniBle_ConnectByAddress(_handle, deviceAddress.UTF8String, scanTimeoutMs);
}

- (OmniBleStatus)disconnect {
    return OmniBle_Disconnect(_handle);
}

- (OmniBleStatus)isConnected:(BOOL *)connected {
    if (connected == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    int nativeConnected = 0;
    OmniBleStatus status = OmniBle_IsConnected(_handle, &nativeConnected);
    *connected = nativeConnected != 0;
    return status;
}

- (OmniBleStatus)getMTU:(uint16_t *)mtu {
    if (mtu == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    return OmniBle_GetMtu(_handle, mtu);
}

- (OmniBleStatus)scanDevicesWithTimeoutMs:(int)scanTimeoutMs
                                    devices:(NSArray<OMNIBLEDeviceInfo *> * _Nullable * _Nonnull)devices {
    if (devices == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *devices = nil;

    size_t count = 0;
    OmniBleStatus status = OmniBle_ScanDevices(_handle, scanTimeoutMs, nullptr, &count);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    if (count == 0) {
        *devices = @[];
        return OMNIBLE_STATUS_OK;
    }

    std::vector<OmniBleDeviceInfo> nativeDevices(count);
    status = OmniBle_ScanDevices(_handle, scanTimeoutMs, nativeDevices.data(), &count);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    *devices = OMNIBLECreateDeviceInfoArray(nativeDevices.data(), count);
    return OMNIBLE_STATUS_OK;
}

- (OmniBleStatus)scanDevicesRealtimeWithTimeoutMs:(int)scanTimeoutMs
                                       resultHandler:(nullable OMNIBLEScanResultHandler)resultHandler
                                             devices:(NSArray<OMNIBLEDeviceInfo *> * _Nullable * _Nonnull)devices {
    if (devices == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *devices = nil;

    OMNIBLEScanResultHandler copiedHandler = [resultHandler copy];
    OmniBleDeviceInfo *nativeDevices = nullptr;
    size_t count = 0;
    OmniBleStatus status = OmniBle_ScanDevicesRealtime(
        _handle,
        scanTimeoutMs,
        OMNIBLERealtimeScanCallback,
        copiedHandler != nil ? (__bridge void *)copiedHandler : nullptr,
        &nativeDevices,
        &count);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    if (nativeDevices == nullptr || count == 0) {
        if (nativeDevices != nullptr) {
            OmniBle_FreeMemory(nativeDevices);
        }
        *devices = @[];
        return OMNIBLE_STATUS_OK;
    }

    *devices = OMNIBLECreateDeviceInfoArray(nativeDevices, count);
    OmniBle_FreeMemory(nativeDevices);
    return OMNIBLE_STATUS_OK;
}

- (OmniBleStatus)listCharacteristics:(NSArray<OMNIBLECharacteristicInfo *> * _Nullable * _Nonnull)characteristics {
    if (characteristics == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *characteristics = nil;

    size_t count = 0;
    OmniBleStatus status = OmniBle_ListCharacteristics(_handle, nullptr, &count);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    if (count == 0) {
        *characteristics = @[];
        return OMNIBLE_STATUS_OK;
    }

    std::vector<OmniBleCharacteristicInfo> nativeCharacteristics(count);
    status = OmniBle_ListCharacteristics(_handle, nativeCharacteristics.data(), &count);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    NSMutableArray<OMNIBLECharacteristicInfo *> *results = [NSMutableArray arrayWithCapacity:count];
    for (size_t index = 0; index < count; ++index) {
        [results addObject:[[OMNIBLECharacteristicInfo alloc]
                               initWithNativeCharacteristicInfo:nativeCharacteristics[index]]];
    }

    *characteristics = [results copy];
    return OMNIBLE_STATUS_OK;
}

- (OmniBleStatus)readValueForServiceUUID:(NSString *)serviceUUID
                        characteristicUUID:(NSString *)characteristicUUID
                                      data:(NSData * _Nullable * _Nonnull)data {
    if (data == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *data = nil;

    uint8_t *nativeData = nullptr;
    size_t nativeDataSize = 0;
    OmniBleStatus status = OmniBle_Read(
        _handle,
        serviceUUID.UTF8String,
        characteristicUUID.UTF8String,
        &nativeData,
        &nativeDataSize);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    if (nativeData != nullptr && nativeDataSize > 0) {
        *data = [NSData dataWithBytes:nativeData length:nativeDataSize];
    } else {
        *data = [NSData data];
    }

    if (nativeData != nullptr) {
        OmniBle_FreeMemory(nativeData);
    }

    return OMNIBLE_STATUS_OK;
}

- (OmniBleStatus)writeRequestForServiceUUID:(NSString *)serviceUUID
                           characteristicUUID:(NSString *)characteristicUUID
                                         data:(nullable NSData *)data {
    const uint8_t *bytes = data.length > 0 ? static_cast<const uint8_t *>(data.bytes) : nullptr;
    return OmniBle_WriteRequest(_handle, serviceUUID.UTF8String, characteristicUUID.UTF8String, bytes, data.length);
}

- (OmniBleStatus)writeCommandForServiceUUID:(NSString *)serviceUUID
                           characteristicUUID:(NSString *)characteristicUUID
                                         data:(nullable NSData *)data {
    const uint8_t *bytes = data.length > 0 ? static_cast<const uint8_t *>(data.bytes) : nullptr;
    return OmniBle_WriteCommand(_handle, serviceUUID.UTF8String, characteristicUUID.UTF8String, bytes, data.length);
}

- (OmniBleStatus)configureWiFiWithSSID:(NSString *)ssid
                                password:(nullable NSString *)password
                               timeoutMs:(int)timeoutMs
                      provisioningResult:(OMNIBLEWifiProvisioningResult * _Nullable * _Nonnull)provisioningResult {
    if (provisioningResult == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *provisioningResult = nil;

    OmniBleWifiConfigResponse response = {};
    NSString *effectivePassword = password != nil ? password : @"";
    OmniBleStatus status = OmniBle_ConfigureWifi(
        _handle,
        ssid.UTF8String,
        effectivePassword.UTF8String,
        timeoutMs,
        &response);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    OMNIBLEProvisioningResultCode resultCode =
        response.result == 0 ? OMNIBLEProvisioningResultCodeSuccess : OMNIBLEProvisioningResultCodeFailure;
    NSString *reason = OMNIBLEStringFromFixedCString(response.reason, sizeof(response.reason));
    *provisioningResult = [[OMNIBLEWifiProvisioningResult alloc] initWithResultCode:resultCode reason:reason];
    return OMNIBLE_STATUS_OK;
}

- (OmniBleStatus)scanWiFiWithSSIDPrefix:(nullable NSString *)ssidPrefix
                           scanTimeSeconds:(uint16_t)scanTimeSeconds
                              fragmentSize:(uint16_t)fragmentSize
                                 timeoutMs:(int)timeoutMs
                          deviceStatusCode:(uint8_t * _Nullable)deviceStatusCode
                                   results:(NSArray<OMNIBLEWifiScanResult *> * _Nullable * _Nonnull)results {
    if (results == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *results = nil;
    if (deviceStatusCode != nullptr) {
        *deviceStatusCode = 0;
    }

    NSString *effectivePrefix = ssidPrefix != nil ? ssidPrefix : @"";
    OmniBleWifiScanResult *nativeResults = nullptr;
    size_t resultCount = 0;
    uint8_t nativeDeviceStatusCode = 0;
    OmniBleStatus status = OmniBle_ScanWifi(
        _handle,
        effectivePrefix.length > 0 ? effectivePrefix.UTF8String : nullptr,
        scanTimeSeconds,
        fragmentSize,
        timeoutMs,
        &nativeResults,
        &resultCount,
        &nativeDeviceStatusCode);

    if (deviceStatusCode != nullptr) {
        *deviceStatusCode = nativeDeviceStatusCode;
    }

    if (status == OMNIBLE_STATUS_OK) {
        *results = OMNIBLECreateWifiScanResultArray(nativeResults, resultCount);
    }
    OmniBle_FreeMemory(nativeResults);
    return status;
}

- (OmniBleStatus)requestIPAddressWithTimeoutMs:(int)timeoutMs
                                          result:(OMNIBLEIPAddressResult * _Nullable * _Nonnull)result {
    if (result == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *result = nil;

    OmniBleIpResponse response = {};
    OmniBleStatus status = OmniBle_RequestIp(_handle, timeoutMs, &response);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    OMNIBLEIPAddressResultCode resultCode =
        static_cast<OMNIBLEIPAddressResultCode>(response.result);
    NSString *ipAddress = OMNIBLEStringFromFixedCString(response.ip, sizeof(response.ip));
    NSString *reason = OMNIBLEStringFromFixedCString(response.reason, sizeof(response.reason));
    *result = [[OMNIBLEIPAddressResult alloc] initWithResultCode:resultCode
                                                        ipAddress:ipAddress
                                                           reason:reason];
    return OMNIBLE_STATUS_OK;
}

- (void)provisionWiFiBatchWithSSID:(NSString *)ssid
                           password:(nullable NSString *)password
                    deviceAddresses:(NSArray<NSString *> *)deviceAddresses
                      scanTimeoutMs:(int)scanTimeoutMs
                    progressHandler:(nullable OMNIBLEBatchProvisioningProgressHandler)progressHandler
                         completion:(nullable OMNIBLEBatchProvisioningCompletionHandler)completion {
    OMNIBLEBatchProvisioningCompletionHandler copiedCompletion = [completion copy];
    if (ssid.length == 0 || deviceAddresses.count == 0) {
        if (copiedCompletion != nil) {
            dispatch_async(dispatch_get_main_queue(), ^{
                copiedCompletion(OMNIBLE_STATUS_INVALID_ARGUMENT, @[]);
            });
        }
        return;
    }

    NSArray<NSString *> *copiedAddresses = [deviceAddresses copy];
    for (id address in copiedAddresses) {
        if (![address isKindOfClass:NSString.class] || [(NSString *)address length] == 0) {
            if (copiedCompletion != nil) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    copiedCompletion(OMNIBLE_STATUS_INVALID_ARGUMENT, @[]);
                });
            }
            return;
        }
    }

    NSString *copiedSSID = [ssid copy];
    NSString *copiedPassword = [password copy] ?: @"";
    OMNIBLEBatchProvisioningProgressHandler copiedProgressHandler = [progressHandler copy];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            const char *ssidText = copiedSSID.UTF8String;
            const char *passwordText = copiedPassword.UTF8String;
            if (ssidText == nullptr || passwordText == nullptr) {
                if (copiedCompletion != nil) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        copiedCompletion(OMNIBLE_STATUS_INVALID_ARGUMENT, @[]);
                    });
                }
                return;
            }

            OmniBleScanSnapshot snapshot = nullptr;
            OmniBleStatus status = OmniBle_CreateScanSnapshot(scanTimeoutMs, &snapshot);
            if (status != OMNIBLE_STATUS_OK) {
                if (copiedCompletion != nil) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        copiedCompletion(status, @[]);
                    });
                }
                return;
            }

            size_t deviceCount = 0;
            status = OmniBle_GetScanSnapshotDevices(snapshot, nullptr, &deviceCount);
            std::vector<OmniBleDeviceInfo> devices(deviceCount);
            if (status == OMNIBLE_STATUS_OK && deviceCount > 0) {
                size_t capacity = devices.size();
                status = OmniBle_GetScanSnapshotDevices(snapshot, devices.data(), &capacity);
                if (status == OMNIBLE_STATUS_OK) {
                    devices.resize(capacity);
                }
            }
            if (status != OMNIBLE_STATUS_OK) {
                OmniBle_DestroyScanSnapshot(snapshot);
                if (copiedCompletion != nil) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        copiedCompletion(status, @[]);
                    });
                }
                return;
            }

            std::vector<size_t> selectedIndices;
            selectedIndices.reserve(copiedAddresses.count);
            for (NSString *address in copiedAddresses) {
                size_t selectedIndex = devices.size();
                for (size_t index = 0; index < devices.size(); ++index) {
                    NSString *deviceAddress = OMNIBLEStringFromFixedCString(
                        devices[index].device_address, sizeof(devices[index].device_address));
                    if ([address isEqualToString:deviceAddress]) {
                        if (devices[index].is_connectable == 0) {
                            NSLog(@"OmniBle: Device %@ is not flagged connectable in the scan snapshot; attempting connection anyway.", address);
                        }
                        selectedIndex = index;
                        break;
                    }
                }

                if (selectedIndex == devices.size() ||
                    std::find(selectedIndices.begin(), selectedIndices.end(), selectedIndex) != selectedIndices.end()) {
                    OmniBle_DestroyScanSnapshot(snapshot);
                    if (copiedCompletion != nil) {
                        dispatch_async(dispatch_get_main_queue(), ^{
                            copiedCompletion(OMNIBLE_STATUS_DEVICE_NOT_FOUND, @[]);
                        });
                    }
                    return;
                }
                selectedIndices.push_back(selectedIndex);
            }

            OMNIBLEBatchProvisioningContext *context = [[OMNIBLEBatchProvisioningContext alloc] init];
            context.progressHandler = copiedProgressHandler;
            OmniBleBatchProvisionRequest request = {};
            request.device_indices = selectedIndices.data();
            request.device_count = selectedIndices.size();
            request.ssid = ssidText;
            request.password = passwordText;
            std::vector<OmniBleBatchProvisionResult> batchResults(selectedIndices.size());
            size_t batchResultCount = batchResults.size();
            status = OmniBle_ProvisionWifiBatch(
                snapshot, &request, batchResults.data(), &batchResultCount,
                OMNIBLEBatchProvisioningCallback, (__bridge void *)context);
            OmniBle_DestroyScanSnapshot(snapshot);

            NSMutableArray<OMNIBLEBatchProvisioningResult *> *results =
                [NSMutableArray arrayWithCapacity:batchResultCount];
            for (size_t index = 0; index < batchResultCount; ++index) {
                OMNIBLEBatchProvisioningResult *result =
                    [[OMNIBLEBatchProvisioningResult alloc] initWithNativeResult:batchResults[index]];
                if (result != nil) {
                    [results addObject:result];
                }
            }

            if (copiedCompletion != nil) {
                NSArray<OMNIBLEBatchProvisioningResult *> *finalResults = [results copy];
                dispatch_async(dispatch_get_main_queue(), ^{
                    copiedCompletion(status, finalResults);
                });
            }
        }
    });
}

- (OmniBleStatus)syncWristBluetoothNames:(NSArray<NSString *> *)deviceNames {
    if (deviceNames == nil) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::vector<const char *> namePointers;
    namePointers.reserve(deviceNames.count);
    for (NSString *deviceName in deviceNames) {
        if (![deviceName isKindOfClass:NSString.class]) {
            return OMNIBLE_STATUS_INVALID_ARGUMENT;
        }
        namePointers.push_back(deviceName.UTF8String);
    }

    return OmniBle_SyncWristBluetoothNames(
        _handle,
        namePointers.empty() ? nullptr : namePointers.data(),
        namePointers.size());
}

- (OmniBleStatus)configureWiFiWithServiceUUID:(NSString *)serviceUUID
                      requestCharacteristicUUID:(NSString *)requestCharacteristicUUID
                     responseCharacteristicUUID:(nullable NSString *)responseCharacteristicUUID
                                       wifiName:(NSString *)wifiName
                                       password:(nullable NSString *)password
                              responseTimeoutMs:(int)responseTimeoutMs
                             provisioningResult:(OMNIBLEWifiProvisioningResult * _Nullable * _Nonnull)provisioningResult {
    (void)serviceUUID;
    (void)requestCharacteristicUUID;
    (void)responseCharacteristicUUID;
    return [self configureWiFiWithSSID:wifiName
                              password:password
                             timeoutMs:responseTimeoutMs
                    provisioningResult:provisioningResult];
}

- (OmniBleStatus)requestIPAddressForServiceUUID:(NSString *)serviceUUID
                        requestCharacteristicUUID:(NSString *)requestCharacteristicUUID
                       responseCharacteristicUUID:(nullable NSString *)responseCharacteristicUUID
                                responseTimeoutMs:(int)responseTimeoutMs
                                        ipAddress:(NSString * _Nullable * _Nonnull)ipAddress {
    if (ipAddress == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *ipAddress = nil;
    (void)serviceUUID;
    (void)requestCharacteristicUUID;
    (void)responseCharacteristicUUID;

    OMNIBLEIPAddressResult *result = nil;
    OmniBleStatus status = [self requestIPAddressWithTimeoutMs:responseTimeoutMs result:&result];
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    *ipAddress = result.ipAddress;
    return OMNIBLE_STATUS_OK;
}

- (NSString *)lastErrorMessage {
    return OMNIBLELastErrorMessage(_handle);
}

@end

NS_ASSUME_NONNULL_END
