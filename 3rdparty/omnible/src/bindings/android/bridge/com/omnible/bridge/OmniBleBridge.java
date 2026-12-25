package com.omnible.bridge;

import android.annotation.SuppressLint;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanRecord;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Context;
import android.os.Build;

import java.util.HashMap;
import java.util.Map;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Owns every Android BLE call for the native backend.
 *
 * The native side mints a request token per call. Each callback echoes that
 * token so replies from concurrent operations on different peripherals never
 * cross. Payloads are pipe-delimited; the first field is always the GATT status
 * unless the action says otherwise.
 */
@SuppressLint("MissingPermission")
public final class OmniBleBridge {
    public static final String ACTION_FOUND = "found";
    public static final String ACTION_UPDATED = "updated";
    public static final String ACTION_STOPPED = "stopped";
    public static final String ACTION_CONNECTED = "connected";
    public static final String ACTION_DISCONNECTED = "disconnected";
    public static final String ACTION_SERVICES = "services";
    public static final String ACTION_WRITE = "write";
    public static final String ACTION_MTU = "mtu";
    public static final String ACTION_ERROR = "error";

    // Android's BluetoothGatt allows one outstanding operation per link: every
    // entry point returns false while the previous one is still in flight. The
    // descriptor write inside subscribe() and the MTU negotiation therefore have
    // to be waited out here, otherwise the write a caller issues immediately
    // afterwards is rejected locally and the link looks broken.
    private static final long OPERATION_TIMEOUT_MS = 3000;

    public static final int ERROR_INVALID_ARGUMENT = 1;
    public static final int ERROR_UNAVAILABLE = 2;
    public static final int ERROR_BUSY = 3;
    public static final int ERROR_TIMEOUT = 4;
    public static final int ERROR_NOT_CONNECTED = 5;
    public static final int ERROR_FAILED = 6;

    private static final UUID CCCD_UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");

    // AD type 0x01 flag bits, used as the pre-API-26 connectable signal.
    private static final int FLAG_LE_LIMITED_DISCOVERABLE = 0x01;
    private static final int FLAG_LE_GENERAL_DISCOVERABLE = 0x02;

    private final Context context;
    private final BluetoothManager manager;
    private final BluetoothAdapter adapter;
    private final Map<String, GattSession> sessions = new ConcurrentHashMap<String, GattSession>();
    private final Set<String> seenAddresses = java.util.Collections.newSetFromMap(
            new ConcurrentHashMap<String, Boolean>());
    private volatile ScanCallback scannerCallback;

    public OmniBleBridge(Context context) {
        this.context = context.getApplicationContext();
        this.manager = (BluetoothManager) this.context.getSystemService(Context.BLUETOOTH_SERVICE);
        this.adapter = manager != null ? manager.getAdapter() : null;
    }

    public boolean isAvailable() {
        try {
            return adapter != null && adapter.isEnabled();
        } catch (SecurityException permissionMissing) {
            return false;
        }
    }

    public synchronized int startScan(final long token) {
        if (!isAvailable() || adapter.getBluetoothLeScanner() == null) return ERROR_UNAVAILABLE;
        if (scannerCallback != null) return ERROR_BUSY;
        seenAddresses.clear();
        scannerCallback = new ScanCallback() {
            @Override
            public void onScanResult(int callbackType, ScanResult result) {
                reportScan(token, result);
            }

            @Override
            public void onBatchScanResults(java.util.List<ScanResult> results) {
                for (ScanResult result : results) {
                    reportScan(token, result);
                }
            }

            @Override
            public void onScanFailed(int errorCode) {
                scannerCallback = null;
                nativeEvent(token, ACTION_ERROR, Integer.toString(errorCode));
            }
        };
        ScanSettings settings = new ScanSettings.Builder()
                .setCallbackType(ScanSettings.CALLBACK_TYPE_ALL_MATCHES)
                .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
                .build();
        try {
            adapter.getBluetoothLeScanner().startScan(null, settings, scannerCallback);
        } catch (RuntimeException failure) {
            scannerCallback = null;
            return ERROR_UNAVAILABLE;
        }
        return 0;
    }

    public synchronized void stopScan(final long token) {
        final ScanCallback callback = scannerCallback;
        scannerCallback = null;
        try {
            if (callback != null && adapter != null && adapter.getBluetoothLeScanner() != null) {
                adapter.getBluetoothLeScanner().stopScan(callback);
            }
        } catch (RuntimeException ignored) {
            // The Java scan already ended or permissions changed; the native
            // side still needs the stopped event so StopScan does not wait.
        }
        nativeEvent(token, ACTION_STOPPED, "");
    }

