#pragma once

#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>

#include <orbble/Types.h>

OrbBle::BluetoothUUID uuidToOrbBle(CBUUID* uuid);
NSString* uuidToString(CBUUID* uuid);
