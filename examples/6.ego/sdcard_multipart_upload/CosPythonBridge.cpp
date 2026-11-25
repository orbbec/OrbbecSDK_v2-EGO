// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "CosPythonBridge.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <crt_externs.h>
#else
extern char **environ;
#endif
#endif

namespace cos_bridge {
namespace {

const char kHelperName[] = "cos_multipart_helper.py";

std::string makeExchangePath() {
#ifdef _WIN32
    char directory[MAX_PATH];
    char path[MAX_PATH];
    const auto size = GetTempPathA(MAX_PATH, directory);
    if(size == 0 || size >= MAX_PATH || !GetTempFileNameA(directory, "ob", 0, path)) {
        throw std::runtime_error("Cannot create COS exchange file");
    }
    return path;
#else
    const auto *temp = std::getenv("TMPDIR");
    std::string path = std::string(temp && *temp ? temp : "/tmp") + "/ob-cos-XXXXXX";
    const auto fd = mkstemp(&path[0]);
    if(fd == -1) {
        throw std::runtime_error("Cannot create COS exchange file");
    }
    close(fd);
    return path;
#endif
}

std::string executablePath() {
    std::string path(4096, '\0');
#ifdef _WIN32
    const auto length = GetModuleFileNameA(nullptr, &path[0], static_cast<DWORD>(path.size()));
    if(length == 0 || length >= path.size()) {
        return {};
    }
    path.resize(length);
#elif defined(__APPLE__)
    auto length = static_cast<uint32_t>(path.size());
    if(_NSGetExecutablePath(&path[0], &length) != 0) {
        path.resize(length);
        if(_NSGetExecutablePath(&path[0], &length) != 0) {
            return {};
        }
    }
    path.resize(path.find('\0'));
#else
    const auto length = readlink("/proc/self/exe", &path[0], path.size());
    if(length <= 0 || static_cast<size_t>(length) >= path.size()) {
        return {};
    }
    path.resize(static_cast<size_t>(length));
#endif
    return path;
}

std::string helperPath() {
    const auto executable = executablePath();
    const auto separator = executable.find_last_of(
#ifdef _WIN32
        "/\\"
#else
        "/"
#endif
    );
    if(separator != std::string::npos) {
        const auto adjacent = executable.substr(0, separator + 1) + kHelperName;
        if(std::ifstream(adjacent)) {
            return adjacent;
        }
    }
    const std::string source = OB_COS_HELPER_SOURCE_DIR "/" + std::string(kHelperName);
    if(std::ifstream(source)) {
        return source;
    }
    throw std::runtime_error("Place cos_multipart_helper.py next to the sample executable");
}

#ifdef _WIN32
std::string quoteArgument(const std::string &argument) {
    std::string quoted = "\"";
    size_t backslashes = 0;
    for(const auto character : argument) {
        if(character == '\\') {
            ++backslashes;
            continue;
        }
        quoted.append(character == '"' ? 2 * backslashes + 1 : backslashes, '\\');
        quoted.push_back(character);
        backslashes = 0;
    }
    quoted.append(2 * backslashes, '\\');
    quoted.push_back('"');
    return quoted;
}
#endif

bool runProcess(std::vector<std::string> &arguments) {
    const auto startError = "Cannot start Python. Install Python 3 or set ORBBEC_COS_PYTHON to its executable path";
#ifdef _WIN32
    std::string command;
    for(const auto &argument : arguments) {
        if(!command.empty()) {
            command.push_back(' ');
        }
        command += quoteArgument(argument);
    }
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if(!CreateProcessA(nullptr, &command[0], nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
        throw std::runtime_error(startError);
    }
    CloseHandle(process.hThread);
    DWORD exitCode = 1;
    const auto waited = WaitForSingleObject(process.hProcess, INFINITE);
    const auto exited = waited == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hProcess);
    return exited && exitCode == 0;
#else
    std::vector<char *> argv;
    for(auto &argument : arguments) {
        argv.push_back(&argument[0]);
    }
    argv.push_back(nullptr);
    pid_t child;
#ifdef __APPLE__
    auto **environment = *_NSGetEnviron();
#else
    auto **environment = environ;
#endif
    if(posix_spawnp(&child, argv[0], nullptr, nullptr, argv.data(), environment) != 0) {
        throw std::runtime_error(startError);
    }
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while(waited == -1 && errno == EINTR);
    return waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

}  // namespace

ExchangeFile::ExchangeFile(const std::vector<std::string> &lines) : path_(makeExchangePath()) {
    try {
        std::ofstream stream(path_, std::ios::binary);
        for(const auto &line : lines) {
            if(line.empty() || line.find_first_of("\r\n") != std::string::npos || line.find('\0') != std::string::npos) {
                throw std::runtime_error("Invalid COS exchange value");
            }
            stream << line << '\n';
        }
        stream.close();
        if(!stream) {
            throw std::runtime_error("Cannot write COS exchange file");
        }
    }
    catch(...) {
        std::remove(path_.c_str());
        throw;
    }
}

ExchangeFile::~ExchangeFile() {
    std::remove(path_.c_str());
}

std::string toUtf8(const std::string &text) {
#ifdef _WIN32
    const auto sourceLength = static_cast<int>(text.size());
    const auto wideLength = MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, text.data(), sourceLength, nullptr, 0);
    if(wideLength == 0) {
        throw std::runtime_error("Invalid Windows text encoding for the COS object key");
    }
    std::wstring wide(wideLength, L'\0');
    MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, text.data(), sourceLength, &wide[0], wideLength);
    const auto utf8Length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLength, nullptr, 0, nullptr, nullptr);
    if(utf8Length == 0) {
        throw std::runtime_error("Cannot encode the COS object key as UTF-8");
    }
    std::string utf8(utf8Length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLength, &utf8[0], utf8Length, nullptr, nullptr);
    return utf8;
#else
    return text;
#endif
}

void run(const std::string &operation, const std::string &sessionFile, const std::string &exchangePath) {
#ifdef _WIN32
    const char *defaultPython = "python";
#else
    const char *defaultPython = "python3";
#endif
    const auto *python = std::getenv("ORBBEC_COS_PYTHON");
    std::vector<std::string> arguments{ python && *python ? python : defaultPython, helperPath(), operation, sessionFile };
    if(!exchangePath.empty()) {
        arguments.push_back(exchangePath);
    }
    if(!runProcess(arguments)) {
        throw std::runtime_error("COS Python helper failed. See the message above");
    }
}

}  // namespace cos_bridge
