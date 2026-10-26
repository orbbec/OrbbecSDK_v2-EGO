package com.orb.orbble.bridge;

import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.os.ParcelUuid;

import java.util.Collections;
import java.util.List;
import android.util.Log;

public class ScanCallback extends android.bluetooth.le.ScanCallback {
    private static final String TAG = "OrbBle";

    public ScanCallback() {}

    public static void startScan(BluetoothLeScanner scanner, String serviceUuid, ScanCallback callback) {
        if (scanner == null) {
            throw new IllegalStateException("BluetoothLeScanner is unavailable.");
        }
        if (callback == null) {
            throw new IllegalArgumentException("ScanCallback is unavailable.");
        }

        if (serviceUuid == null || serviceUuid.isEmpty()) {
            startFastScan(scanner, Collections.emptyList(), callback);
            return;
        }

        try {
            ScanFilter filter = new ScanFilter.Builder()
                    .setServiceUuid(ParcelUuid.fromString(serviceUuid))
                    .build();
            startFastScan(scanner, Collections.singletonList(filter), callback);
        } catch (RuntimeException ex) {
            Log.w(TAG, "Filtered BLE scan failed, falling back to unfiltered scan.", ex);
            try {
                startFastScan(scanner, Collections.emptyList(), callback);
            } catch (RuntimeException fallbackEx) {
                Log.w(TAG, "Fast unfiltered BLE scan failed, falling back to the default scan API.", fallbackEx);
                scanner.startScan(callback);
            }
        }
    }

    private static void startFastScan(
            BluetoothLeScanner scanner,
            List<ScanFilter> filters,
            ScanCallback callback
    ) {
        ScanSettings settings = new ScanSettings.Builder()
                .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
                .setCallbackType(ScanSettings.CALLBACK_TYPE_ALL_MATCHES)
                .setMatchMode(ScanSettings.MATCH_MODE_AGGRESSIVE)
                .setNumOfMatches(ScanSettings.MATCH_NUM_MAX_ADVERTISEMENT)
                .setReportDelay(0L)
                .build();
        scanner.startScan(filters, settings, callback);
    }

    @Override
    public void onScanResult(int callbackType, ScanResult result) {
        super.onScanResult(callbackType, result);
        onScanResultCallback(callbackType, result);
    }

    @Override
    public void onBatchScanResults(List<ScanResult> results) {
        super.onBatchScanResults(results);
        onBatchScanResultsCallback(results);
    }

    @Override
    public void onScanFailed(int errorCode) {
        super.onScanFailed(errorCode);
        onScanFailedCallback(errorCode);
    }

    private native void onScanResultCallback(int callbackType, android.bluetooth.le.ScanResult result);

    private native void onScanFailedCallback(int errorCode);

    private native void onBatchScanResultsCallback(List<android.bluetooth.le.ScanResult> results);

}
