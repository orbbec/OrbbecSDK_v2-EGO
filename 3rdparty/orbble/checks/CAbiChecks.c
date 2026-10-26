#include "OrbBle/orbble.h"
#include <stddef.h>
#include <stdio.h>

/* C consumer compilation also verifies the public header's language boundary. */
int main(void) {
    OrbBleHandle handle = NULL;
    size_t size = 0;
    if (ORBBLE_STATUS_TIMEOUT != 8 || ORBBLE_STATUS_NOT_CONFIGURED != 11) return 1;
    if (ORBBLE_SCAN_EVENT_FOUND != 0 || ORBBLE_SCAN_EVENT_UPDATED != 1) return 2;
    if (sizeof(OrbBleDeviceInfo) != 324 || sizeof(OrbBleCharacteristicInfo) != 85) return 3;
    if (offsetof(OrbBleDeviceInfo, device_address) != 256 || offsetof(OrbBleDeviceInfo, rssi) != 320) return 4;
    if (OrbBle_Create(NULL) != ORBBLE_STATUS_INVALID_ARGUMENT) return 5;
    if (OrbBle_Create(&handle) != ORBBLE_STATUS_OK || handle == NULL) return 6;
    if (OrbBle_GetLastError(handle, NULL, 0, &size) != ORBBLE_STATUS_OK || size != 1) return 7;
    if (OrbBle_Read(NULL, NULL, NULL, NULL, NULL) != ORBBLE_STATUS_INVALID_ARGUMENT) return 8;
    OrbBle_Destroy(handle);
    OrbBle_Destroy(NULL);
    OrbBle_DestroyScanSnapshot(NULL);
    OrbBle_FreeMemory(NULL);
    puts("C ABI consumer checks passed.");
    return 0;
}
