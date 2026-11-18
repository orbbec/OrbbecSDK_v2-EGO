#include "platform/windows/WinRtSupport.h"

#include <robuffer.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <vector>

namespace omnible { namespace ble { namespace windows {
namespace {

thread_local Clock::time_point g_deadline = Clock::time_point::max();

// ELEMENT_NOT_FOUND, ERROR_DEVICE_NOT_CONNECTED, ERROR_DEVICE_NOT_AVAILABLE and
// the WinRT "unexpected time" result the baseline maps to DEVICE_NOT_FOUND.
bool IsDeviceNotFound(HRESULT result) {
    const unsigned long value = static_cast<unsigned long>(result);
    return value == 0x80070490UL || value == 0x8007048FUL || value == 0x800710DFUL;
}

bool IsTimeout(HRESULT result) {
    return static_cast<unsigned long>(result) == 0x8000000EUL;
}

std::string Hex(std::uint64_t value, int width, char fill) {
    std::ostringstream stream;
    stream << std::hex << std::setw(width) << std::setfill(fill) << value;
    return stream.str();
}

}  // namespace

Clock::time_point& CurrentDeadline() { return g_deadline; }

void CheckDeadline() {
    if (Clock::now() >= g_deadline) throw BleError(ErrorCode::Timeout, "Windows BLE operation deadline expired.");
}

bool DeadlineExpired() { return Clock::now() >= g_deadline; }

Clock::time_point EffectiveDeadline(std::chrono::milliseconds fallback) {
    const Clock::time_point now = Clock::now();
    Clock::time_point limit = now + fallback;
    return g_deadline < limit ? g_deadline : limit;
}

DeadlineScope::DeadlineScope(Clock::time_point deadline) : previous_(g_deadline) {
    if (deadline < g_deadline) g_deadline = deadline;
}

DeadlineScope::~DeadlineScope() { g_deadline = previous_; }

CleanupDeadlineScope::CleanupDeadlineScope() : previous_(g_deadline) { g_deadline = Clock::time_point::max(); }

CleanupDeadlineScope::~CleanupDeadlineScope() { g_deadline = previous_; }

std::string HResultText(HRESULT result) {
    if (SUCCEEDED(result)) {
        if (result == S_OK) return "S_OK";
        if (result == S_FALSE) return "S_FALSE";
        char buffer[32] = {0};
        std::snprintf(buffer, sizeof(buffer), "0x%08lX", static_cast<unsigned long>(result));
        return buffer;
    }

    // FormatMessageW is the only supported way to turn an HRESULT into text
    // without pulling in the WinRT projection headers.
    LPWSTR message = nullptr;
    const DWORD length = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
        static_cast<DWORD>(result), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), reinterpret_cast<LPWSTR>(&message), 0,
        nullptr);
    std::string text;
    if (length != 0 && message) {
        int required = ::WideCharToMultiByte(CP_UTF8, 0, message, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
        if (required > 0) {
            text.resize(static_cast<std::size_t>(required));
            ::WideCharToMultiByte(CP_UTF8, 0, message, static_cast<int>(length), &text[0], required, nullptr, nullptr);
        }
        while (!text.empty() && (text[text.size() - 1] == '\r' || text[text.size() - 1] == '\n'))
            text.erase(text.size() - 1);
        ::LocalFree(message);
    }
    char prefix[32] = {0};
    std::snprintf(prefix, sizeof(prefix), "Error 0x%08lX: ", static_cast<unsigned long>(result));
    return std::string(prefix) + (text.empty() ? "unknown Windows Bluetooth error" : text);
}

void ThrowIfFailed(HRESULT result, const char* operation) {
    if (SUCCEEDED(result)) return;
    const std::string message = std::string("Windows BLE ") + operation + " failed. " + HResultText(result);
    if (IsDeviceNotFound(result)) throw BleError(ErrorCode::DeviceNotFound, message);
    if (IsTimeout(result)) throw BleError(ErrorCode::Timeout, message);
    if (result == static_cast<HRESULT>(0x80070005UL)) throw BleError(ErrorCode::NotSupported, message);
    throw BleError(ErrorCode::OperationFailed, message);
}

std::string ToUtf8(HSTRING value) {
    if (!value) return std::string();
    UINT32 length = 0;
    const wchar_t* raw = ::WindowsGetStringRawBuffer(value, &length);
    if (!raw || length == 0) return std::string();
    const int required = ::WideCharToMultiByte(CP_UTF8, 0, raw, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
    if (required <= 0) return std::string();
    std::string text(static_cast<std::size_t>(required), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, raw, static_cast<int>(length), &text[0], required, nullptr, nullptr);
    return text;
}

Microsoft::WRL::Wrappers::HString ToHString(const std::string& value) {
    Microsoft::WRL::Wrappers::HString result;
    if (value.empty()) return result;
    const int required = ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (required <= 0) return result;
    std::wstring wide(static_cast<std::size_t>(required), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), &wide[0], required);
    const HRESULT hr = result.Set(wide.c_str(), static_cast<unsigned int>(wide.size()));
    ThrowIfFailed(hr, "create HSTRING");
    return result;
}

GUID UuidToGuid(const std::string& uuid) {
    std::string clean;
    clean.reserve(uuid.size());
    for (std::size_t index = 0; index < uuid.size(); ++index) {
        if (uuid[index] != '-') clean.push_back(uuid[index]);
    }
    if (clean.size() != 32) throw BleError(ErrorCode::InvalidArgument, "Invalid UUID: " + uuid);

    GUID guid = {};
    guid.Data1 = static_cast<unsigned long>(std::strtoul(clean.substr(0, 8).c_str(), nullptr, 16));
    guid.Data2 = static_cast<unsigned short>(std::strtoul(clean.substr(8, 4).c_str(), nullptr, 16));
    guid.Data3 = static_cast<unsigned short>(std::strtoul(clean.substr(12, 4).c_str(), nullptr, 16));
    for (int index = 0; index < 8; ++index) {
        const std::string byte = clean.substr(16 + index * 2, 2);
        guid.Data4[index] = static_cast<unsigned char>(std::strtoul(byte.c_str(), nullptr, 16));
    }
    return guid;
}

std::string GuidToUuid(const GUID& guid) {
    std::ostringstream stream;
    stream << Hex(guid.Data1, 8, '0') << '-' << Hex(guid.Data2, 4, '0') << '-' << Hex(guid.Data3, 4, '0') << '-'
           << Hex(guid.Data4[0], 2, '0') << Hex(guid.Data4[1], 2, '0') << '-' << Hex(guid.Data4[2], 2, '0')
           << Hex(guid.Data4[3], 2, '0') << Hex(guid.Data4[4], 2, '0') << Hex(guid.Data4[5], 2, '0')
           << Hex(guid.Data4[6], 2, '0') << Hex(guid.Data4[7], 2, '0');
    return stream.str();
}

std::string AddressToString(std::uint64_t address) {
    // Same textual form as the baseline: uppercase-free, colon separated, and
    // ordered from the most significant byte so DeviceKey canonicalisation works.
    char buffer[18] = {0};
    const unsigned int high = static_cast<unsigned int>(address >> 40);
    const unsigned int b5 = static_cast<unsigned int>((address >> 32) & 0xFF);
    const unsigned int b4 = static_cast<unsigned int>((address >> 24) & 0xFF);
    const unsigned int b3 = static_cast<unsigned int>((address >> 16) & 0xFF);
    const unsigned int b2 = static_cast<unsigned int>((address >> 8) & 0xFF);
    const unsigned int b1 = static_cast<unsigned int>(address & 0xFF);
    std::snprintf(buffer, sizeof(buffer), "%02x:%02x:%02x:%02x:%02x:%02x", high & 0xFF, b5, b4, b3, b2, b1);
    return std::string(buffer);
}

bool TryParseAddress(const std::string& text, std::uint64_t* address) {
    if (!address) return false;
    // Exactly "xx:xx:xx:xx:xx:xx"; the C API only ever hands us this form.
    if (text.size() != 17) return false;
    std::uint64_t value = 0;
    for (int index = 0; index < 6; ++index) {
        const std::size_t offset = static_cast<std::size_t>(index) * 3;
        if (index != 5 && text[offset + 2] != ':') return false;
        unsigned int byte = 0;
        for (int digit = 0; digit < 2; ++digit) {
            const char character = text[offset + static_cast<std::size_t>(digit)];
            unsigned int nibble = 0;
            if (character >= '0' && character <= '9') nibble = static_cast<unsigned int>(character - '0');
            else if (character >= 'a' && character <= 'f') nibble = static_cast<unsigned int>(character - 'a' + 10);
            else if (character >= 'A' && character <= 'F') nibble = static_cast<unsigned int>(character - 'A' + 10);
            else return false;
            byte = (byte << 4) | nibble;
        }
        value = (value << 8) | byte;
    }
    *address = value;
    return true;
}

Bytes BufferToBytes(ABI::Windows::Storage::Streams::IBuffer* buffer) {
    Bytes bytes;
    if (!buffer) return bytes;
    UINT32 length = 0;
    if (FAILED(buffer->get_Length(&length)) || length == 0) return bytes;

    Microsoft::WRL::ComPtr<Windows::Storage::Streams::IBufferByteAccess> access;
    if (FAILED(buffer->QueryInterface(IID_PPV_ARGS(&access))) || !access) return bytes;
    byte* raw = nullptr;
    if (FAILED(access->Buffer(&raw)) || !raw) return bytes;
    bytes.assign(raw, raw + length);
    return bytes;
}

Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IBuffer> BytesToBuffer(const Bytes& data) {
    auto factory = ActivationFactory<ABI::Windows::Storage::Streams::IBufferFactory>(
        RuntimeClass_Windows_Storage_Streams_Buffer);
    Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IBuffer> buffer;
    const UINT32 capacity = data.empty() ? 1u : static_cast<UINT32>(data.size());
    HRESULT result = factory->Create(capacity, buffer.GetAddressOf());
    ThrowIfFailed(result, "create Windows buffer");
    if (!data.empty()) {
        Microsoft::WRL::ComPtr<Windows::Storage::Streams::IBufferByteAccess> access;
        result = buffer.As(&access);
        ThrowIfFailed(result, "access Windows buffer bytes");
        byte* raw = nullptr;
        result = access->Buffer(&raw);
        ThrowIfFailed(result, "get Windows buffer bytes");
        if (!raw) throw BleError(ErrorCode::OperationFailed, "Windows buffer returned no storage.");
        std::memcpy(raw, data.data(), data.size());
    }
    result = buffer->put_Length(static_cast<UINT32>(data.size()));
    ThrowIfFailed(result, "set Windows buffer length");
    return buffer;
}

} } }  // namespace omnible::ble::windows