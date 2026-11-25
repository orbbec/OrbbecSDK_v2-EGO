// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include <libobsensor/hpp/OmniBle.hpp>

#include <string>
#include <type_traits>
#include <utility>

static_assert(!std::is_copy_constructible<ob::ble::Session>::value, "Session must own its handle");
static_assert(std::is_nothrow_move_constructible<ob::ble::Session>::value, "Session must be movable");
static_assert(!std::is_copy_constructible<ob::ble::ScanSnapshot>::value, "ScanSnapshot must own its handle");
static_assert(std::is_nothrow_move_constructible<ob::ble::ScanSnapshot>::value, "ScanSnapshot must be movable");

int main() {
    ob::ble::Session session;
    if(!session.nativeHandle()) {
        return 1;
    }

    ob::ble::Session moved(std::move(session));
    if(session.nativeHandle() || !moved.nativeHandle()) {
        return 2;
    }

    ob::ble::Session destination;
    destination = std::move(moved);
    if(moved.nativeHandle() || !destination.nativeHandle()) {
        return 3;
    }

    try {
        destination.connectByName("");
        return 4;
    }
    catch(const ob::ble::Error &error) {
        if(error.status() != OMNIBLE_STATUS_INVALID_ARGUMENT ||
           std::string(error.what()).find("device name") == std::string::npos) {
            return 5;
        }
    }

    if(destination.lastError().find("device name") == std::string::npos) {
        return 6;
    }
    return 0;
}
