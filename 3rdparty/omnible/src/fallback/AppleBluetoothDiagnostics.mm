#if defined(__APPLE__)

#include "AppleBluetoothDiagnostics.h"

#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>

@interface OMNIBLEBluetoothAvailabilityProbe : NSObject<CBCentralManagerDelegate>

@property(strong) dispatch_queue_t queue;
@property(strong) dispatch_semaphore_t stateUpdated;
@property(strong) CBCentralManager* centralManager;
@property(assign) CBManagerState latestState;

- (CBManagerState)waitForResolvedStateWithTimeout:(NSTimeInterval)timeout;

@end

@implementation OMNIBLEBluetoothAvailabilityProbe

- (instancetype)init {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _queue = dispatch_queue_create("OmniBle.ApplePlatform.BluetoothAvailabilityProbe", DISPATCH_QUEUE_SERIAL);
    _stateUpdated = dispatch_semaphore_create(0);
    _latestState = CBManagerStateUnknown;
    _centralManager = [[CBCentralManager alloc] initWithDelegate:self queue:_queue options:nil];
    _latestState = _centralManager.state;
    return self;
}

- (void)centralManagerDidUpdateState:(CBCentralManager*)central {
    @synchronized(self) {
        _latestState = central.state;
    }

    dispatch_semaphore_signal(_stateUpdated);
}

- (CBManagerState)waitForResolvedStateWithTimeout:(NSTimeInterval)timeout {
    @synchronized(self) {
        if (_latestState != CBManagerStateUnknown) {
            return _latestState;
        }
    }

    const dispatch_time_t deadline = dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(timeout * NSEC_PER_SEC));
    dispatch_semaphore_wait(_stateUpdated, deadline);

    @synchronized(self) {
        return _latestState;
    }
}

@end

namespace {

using OmniBle::ApplePlatform::BluetoothAuthorization;
using OmniBle::ApplePlatform::BluetoothManagerState;

BluetoothAuthorization ToBluetoothAuthorization(CBManagerAuthorization authorization) {
    switch (authorization) {
        case CBManagerAuthorizationNotDetermined:
            return BluetoothAuthorization::NotDetermined;
        case CBManagerAuthorizationRestricted:
            return BluetoothAuthorization::Restricted;
        case CBManagerAuthorizationDenied:
            return BluetoothAuthorization::Denied;
        case CBManagerAuthorizationAllowedAlways:
            return BluetoothAuthorization::AllowedAlways;
    }

    return BluetoothAuthorization::Unknown;
}

BluetoothManagerState ToBluetoothManagerState(CBManagerState state) {
    switch (state) {
        case CBManagerStateUnknown:
            return BluetoothManagerState::Unknown;
        case CBManagerStateResetting:
            return BluetoothManagerState::Resetting;
        case CBManagerStateUnsupported:
            return BluetoothManagerState::Unsupported;
        case CBManagerStateUnauthorized:
            return BluetoothManagerState::Unauthorized;
        case CBManagerStatePoweredOff:
            return BluetoothManagerState::PoweredOff;
        case CBManagerStatePoweredOn:
            return BluetoothManagerState::PoweredOn;
    }

    return BluetoothManagerState::Unknown;
}

}  // namespace

namespace OmniBle::ApplePlatform {

BluetoothAvailabilityDiagnostics QueryBluetoothAvailabilityDiagnostics() {
    OMNIBLEBluetoothAvailabilityProbe* probe = [[OMNIBLEBluetoothAvailabilityProbe alloc] init];
    const CBManagerState state = [probe waitForResolvedStateWithTimeout:5.0];

    BluetoothAvailabilityDiagnostics diagnostics;
    diagnostics.authorization = ToBluetoothAuthorization(CBCentralManager.authorization);
    diagnostics.state = ToBluetoothManagerState(state);
    return diagnostics;
}

}  // namespace OmniBle::ApplePlatform

#endif
