#pragma once

#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fstream>
#include <mutex>
#endif

namespace OmniBle { namespace Diagnostics {

// One append operation per line, shared by the demo and DLL. FILE_APPEND_DATA
// avoids the separate file-position/write race of multiple Windows CRT streams.
inline bool AppendLogLine(const std::string& path, const std::string& line) {
    const std::string record = line + '\n';
#if defined(_WIN32)
    HANDLE file = CreateFileA(path.c_str(), FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const bool ok = record.size() <= MAXDWORD &&
                    WriteFile(file, record.data(), static_cast<DWORD>(record.size()), &written, nullptr) &&
                    written == record.size();
    CloseHandle(file);
    return ok;
#else
    static std::mutex mutex;
    std::lock_guard<std::mutex> guard(mutex);
    std::ofstream file(path, std::ios::app | std::ios::binary);
    file.write(record.data(), static_cast<std::streamsize>(record.size()));
    file.flush();
    return file.good();
#endif
}

} }  // namespace OmniBle::Diagnostics
