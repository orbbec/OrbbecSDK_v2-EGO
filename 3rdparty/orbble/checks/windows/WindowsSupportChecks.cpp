// Offline tests for the Windows support layer: address/GUID conversion and the
// HRESULT-to-BleError mapping. They need no Bluetooth radio, so they run in CI.

#include "platform/BleError.h"
#include "platform/windows/WinRtSupport.h"

#include <iostream>
#include <stdexcept>
#include <string>

using namespace orb::ble;
using namespace orb::ble::windows;

namespace {

void Require(bool value, const char* description) {
    if (!value) throw std::runtime_error(description);
}

void ExpectCode(ErrorCode expected, HRESULT result) {
    try {
        ThrowIfFailed(result, "test");
    } catch (const BleError& error) {
        Require(error.code() == expected, "HRESULT mapped to the wrong BleError code");
        return;
    }
    throw std::runtime_error("ThrowIfFailed accepted a failing HRESULT");
}

void CheckAddressFormat() {
    std::uint64_t address = 0;
    Require(TryParseAddress("54:14:fd:25:7c:2b", &address), "A canonical lowercase address must parse");
    Require(address == 0x5414fd257c2bULL, "Parsed address value changed");
    Require(AddressToString(address) == "54:14:fd:25:7c:2b", "Address round trip changed");

    Require(TryParseAddress("54:14:FD:25:7C:2B", &address), "Uppercase hex must parse");
    Require(AddressToString(address) == "54:14:fd:25:7c:2b", "Formatting must be lowercase");

    // Rejections: the C API only ever hands over the canonical form, so anything
    // else must fail instead of silently producing a different device key.
    Require(!TryParseAddress("", &address), "Empty address must be rejected");
    Require(!TryParseAddress("54-14-fd-25-7c-2b", &address), "Dash separators must be rejected");
    Require(!TryParseAddress("54:14:fd:25:7c", &address), "Short address must be rejected");
    Require(!TryParseAddress("54:14:fd:25:7c:2b:00", &address), "Long address must be rejected");
    Require(!TryParseAddress("54:14:fd:25:7c:zz", &address), "Non-hex digits must be rejected");
    Require(!TryParseAddress("54:14:fd:25:7c:2b", nullptr), "Null output must be rejected");
}

void CheckGuidConversion() {
    const std::string text = "0000ffe0-0000-1000-8000-00805f9b34fb";
    const GUID guid = UuidToGuid(text);
    Require(guid.Data1 == 0x0000ffe0UL, "GUID Data1 conversion failed");
    Require(guid.Data2 == 0x0000, "GUID Data2 conversion failed");
    Require(guid.Data3 == 0x1000, "GUID Data3 conversion failed");
    Require(GuidToUuid(guid) == text, "GUID round trip changed");

    bool rejected = false;
    try {
        UuidToGuid("not-a-uuid");
    } catch (const BleError& error) {
        rejected = error.code() == ErrorCode::InvalidArgument;
    }
    Require(rejected, "A malformed UUID must raise INVALID_ARGUMENT");
}

void CheckErrorMapping() {
    ExpectCode(ErrorCode::DeviceNotFound, static_cast<HRESULT>(0x80070490UL));
    ExpectCode(ErrorCode::DeviceNotFound, static_cast<HRESULT>(0x8007048FUL));
    ExpectCode(ErrorCode::DeviceNotFound, static_cast<HRESULT>(0x800710DFUL));
    ExpectCode(ErrorCode::Timeout, static_cast<HRESULT>(0x8000000EUL));
    ExpectCode(ErrorCode::NotSupported, static_cast<HRESULT>(0x80070005UL));
    ExpectCode(ErrorCode::OperationFailed, static_cast<HRESULT>(0x80004005UL));

    // Success must be a no-op, including S_FALSE, which Windows uses for
    // "completed without a value" in a few GATT paths.
    ThrowIfFailed(S_OK, "test");
    ThrowIfFailed(S_FALSE, "test");
}

}  // namespace

int main() {
    try {
        CheckAddressFormat();
        CheckGuidConversion();
        CheckErrorMapping();
        std::cout << "Windows support checks passed: address, GUID, error mapping.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Windows support checks failed: " << error.what() << '\n';
        return 1;
    }
}