    public synchronized int connect(final long token, final String address, final boolean autoConnect) {
        if (adapter == null) return ERROR_UNAVAILABLE;
        BluetoothDevice device;
        try {
            device = adapter.getRemoteDevice(address);
        } catch (IllegalArgumentException invalidAddress) {
            return ERROR_INVALID_ARGUMENT;
        }
        if (device == null) return ERROR_INVALID_ARGUMENT;
        GattSession session = new GattSession(token, address);
        final GattSession previous = sessions.put(address, session);
        if (previous != null && previous.gatt != null) {
            try {
                previous.gatt.disconnect();
                previous.gatt.close();
            } catch (RuntimeException ignored) {
            }
        }
        try {
            session.gatt = Build.VERSION.SDK_INT >= Build.VERSION_CODES.M
                    ? device.connectGatt(context, autoConnect, session.callbackHandler, BluetoothDevice.TRANSPORT_LE)
                    : device.connectGatt(context, autoConnect, session.callbackHandler);
        } catch (RuntimeException failure) {
            sessions.remove(address, session);
            return ERROR_UNAVAILABLE;
        }
        if (session.gatt == null) {
            sessions.remove(address, session);
        }
        return session.gatt != null ? 0 : ERROR_FAILED;
    }

    public synchronized void disconnect(final String address) {
        GattSession session = sessions.remove(address);
        if (session == null || session.gatt == null) return;
        try {
            session.gatt.disconnect();
            session.gatt.close();
        } catch (RuntimeException ignored) {
        }
    }

    // Asks the stack for a high-priority (low-latency) connection so a Wi-Fi
    // provisioning exchange is not slowed by the default balanced interval. The
    // vendor backend issues the same request after a successful connect and
    // treats a refusal as non-fatal, so this returns a status the caller can log
    // without failing the connection.
    public synchronized int requestConnectionPriority(final String address, final int priority) {
        GattSession session = sessions.get(address);
        if (session == null || session.gatt == null) return ERROR_NOT_CONNECTED;
        try {
            if (session.gatt.requestConnectionPriority(priority)) return 0;
            return ERROR_FAILED;
        } catch (RuntimeException failure) {
            return ERROR_UNAVAILABLE;
        }
    }

    public synchronized void discoverServices(final long token, final String address) {
        GattSession session = sessions.get(address);
        if (session == null || session.gatt == null) {
            nativeEvent(token, ACTION_ERROR, "not connected");
            return;
        }
        session.pendingToken = token;
        try {
            if (!session.gatt.discoverServices()) {
                nativeEvent(token, ACTION_ERROR, "service discovery could not start");
            }
        } catch (RuntimeException failure) {
            nativeEvent(token, ACTION_ERROR, "service discovery failed");
        }
    }

    public synchronized int read(final long token, final String address, final UUID service, final UUID characteristic) {
        GattSession session = sessions.get(address);
        BluetoothGattCharacteristic target = find(session, service, characteristic);
        if (target == null || !hasProperty(target, BluetoothGattCharacteristic.PROPERTY_READ)) {
            return ERROR_NOT_CONNECTED;
        }
        session.pendingToken = token;
        try {
            if (session.gatt.readCharacteristic(target)) return 0;
            session.pendingToken = 0;
            return ERROR_FAILED;
        } catch (RuntimeException failure) {
            session.pendingToken = 0;
            return ERROR_UNAVAILABLE;
        }
    }

    public synchronized int write(final long token, final String address, final UUID service, final UUID characteristic,
                                  final byte[] data, final boolean withResponse) {
        GattSession session = sessions.get(address);
        BluetoothGattCharacteristic target = find(session, service, characteristic);
        if (target == null) return ERROR_NOT_CONNECTED;
        session.pendingToken = token;
        target.setWriteType(withResponse ? BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                                         : BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE);
        target.setValue(data);
        try {
            if (session.gatt.writeCharacteristic(target)) return 0;
            session.pendingToken = 0;
            return ERROR_FAILED;
        } catch (RuntimeException failure) {
            session.pendingToken = 0;
            return ERROR_UNAVAILABLE;
        }
    }

