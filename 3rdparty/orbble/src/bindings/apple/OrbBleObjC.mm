#import <OrbBle/OrbBleObjC.h>

#include <algorithm>
#include <vector>

NS_ASSUME_NONNULL_BEGIN

static NSString *ORBBLEStringFromCString(const char *text) {
    if (text == nullptr) {
        return @"";
    }

    NSString *value = [NSString stringWithUTF8String:text];
    return value != nil ? value : @"";
}

static NSString *ORBBLEStringFromFixedCString(const char *text, size_t maxLength) {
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

static NSString *ORBBLELastErrorMessage(OrbBleHandle handle) {
    if (handle == nullptr) {
        return @"";
    }

    size_t requiredSize = 0;
    OrbBleStatus status = OrbBle_GetLastError(handle, nullptr, 0, &requiredSize);
    if (status != ORBBLE_STATUS_OK || requiredSize <= 1) {
        return @"";
    }

    std::vector<char> buffer(requiredSize, '\0');
    status = OrbBle_GetLastError(handle, buffer.data(), buffer.size(), &requiredSize);
    if (status != ORBBLE_STATUS_OK) {
        return @"";
    }

    return ORBBLEStringFromCString(buffer.data());
}

@interface ORBBLEDeviceInfo ()

- (instancetype)initWithNativeDeviceInfo:(const OrbBleDeviceInfo&)deviceInfo;

@property (nonatomic, copy, readwrite) NSString *deviceName;
@property (nonatomic, copy, readwrite) NSString *deviceAddress;
@property (nonatomic, assign, readwrite) NSInteger RSSI;
@property (nonatomic, assign, readwrite, getter=isConnectable) BOOL connectable;

@end

static ORBBLEDeviceInfo * _Nullable ORBBLECreateDeviceInfo(const OrbBleDeviceInfo *deviceInfo) {
    if (deviceInfo == nullptr) {
        return nil;
    }

    return [[ORBBLEDeviceInfo alloc] initWithNativeDeviceInfo:*deviceInfo];
}

static NSArray<ORBBLEDeviceInfo *> *ORBBLECreateDeviceInfoArray(const OrbBleDeviceInfo *deviceInfos,
                                                                      size_t count) {
    NSMutableArray<ORBBLEDeviceInfo *> *results = [NSMutableArray arrayWithCapacity:count];
    for (size_t index = 0; index < count; ++index) {
        ORBBLEDeviceInfo *item = ORBBLECreateDeviceInfo(&deviceInfos[index]);
        if (item != nil) {
            [results addObject:item];
        }
    }
    return [results copy];
}

static void ORBBLERealtimeScanCallback(const OrbBleDeviceInfo *device,
                                          OrbBleScanEventType eventType,
                                          void *userData) {
    if (device == nullptr || userData == nullptr) {
        return;
    }

    ORBBLEScanResultHandler handler = (__bridge ORBBLEScanResultHandler)userData;
    ORBBLEDeviceInfo *wrappedDevice = ORBBLECreateDeviceInfo(device);
    if (wrappedDevice == nil) {
        return;
    }

    handler(wrappedDevice, static_cast<ORBBLEScanEventType>(eventType));
}

@implementation ORBBLEDeviceInfo

- (instancetype)initWithNativeDeviceInfo:(const OrbBleDeviceInfo&)deviceInfo {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _deviceName = ORBBLEStringFromFixedCString(deviceInfo.device_name, sizeof(deviceInfo.device_name));
    _deviceAddress = ORBBLEStringFromFixedCString(deviceInfo.device_address, sizeof(deviceInfo.device_address));
    _RSSI = deviceInfo.rssi;
    _connectable = deviceInfo.is_connectable != 0;
    return self;
}

@end

@interface ORBBLECharacteristicInfo ()

- (instancetype)initWithNativeCharacteristicInfo:(const OrbBleCharacteristicInfo&)characteristicInfo;

@property (nonatomic, copy, readwrite) NSString *serviceUUID;
@property (nonatomic, copy, readwrite) NSString *characteristicUUID;
@property (nonatomic, assign, readwrite) BOOL canRead;
@property (nonatomic, assign, readwrite) BOOL canWriteRequest;
@property (nonatomic, assign, readwrite) BOOL canWriteCommand;
@property (nonatomic, assign, readwrite) BOOL canNotify;
@property (nonatomic, assign, readwrite) BOOL canIndicate;

@end

@implementation ORBBLECharacteristicInfo

- (instancetype)initWithNativeCharacteristicInfo:(const OrbBleCharacteristicInfo&)characteristicInfo {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _serviceUUID = ORBBLEStringFromFixedCString(characteristicInfo.service_uuid,
                                                   sizeof(characteristicInfo.service_uuid));
    _characteristicUUID = ORBBLEStringFromFixedCString(characteristicInfo.characteristic_uuid,
                                                          sizeof(characteristicInfo.characteristic_uuid));
    _canRead = characteristicInfo.can_read != 0;
    _canWriteRequest = characteristicInfo.can_write_request != 0;
    _canWriteCommand = characteristicInfo.can_write_command != 0;
    _canNotify = characteristicInfo.can_notify != 0;
    _canIndicate = characteristicInfo.can_indicate != 0;
    return self;
}

@end

@interface ORBBLEWifiProvisioningResult ()

- (instancetype)initWithResultCode:(ORBBLEProvisioningResultCode)resultCode reason:(NSString *)reason;

@property (nonatomic, assign, readwrite) ORBBLEProvisioningResultCode resultCode;
@property (nonatomic, assign, readwrite, getter=isSuccessful) BOOL successful;
@property (nonatomic, copy, readwrite) NSString *reason;

@end

@implementation ORBBLEWifiProvisioningResult

- (instancetype)initWithResultCode:(ORBBLEProvisioningResultCode)resultCode reason:(NSString *)reason {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _resultCode = resultCode;
    _successful = resultCode == ORBBLEProvisioningResultCodeSuccess;
    _reason = [reason copy];
    return self;
}

@end

@interface ORBBLEIPAddressResult ()

- (instancetype)initWithResultCode:(ORBBLEIPAddressResultCode)resultCode
                         ipAddress:(NSString *)ipAddress
                            reason:(NSString *)reason;

@property (nonatomic, assign, readwrite) ORBBLEIPAddressResultCode resultCode;
@property (nonatomic, assign, readwrite, getter=isSuccessful) BOOL successful;
@property (nonatomic, copy, readwrite) NSString *ipAddress;
@property (nonatomic, copy, readwrite) NSString *reason;

@end

@implementation ORBBLEIPAddressResult

- (instancetype)initWithResultCode:(ORBBLEIPAddressResultCode)resultCode
                         ipAddress:(NSString *)ipAddress
                            reason:(NSString *)reason {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _resultCode = resultCode;
    _successful = resultCode == ORBBLEIPAddressResultCodeSuccess;
    _ipAddress = [ipAddress copy];
    _reason = [reason copy];
    return self;
}

@end

@interface ORBBLEWifiScanResult ()

- (instancetype)initWithSSID:(NSString *)SSID;

@property (nonatomic, copy, readwrite) NSString *SSID;

@end

@implementation ORBBLEWifiScanResult

- (instancetype)initWithSSID:(NSString *)SSID {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _SSID = [SSID copy];
    return self;
}

@end

@interface ORBBLEBatchProvisioningResult ()

- (instancetype)initWithNativeResult:(const OrbBleBatchProvisionResult&)result;

@property (nonatomic, assign, readwrite) NSUInteger deviceIndex;
@property (nonatomic, copy, readwrite) NSString *deviceName;
@property (nonatomic, copy, readwrite) NSString *deviceAddress;
@property (nonatomic, assign, readwrite) ORBBLEBatchProvisioningState state;
@property (nonatomic, assign, readwrite) OrbBleStatus status;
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

@implementation ORBBLEBatchProvisioningResult

- (instancetype)initWithNativeResult:(const OrbBleBatchProvisionResult&)result {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _deviceIndex = result.device_index;
    _deviceName = ORBBLEStringFromFixedCString(result.device.device_name, sizeof(result.device.device_name));
    _deviceAddress = ORBBLEStringFromFixedCString(result.device.device_address,
                                                     sizeof(result.device.device_address));
    _state = static_cast<ORBBLEBatchProvisioningState>(result.state);
    _status = result.status;
    _wifiResult = result.wifi_result;
    _reason = ORBBLEStringFromFixedCString(result.reason, sizeof(result.reason));
    _queueElapsedMs = result.queue_elapsed_ms;
    _connectElapsedMs = result.connect_elapsed_ms;
    _configureElapsedMs = result.configure_elapsed_ms;
    _ipElapsedMs = result.ip_elapsed_ms;
    _totalElapsedMs = result.total_elapsed_ms;
    _ipResult = result.ip_result;
    _ipAddress = ORBBLEStringFromFixedCString(result.ip, sizeof(result.ip));
    return self;
}

@end

@interface ORBBLEBatchProvisioningContext : NSObject

@property (nonatomic, copy, nullable) ORBBLEBatchProvisioningProgressHandler progressHandler;

@end

@implementation ORBBLEBatchProvisioningContext
@end

static void ORBBLEBatchProvisioningCallback(const OrbBleBatchProvisionResult *result, void *userData) {
    if (result == nullptr || userData == nullptr) {
        return;
    }

    @autoreleasepool {
        ORBBLEBatchProvisioningContext *context =
            (__bridge ORBBLEBatchProvisioningContext *)userData;
        ORBBLEBatchProvisioningResult *wrappedResult =
            [[ORBBLEBatchProvisioningResult alloc] initWithNativeResult:*result];
        if (wrappedResult == nil) {
            return;
        }

        ORBBLEBatchProvisioningProgressHandler progressHandler = context.progressHandler;
        if (progressHandler != nil) {
            dispatch_async(dispatch_get_main_queue(), ^{
                progressHandler(wrappedResult);
            });
        }
    }
}

static NSArray<ORBBLEWifiScanResult *> *ORBBLECreateWifiScanResultArray(
    const OrbBleWifiScanResult *nativeResults, size_t count) {
    NSMutableArray<ORBBLEWifiScanResult *> *results = [NSMutableArray arrayWithCapacity:count];
    for (size_t index = 0; index < count; ++index) {
        NSString *ssid = ORBBLEStringFromFixedCString(nativeResults[index].ssid, sizeof(nativeResults[index].ssid));
        ORBBLEWifiScanResult *result = [[ORBBLEWifiScanResult alloc] initWithSSID:ssid];
        if (result != nil) {
            [results addObject:result];
        }
    }
    return [results copy];
}

@interface ORBBLEClient () {
    OrbBleHandle _handle;
}

@end

@implementation ORBBLEClient

- (nullable instancetype)init {
    return [self initWithStatus:nullptr];
}

- (nullable instancetype)initWithStatus:(OrbBleStatus * _Nullable)status {
    self = [super init];
    if (self == nil) {
        if (status != nullptr) {
            *status = ORBBLE_STATUS_OPERATION_FAILED;
        }
        return nil;
    }

    OrbBleStatus createStatus = OrbBle_Create(&_handle);
    if (status != nullptr) {
        *status = createStatus;
    }

    if (createStatus != ORBBLE_STATUS_OK) {
        return nil;
    }

    return self;
}

- (void)dealloc {
    if (_handle != nullptr) {
        OrbBle_Destroy(_handle);
        _handle = nullptr;
    }
#if !__has_feature(objc_arc)
    [super dealloc];
#endif
}

- (OrbBleStatus)connectByName:(NSString *)deviceName scanTimeoutMs:(int)scanTimeoutMs {
    return OrbBle_ConnectByName(_handle, deviceName.UTF8String, scanTimeoutMs);
}

- (OrbBleStatus)connectByAddress:(NSString *)deviceAddress scanTimeoutMs:(int)scanTimeoutMs {
    return OrbBle_ConnectByAddress(_handle, deviceAddress.UTF8String, scanTimeoutMs);
}

- (OrbBleStatus)disconnect {
    return OrbBle_Disconnect(_handle);
}

- (OrbBleStatus)isConnected:(BOOL *)connected {
    if (connected == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    int nativeConnected = 0;
    OrbBleStatus status = OrbBle_IsConnected(_handle, &nativeConnected);
    *connected = nativeConnected != 0;
    return status;
}

- (OrbBleStatus)getMTU:(uint16_t *)mtu {
    if (mtu == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }
    return OrbBle_GetMtu(_handle, mtu);
}

- (OrbBleStatus)scanDevicesWithTimeoutMs:(int)scanTimeoutMs
                                    devices:(NSArray<ORBBLEDeviceInfo *> * _Nullable * _Nonnull)devices {
    if (devices == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    *devices = nil;

    size_t count = 0;
    OrbBleStatus status = OrbBle_ScanDevices(_handle, scanTimeoutMs, nullptr, &count);
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    if (count == 0) {
        *devices = @[];
        return ORBBLE_STATUS_OK;
    }

    std::vector<OrbBleDeviceInfo> nativeDevices(count);
    status = OrbBle_ScanDevices(_handle, scanTimeoutMs, nativeDevices.data(), &count);
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    *devices = ORBBLECreateDeviceInfoArray(nativeDevices.data(), count);
    return ORBBLE_STATUS_OK;
}

- (OrbBleStatus)scanDevicesRealtimeWithTimeoutMs:(int)scanTimeoutMs
                                       resultHandler:(nullable ORBBLEScanResultHandler)resultHandler
                                             devices:(NSArray<ORBBLEDeviceInfo *> * _Nullable * _Nonnull)devices {
    if (devices == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    *devices = nil;

    ORBBLEScanResultHandler copiedHandler = [resultHandler copy];
    OrbBleDeviceInfo *nativeDevices = nullptr;
    size_t count = 0;
    OrbBleStatus status = OrbBle_ScanDevicesRealtime(
        _handle,
        scanTimeoutMs,
        ORBBLERealtimeScanCallback,
        copiedHandler != nil ? (__bridge void *)copiedHandler : nullptr,
        &nativeDevices,
        &count);
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    if (nativeDevices == nullptr || count == 0) {
        if (nativeDevices != nullptr) {
            OrbBle_FreeMemory(nativeDevices);
        }
        *devices = @[];
        return ORBBLE_STATUS_OK;
    }

    *devices = ORBBLECreateDeviceInfoArray(nativeDevices, count);
    OrbBle_FreeMemory(nativeDevices);
    return ORBBLE_STATUS_OK;
}

- (OrbBleStatus)listCharacteristics:(NSArray<ORBBLECharacteristicInfo *> * _Nullable * _Nonnull)characteristics {
    if (characteristics == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    *characteristics = nil;

    size_t count = 0;
    OrbBleStatus status = OrbBle_ListCharacteristics(_handle, nullptr, &count);
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    if (count == 0) {
        *characteristics = @[];
        return ORBBLE_STATUS_OK;
    }

    std::vector<OrbBleCharacteristicInfo> nativeCharacteristics(count);
    status = OrbBle_ListCharacteristics(_handle, nativeCharacteristics.data(), &count);
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    NSMutableArray<ORBBLECharacteristicInfo *> *results = [NSMutableArray arrayWithCapacity:count];
    for (size_t index = 0; index < count; ++index) {
        [results addObject:[[ORBBLECharacteristicInfo alloc]
                               initWithNativeCharacteristicInfo:nativeCharacteristics[index]]];
    }

    *characteristics = [results copy];
    return ORBBLE_STATUS_OK;
}

- (OrbBleStatus)readValueForServiceUUID:(NSString *)serviceUUID
                        characteristicUUID:(NSString *)characteristicUUID
                                      data:(NSData * _Nullable * _Nonnull)data {
    if (data == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    *data = nil;

    uint8_t *nativeData = nullptr;
    size_t nativeDataSize = 0;
    OrbBleStatus status = OrbBle_Read(
        _handle,
        serviceUUID.UTF8String,
        characteristicUUID.UTF8String,
        &nativeData,
        &nativeDataSize);
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    if (nativeData != nullptr && nativeDataSize > 0) {
        *data = [NSData dataWithBytes:nativeData length:nativeDataSize];
    } else {
        *data = [NSData data];
    }

    if (nativeData != nullptr) {
        OrbBle_FreeMemory(nativeData);
    }

    return ORBBLE_STATUS_OK;
}

- (OrbBleStatus)writeRequestForServiceUUID:(NSString *)serviceUUID
                           characteristicUUID:(NSString *)characteristicUUID
                                         data:(nullable NSData *)data {
    const uint8_t *bytes = data.length > 0 ? static_cast<const uint8_t *>(data.bytes) : nullptr;
    return OrbBle_WriteRequest(_handle, serviceUUID.UTF8String, characteristicUUID.UTF8String, bytes, data.length);
}

- (OrbBleStatus)writeCommandForServiceUUID:(NSString *)serviceUUID
                           characteristicUUID:(NSString *)characteristicUUID
                                         data:(nullable NSData *)data {
    const uint8_t *bytes = data.length > 0 ? static_cast<const uint8_t *>(data.bytes) : nullptr;
    return OrbBle_WriteCommand(_handle, serviceUUID.UTF8String, characteristicUUID.UTF8String, bytes, data.length);
}

- (OrbBleStatus)configureWiFiWithSSID:(NSString *)ssid
                                password:(nullable NSString *)password
                               timeoutMs:(int)timeoutMs
                      provisioningResult:(ORBBLEWifiProvisioningResult * _Nullable * _Nonnull)provisioningResult {
    if (provisioningResult == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    *provisioningResult = nil;

    OrbBleWifiConfigResponse response = {};
    NSString *effectivePassword = password != nil ? password : @"";
    OrbBleStatus status = OrbBle_ConfigureWifi(
        _handle,
        ssid.UTF8String,
        effectivePassword.UTF8String,
        timeoutMs,
        &response);
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    ORBBLEProvisioningResultCode resultCode =
        response.result == 0 ? ORBBLEProvisioningResultCodeSuccess : ORBBLEProvisioningResultCodeFailure;
    NSString *reason = ORBBLEStringFromFixedCString(response.reason, sizeof(response.reason));
    *provisioningResult = [[ORBBLEWifiProvisioningResult alloc] initWithResultCode:resultCode reason:reason];
    return ORBBLE_STATUS_OK;
}

- (OrbBleStatus)scanWiFiWithSSIDPrefix:(nullable NSString *)ssidPrefix
                           scanTimeSeconds:(uint16_t)scanTimeSeconds
                              fragmentSize:(uint16_t)fragmentSize
                                 timeoutMs:(int)timeoutMs
                          deviceStatusCode:(uint8_t * _Nullable)deviceStatusCode
                                   results:(NSArray<ORBBLEWifiScanResult *> * _Nullable * _Nonnull)results {
    if (results == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    *results = nil;
    if (deviceStatusCode != nullptr) {
        *deviceStatusCode = 0;
    }

    NSString *effectivePrefix = ssidPrefix != nil ? ssidPrefix : @"";
    OrbBleWifiScanResult *nativeResults = nullptr;
    size_t resultCount = 0;
    uint8_t nativeDeviceStatusCode = 0;
    OrbBleStatus status = OrbBle_ScanWifi(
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

    if (status == ORBBLE_STATUS_OK) {
        *results = ORBBLECreateWifiScanResultArray(nativeResults, resultCount);
    }
    OrbBle_FreeMemory(nativeResults);
    return status;
}

- (OrbBleStatus)requestIPAddressWithTimeoutMs:(int)timeoutMs
                                          result:(ORBBLEIPAddressResult * _Nullable * _Nonnull)result {
    if (result == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    *result = nil;

    OrbBleIpResponse response = {};
    OrbBleStatus status = OrbBle_RequestIp(_handle, timeoutMs, &response);
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    ORBBLEIPAddressResultCode resultCode =
        static_cast<ORBBLEIPAddressResultCode>(response.result);
    NSString *ipAddress = ORBBLEStringFromFixedCString(response.ip, sizeof(response.ip));
    NSString *reason = ORBBLEStringFromFixedCString(response.reason, sizeof(response.reason));
    *result = [[ORBBLEIPAddressResult alloc] initWithResultCode:resultCode
                                                        ipAddress:ipAddress
                                                           reason:reason];
    return ORBBLE_STATUS_OK;
}

- (void)provisionWiFiBatchWithSSID:(NSString *)ssid
                           password:(nullable NSString *)password
                    deviceAddresses:(NSArray<NSString *> *)deviceAddresses
                      scanTimeoutMs:(int)scanTimeoutMs
                    progressHandler:(nullable ORBBLEBatchProvisioningProgressHandler)progressHandler
                         completion:(nullable ORBBLEBatchProvisioningCompletionHandler)completion {
    ORBBLEBatchProvisioningCompletionHandler copiedCompletion = [completion copy];
    if (ssid.length == 0 || deviceAddresses.count == 0) {
        if (copiedCompletion != nil) {
            dispatch_async(dispatch_get_main_queue(), ^{
                copiedCompletion(ORBBLE_STATUS_INVALID_ARGUMENT, @[]);
            });
        }
        return;
    }

    NSArray<NSString *> *copiedAddresses = [deviceAddresses copy];
    for (id address in copiedAddresses) {
        if (![address isKindOfClass:NSString.class] || [(NSString *)address length] == 0) {
            if (copiedCompletion != nil) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    copiedCompletion(ORBBLE_STATUS_INVALID_ARGUMENT, @[]);
                });
            }
            return;
        }
    }

    NSString *copiedSSID = [ssid copy];
    NSString *copiedPassword = [password copy] ?: @"";
    ORBBLEBatchProvisioningProgressHandler copiedProgressHandler = [progressHandler copy];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            const char *ssidText = copiedSSID.UTF8String;
            const char *passwordText = copiedPassword.UTF8String;
            if (ssidText == nullptr || passwordText == nullptr) {
                if (copiedCompletion != nil) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        copiedCompletion(ORBBLE_STATUS_INVALID_ARGUMENT, @[]);
                    });
                }
                return;
            }

            OrbBleScanSnapshot snapshot = nullptr;
            OrbBleStatus status = OrbBle_CreateScanSnapshot(scanTimeoutMs, &snapshot);
            if (status != ORBBLE_STATUS_OK) {
                if (copiedCompletion != nil) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        copiedCompletion(status, @[]);
                    });
                }
                return;
            }

            size_t deviceCount = 0;
            status = OrbBle_GetScanSnapshotDevices(snapshot, nullptr, &deviceCount);
            std::vector<OrbBleDeviceInfo> devices(deviceCount);
            if (status == ORBBLE_STATUS_OK && deviceCount > 0) {
                size_t capacity = devices.size();
                status = OrbBle_GetScanSnapshotDevices(snapshot, devices.data(), &capacity);
                if (status == ORBBLE_STATUS_OK) {
                    devices.resize(capacity);
                }
            }
            if (status != ORBBLE_STATUS_OK) {
                OrbBle_DestroyScanSnapshot(snapshot);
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
                    NSString *deviceAddress = ORBBLEStringFromFixedCString(
                        devices[index].device_address, sizeof(devices[index].device_address));
                    if ([address isEqualToString:deviceAddress]) {
                        if (devices[index].is_connectable == 0) {
                            NSLog(@"OrbBle: Device %@ is not flagged connectable in the scan snapshot; attempting connection anyway.", address);
                        }
                        selectedIndex = index;
                        break;
                    }
                }

                if (selectedIndex == devices.size() ||
                    std::find(selectedIndices.begin(), selectedIndices.end(), selectedIndex) != selectedIndices.end()) {
                    OrbBle_DestroyScanSnapshot(snapshot);
                    if (copiedCompletion != nil) {
                        dispatch_async(dispatch_get_main_queue(), ^{
                            copiedCompletion(ORBBLE_STATUS_DEVICE_NOT_FOUND, @[]);
                        });
                    }
                    return;
                }
                selectedIndices.push_back(selectedIndex);
            }

            ORBBLEBatchProvisioningContext *context = [[ORBBLEBatchProvisioningContext alloc] init];
            context.progressHandler = copiedProgressHandler;
            OrbBleBatchProvisionRequest request = {};
            request.device_indices = selectedIndices.data();
            request.device_count = selectedIndices.size();
            request.ssid = ssidText;
            request.password = passwordText;
            std::vector<OrbBleBatchProvisionResult> batchResults(selectedIndices.size());
            size_t batchResultCount = batchResults.size();
            status = OrbBle_ProvisionWifiBatch(
                snapshot, &request, batchResults.data(), &batchResultCount,
                ORBBLEBatchProvisioningCallback, (__bridge void *)context);
            OrbBle_DestroyScanSnapshot(snapshot);

            NSMutableArray<ORBBLEBatchProvisioningResult *> *results =
                [NSMutableArray arrayWithCapacity:batchResultCount];
            for (size_t index = 0; index < batchResultCount; ++index) {
                ORBBLEBatchProvisioningResult *result =
                    [[ORBBLEBatchProvisioningResult alloc] initWithNativeResult:batchResults[index]];
                if (result != nil) {
                    [results addObject:result];
                }
            }

            if (copiedCompletion != nil) {
                NSArray<ORBBLEBatchProvisioningResult *> *finalResults = [results copy];
                dispatch_async(dispatch_get_main_queue(), ^{
                    copiedCompletion(status, finalResults);
                });
            }
        }
    });
}

