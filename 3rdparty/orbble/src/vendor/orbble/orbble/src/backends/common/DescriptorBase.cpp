#include "DescriptorBase.h"

using namespace OrbBle;

DescriptorBase::DescriptorBase(const BluetoothUUID& uuid) : uuid_(uuid) {}

BluetoothUUID DescriptorBase::uuid() { return uuid_; }
