#pragma once

#include "BluetoothGattService.h"
#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

#include <cstdint>
#include <vector>

namespace OrbBle {
namespace Android {

class BluetoothGatt {
  public:

    static constexpr int CONNECTION_PRIORITY_BALANCED = 0;
    static constexpr int CONNECTION_PRIORITY_HIGH = 1;
    static constexpr int CONNECTION_PRIORITY_LOW_POWER = 2;
    static constexpr int CONNECTION_PRIORITY_DCK = 3;

    BluetoothGatt();
    BluetoothGatt(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    void close();
    bool connect();
    void disconnect();
    bool discoverServices();
    std::vector<BluetoothGattService> getServices();

    // void abortReliableWrite(BluetoothDevice mDevice);
    // void abortReliableWrite();
    // bool beginReliableWrite();
    // bool executeReliableWrite();
    // std::list<BluetoothDevice> getConnectedDevices();
    // int getConnectionState(BluetoothDevice device);
    // BluetoothDevice getDevice();
    // std::list<BluetoothDevice> getDevicesMatchingConnectionStates(std::vector<int>& states);
    // BluetoothGattService getService(UUID uuid);
    // std::list<BluetoothGattService> getServices();
    bool readCharacteristic(BluetoothGattCharacteristic characteristic);
    bool readDescriptor(BluetoothGattDescriptor descriptor);
    // void readPhy();
    // bool readRemoteRssi();
    bool requestConnectionPriority(int connectionPriority);
    bool requestMtu(int mtu);
    bool setCharacteristicNotification(BluetoothGattCharacteristic characteristic, bool enable);
    // void setPreferredPhy(int txPhy, int rxPhy, int phyOptions);
    bool writeCharacteristic(BluetoothGattCharacteristic characteristic);
    int writeCharacteristic(BluetoothGattCharacteristic characteristic, const std::vector<uint8_t>& value, int writeType);
    bool writeDescriptor(BluetoothGattDescriptor descriptor);
    int writeDescriptor(BluetoothGattDescriptor descriptor, const std::vector<uint8_t>& value);

    OrbJNI::Object<OrbJNI::GlobalRef, jobject> getObject() const { return _obj; }

  private:
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_close;
    static jmethodID _method_connect;
    static jmethodID _method_disconnect;
    static jmethodID _method_discoverServices;
    static jmethodID _method_getServices;
    static jmethodID _method_readCharacteristic;
    static jmethodID _method_readDescriptor;
    static jmethodID _method_setCharacteristicNotification;
    static jmethodID _method_writeCharacteristic;
    static jmethodID _method_writeDescriptor;
    static jmethodID _method_requestConnectionPriority;
    static jmethodID _method_requestMtu;
    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<BluetoothGatt> registrar;
};

}  // namespace Android
}  // namespace OrbBle