- (OrbBleStatus)syncWristBluetoothNames:(NSArray<NSString *> *)deviceNames {
    if (deviceNames == nil) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    std::vector<const char *> namePointers;
    namePointers.reserve(deviceNames.count);
    for (NSString *deviceName in deviceNames) {
        if (![deviceName isKindOfClass:NSString.class]) {
            return ORBBLE_STATUS_INVALID_ARGUMENT;
        }
        namePointers.push_back(deviceName.UTF8String);
    }

    return OrbBle_SyncWristBluetoothNames(
        _handle,
        namePointers.empty() ? nullptr : namePointers.data(),
        namePointers.size());
}

- (OrbBleStatus)configureWiFiWithServiceUUID:(NSString *)serviceUUID
                      requestCharacteristicUUID:(NSString *)requestCharacteristicUUID
                     responseCharacteristicUUID:(nullable NSString *)responseCharacteristicUUID
                                       wifiName:(NSString *)wifiName
                                       password:(nullable NSString *)password
                              responseTimeoutMs:(int)responseTimeoutMs
                             provisioningResult:(ORBBLEWifiProvisioningResult * _Nullable * _Nonnull)provisioningResult {
    (void)serviceUUID;
    (void)requestCharacteristicUUID;
    (void)responseCharacteristicUUID;
    return [self configureWiFiWithSSID:wifiName
                              password:password
                             timeoutMs:responseTimeoutMs
                    provisioningResult:provisioningResult];
}

- (OrbBleStatus)requestIPAddressForServiceUUID:(NSString *)serviceUUID
                        requestCharacteristicUUID:(NSString *)requestCharacteristicUUID
                       responseCharacteristicUUID:(nullable NSString *)responseCharacteristicUUID
                                responseTimeoutMs:(int)responseTimeoutMs
                                        ipAddress:(NSString * _Nullable * _Nonnull)ipAddress {
    if (ipAddress == nullptr) {
        return ORBBLE_STATUS_INVALID_ARGUMENT;
    }

    *ipAddress = nil;
    (void)serviceUUID;
    (void)requestCharacteristicUUID;
    (void)responseCharacteristicUUID;

    ORBBLEIPAddressResult *result = nil;
    OrbBleStatus status = [self requestIPAddressWithTimeoutMs:responseTimeoutMs result:&result];
    if (status != ORBBLE_STATUS_OK) {
        return status;
    }

    *ipAddress = result.ipAddress;
    return ORBBLE_STATUS_OK;
}

- (NSString *)lastErrorMessage {
    return ORBBLELastErrorMessage(_handle);
}

@end

NS_ASSUME_NONNULL_END