    // Returns only once the CCCD write has completed. A caller that writes a
    // command right after subscribing is guaranteed an idle link, which is what
    // the Wi-Fi scan and Wi-Fi provisioning flows both need.
    public synchronized int subscribe(final long token, final String address, final UUID service,
                                      final UUID characteristic, final boolean indicate) {
        GattSession session = sessions.get(address);
        boolean operationStarted = false;
        try {
            BluetoothGattCharacteristic target = find(session, service, characteristic);
            if (target == null) return ERROR_NOT_CONNECTED;
            BluetoothGattDescriptor cccd = target.getDescriptor(CCCD_UUID);
            if (cccd == null) return ERROR_FAILED;
            byte[] value = indicate ? BluetoothGattDescriptor.ENABLE_INDICATION_VALUE
                                    : BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE;
            if (!session.gatt.setCharacteristicNotification(target, true)) return ERROR_FAILED;
            session.beginOperation();
            operationStarted = true;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                if (session.gatt.writeDescriptor(cccd, value) != BluetoothGatt.GATT_SUCCESS) {
                    session.cancelOperation();
                    return ERROR_FAILED;
                }
            } else {
                cccd.setValue(value);
                if (!session.gatt.writeDescriptor(cccd)) {
                    session.cancelOperation();
                    return ERROR_FAILED;
                }
            }
            return session.awaitOperation();
        } catch (RuntimeException failure) {
            if (operationStarted) session.cancelOperation();
            return ERROR_UNAVAILABLE;
        }
    }

    // Returns only once onMtuChanged has fired. Requesting an MTU does not raise
    // the link's ceiling until the controller confirms it, so a caller that
    // reads GetMtu right after this must observe the negotiated value rather
    // than a stale default.
    public synchronized int requestMtu(final long token, final String address, final int mtu) {
        GattSession session = sessions.get(address);
        if (session == null || session.gatt == null) return ERROR_NOT_CONNECTED;
        // The completion callback echoes this token back to the native layer.
        // Leaving it at whatever the previous operation published delivers the
        // negotiated MTU to a request that has already been answered, and the
        // caller sees a timeout even though the exchange succeeded.
        boolean operationStarted = false;
        try {
            session.pendingToken = token;
            session.beginOperation();
            operationStarted = true;
            if (!session.gatt.requestMtu(mtu)) {
                session.cancelOperation();
                session.pendingToken = 0;
                return ERROR_FAILED;
            }
            int result = session.awaitOperation();
            session.pendingToken = 0;
            return result;
        } catch (RuntimeException failure) {
            if (operationStarted) session.cancelOperation();
            session.pendingToken = 0;
            return ERROR_UNAVAILABLE;
        }
    }

    public synchronized void unsubscribe(final String address, final UUID service, final UUID characteristic) {
        GattSession session = sessions.get(address);
        boolean operationStarted = false;
        try {
            BluetoothGattCharacteristic target = find(session, service, characteristic);
            if (session == null || session.gatt == null || target == null) return;
            session.gatt.setCharacteristicNotification(target, false);
            BluetoothGattDescriptor cccd = target.getDescriptor(CCCD_UUID);
            if (cccd == null) return;
            // Disabling the CCCD is an operation like any other: returning before it
            // completes would leave the link busy for whoever runs next.
            session.beginOperation();
            operationStarted = true;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                if (session.gatt.writeDescriptor(cccd, BluetoothGattDescriptor.DISABLE_NOTIFICATION_VALUE)
                        != BluetoothGatt.GATT_SUCCESS) {
                    session.cancelOperation();
                    return;
                }
            } else {
                cccd.setValue(BluetoothGattDescriptor.DISABLE_NOTIFICATION_VALUE);
                if (!session.gatt.writeDescriptor(cccd)) {
                    session.cancelOperation();
                    return;
                }
            }
            session.awaitOperation();
        } catch (RuntimeException failure) {
            if (operationStarted) session.cancelOperation();
        }
    }

    private static BluetoothGattCharacteristic find(GattSession session, UUID service, UUID characteristic) {
        if (session == null || session.gatt == null || service == null || characteristic == null) return null;
        BluetoothGattService parent = session.gatt.getService(service);
        return parent != null ? parent.getCharacteristic(characteristic) : null;
    }

    private static boolean hasProperty(BluetoothGattCharacteristic characteristic, int flag) {
        return (characteristic.getProperties() & flag) != 0;
    }

    private void reportScan(long token, ScanResult result) {
        BluetoothDevice device = result.getDevice();
        String address = device != null ? device.getAddress() : "";
        if (address == null || address.isEmpty()) return;
        String name = device != null ? device.getName() : null;
        if (result.getScanRecord() != null && result.getScanRecord().getDeviceName() != null) {
            name = result.getScanRecord().getDeviceName();
        }
        // Field layout is the native side's contract: address|name|rssi|connectable.
        // "New versus updated" travels in the action name, not in this payload.
        // The set is what makes that distinction reliable: ALL_MATCHES reports a
        // callbackType that never means "first sighting", so the address history
        // is tracked here instead of trusting the callback type.
        final boolean isNew = seenAddresses.add(address);
        StringBuilder payload = new StringBuilder();
        payload.append(address).append('|').append(name == null ? "" : name).append('|')
               .append(result.getRssi()).append('|').append(isConnectable(result) ? '1' : '0');
        nativeEvent(token, isNew ? ACTION_FOUND : ACTION_UPDATED, payload.toString());
    }

    /**
     * ScanResult.isConnectable() only exists from API 26. Below that the
     * advertisement flags are the only signal available: a peripheral that sets
     * either discoverable-mode bit is advertising itself as connectable.
     */
    private static boolean isConnectable(ScanResult result) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            return result.isConnectable();
        }
        ScanRecord record = result.getScanRecord();
        if (record == null) return false;
        final int flags = record.getAdvertiseFlags();
        return (flags & (FLAG_LE_LIMITED_DISCOVERABLE | FLAG_LE_GENERAL_DISCOVERABLE)) != 0;
    }

    private static String servicesPayload(BluetoothGatt gatt) {
        StringBuilder payload = new StringBuilder();
        if (gatt != null) {
            for (BluetoothGattService service : gatt.getServices()) {
                for (BluetoothGattCharacteristic characteristic : service.getCharacteristics()) {
                    payload.append(service.getUuid().toString()).append('|')
                           .append(characteristic.getUuid().toString()).append('|')
                           .append(characteristic.getProperties()).append('\n');
                }
            }
        }
        return payload.toString();
    }

    private final class GattSession {
        final long token;
        final String address;
        volatile long pendingToken;
        volatile BluetoothGatt gatt;

        private final Object operationLock = new Object();
        private boolean operationDone;
        private int operationStatus;

        // Arms the latch before the operation is issued, so the completion
        // callback cannot fire into a latch that is not watching yet.
        void beginOperation() {
            synchronized (operationLock) {
                operationDone = false;
                operationStatus = BluetoothGatt.GATT_FAILURE;
            }
        }

        void cancelOperation() {
            synchronized (operationLock) {
                operationDone = true;
                operationStatus = BluetoothGatt.GATT_FAILURE;
            }
        }

        private void finishOperation(int status) {
            synchronized (operationLock) {
                operationDone = true;
                operationStatus = status;
                operationLock.notifyAll();
            }
        }

        int awaitOperation() {
            final long deadline = System.currentTimeMillis() + OPERATION_TIMEOUT_MS;
            synchronized (operationLock) {
                while (!operationDone) {
                    final long remaining = deadline - System.currentTimeMillis();
                    if (remaining <= 0) return ERROR_TIMEOUT;
                    try {
                        operationLock.wait(remaining);
                    } catch (InterruptedException interrupted) {
                        Thread.currentThread().interrupt();
                        return ERROR_FAILED;
                    }
                }
                return operationStatus == BluetoothGatt.GATT_SUCCESS ? 0 : ERROR_FAILED;
            }
        }

        final BluetoothGattCallback callbackHandler = new BluetoothGattCallback() {
            @Override
            public void onConnectionStateChange(BluetoothGatt gatt, int status, int newState) {
                GattSession.this.gatt = gatt;
                if (newState == BluetoothProfile.STATE_CONNECTED) {
                    nativeEvent(token, ACTION_CONNECTED, status + "|" + address);
                } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                    sessions.remove(address);
                    nativeEvent(token, ACTION_DISCONNECTED, status + "|" + address);
                    try {
                        gatt.close();
                    } catch (RuntimeException ignored) {
                    }
                }
            }

            @Override
            public void onServicesDiscovered(BluetoothGatt gatt, int status) {
                nativeEvent(pendingToken, ACTION_SERVICES, status + "|" + servicesPayload(gatt));
            }

            @Override
            public void onCharacteristicRead(BluetoothGatt gatt, BluetoothGattCharacteristic characteristic, int status) {
                byte[] value = characteristic != null ? characteristic.getValue() : null;
                nativeRead(pendingToken, status, value);
            }

            @Override
            public void onCharacteristicWrite(BluetoothGatt gatt, BluetoothGattCharacteristic characteristic, int status) {
                final String uuid = characteristic != null ? characteristic.getUuid().toString() : "";
                nativeEvent(pendingToken, ACTION_WRITE, status + "|" + uuid);
            }

            @Override
            public void onDescriptorWrite(BluetoothGatt gatt, BluetoothGattDescriptor descriptor, int status) {
                GattSession.this.finishOperation(status);
            }

            @Override
            public void onMtuChanged(BluetoothGatt gatt, int mtu, int status) {
                // The MTU arrives with the completion status, so it is reported
                // here rather than being read back out of the BluetoothGatt.
                nativeEvent(pendingToken, ACTION_MTU, status + "|" + mtu);
                GattSession.this.finishOperation(status);
            }

            @Override
            public void onCharacteristicChanged(BluetoothGatt gatt, BluetoothGattCharacteristic characteristic) {
                byte[] value = characteristic != null ? characteristic.getValue() : null;
                if (value != null) {
                    nativeNotify(token, address, characteristic.getUuid().toString(), value);
                }
            }
        };

        GattSession(long token, String address) {
            this.token = token;
            this.address = address;
        }
    }

    private static native void nativeEvent(long token, String action, String payload);
    private static native void nativeRead(long token, int status, byte[] value);
    private static native void nativeNotify(long token, String address, String characteristic, byte[] value);
}
