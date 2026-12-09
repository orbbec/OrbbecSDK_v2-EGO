// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "libobsensor/h/OmniBle.h"
#include <stddef.h>
#include <stdio.h>

/* C consumer compilation also verifies the public header's language boundary. */
int main(void) {
    OmniBleHandle handle = NULL;
    size_t size = 0;
    if (OMNIBLE_STATUS_TIMEOUT != 8 || OMNIBLE_STATUS_NOT_CONFIGURED != 11) return 1;
    if (OMNIBLE_SCAN_EVENT_FOUND != 0 || OMNIBLE_SCAN_EVENT_UPDATED != 1) return 2;
    if (sizeof(OmniBleDeviceInfo) != 324 || sizeof(OmniBleCharacteristicInfo) != 85) return 3;
    if (offsetof(OmniBleDeviceInfo, device_address) != 256 || offsetof(OmniBleDeviceInfo, rssi) != 320) return 4;
    if (omnible_create(NULL) != OMNIBLE_STATUS_INVALID_ARGUMENT) return 5;
    if (omnible_create(&handle) != OMNIBLE_STATUS_OK || handle == NULL) return 6;
    if (omnible_get_last_error(handle, NULL, 0, &size) != OMNIBLE_STATUS_OK || size != 1) return 7;
    if (omnible_read(NULL, NULL, NULL, NULL, NULL) != OMNIBLE_STATUS_INVALID_ARGUMENT) return 8;
    omnible_destroy(handle);
    omnible_destroy(NULL);
    omnible_destroy_scan_snapshot(NULL);
    omnible_free_memory(NULL);
    puts("C ABI consumer checks passed.");
    return 0;
}
