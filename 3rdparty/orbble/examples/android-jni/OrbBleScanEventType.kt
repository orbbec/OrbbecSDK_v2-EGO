package com.orb.orbble

enum class OrbBleScanEventType(val nativeValue: Int) {
    FOUND(OrbBleNative.SCAN_EVENT_FOUND),
    UPDATED(OrbBleNative.SCAN_EVENT_UPDATED);

    companion object {
        fun fromNativeValue(value: Int): OrbBleScanEventType {
            return if (value == OrbBleNative.SCAN_EVENT_UPDATED) UPDATED else FOUND
        }
    }
}
