package com.orb.orbble

import android.Manifest
import android.app.Activity
import android.content.Context
import android.content.pm.PackageManager
import android.location.LocationManager
import android.os.Build

data class OrbBlePermissionState(
    val granted: Boolean,
    val missingPermissions: List<String>,
    val locationServiceRequired: Boolean,
    val locationServiceEnabled: Boolean
) {
    val canScan: Boolean
        get() = granted && (!locationServiceRequired || locationServiceEnabled)
}

object OrbBlePermissions {
    fun requiredRuntimePermissions(): Array<String> {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(
                Manifest.permission.BLUETOOTH_CONNECT,
                Manifest.permission.BLUETOOTH_SCAN
            )
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }
    }

    fun missingRuntimePermissions(context: Context): List<String> {
        return requiredRuntimePermissions().filter { permission ->
            context.checkSelfPermission(permission) != PackageManager.PERMISSION_GRANTED
        }
    }

    fun hasRequiredPermissions(context: Context): Boolean {
        return missingRuntimePermissions(context).isEmpty()
    }

    fun evaluateScanAvailability(context: Context): OrbBlePermissionState {
        val missingPermissions = missingRuntimePermissions(context)
        val locationServiceRequired = Build.VERSION.SDK_INT <= Build.VERSION_CODES.R
        val locationServiceEnabled = !locationServiceRequired || isLocationServiceEnabled(context)
        return OrbBlePermissionState(
            granted = missingPermissions.isEmpty(),
            missingPermissions = missingPermissions,
            locationServiceRequired = locationServiceRequired,
            locationServiceEnabled = locationServiceEnabled
        )
    }

    fun requestPermissions(activity: Activity, requestCode: Int) {
        activity.requestPermissions(requiredRuntimePermissions(), requestCode)
    }

    private fun isLocationServiceEnabled(context: Context): Boolean {
        val locationManager =
            context.getSystemService(Context.LOCATION_SERVICE) as? LocationManager ?: return false

        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            locationManager.isLocationEnabled
        } else {
            locationManager.isProviderEnabled(LocationManager.GPS_PROVIDER) ||
                locationManager.isProviderEnabled(LocationManager.NETWORK_PROVIDER)
        }
    }
}
