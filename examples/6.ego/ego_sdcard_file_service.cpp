// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

// EGO SD-card file service sample.
//
// Demonstrates the SD-card file service APIs via ob::DataAcquisitionDevice:
//   getSdcardFileInfo   – query whether a path exists and its metadata
//   getSdcardFileList   – list a directory (flat or recursive)
//   downloadSdcardFile  – download to local file, or push to a remote HTTP/HTTPS URL
//   deleteSdcardFile    – delete a file or directory
//
// Connect via USB or network (select at startup). USB requires firmware 1.2.6+
// and supports all operations except download-to-local.
//
// Key map (triggered from the console):
//   1  – List SD card root (non-recursive)
//   2  – Stat a path (prints exists/type/size; non-existent path prints exists=false, no error)
//   3  – List a specific directory non-recursively, including recording duration when available
//   4  – List a path recursively, including recording duration when available
//   5  – Download a single file to local working directory
//   6  – Resume download: download same file again, SDK resumes from existing local bytes
//   7  – Download a directory: list files then download each one (app-level loop)
//   8  – HTTPS upload test: push file to Tencent COS (auto-generates COS V5 presign URL)
//   U  – Push directory to COS asynchronously; repeated uploads are allowed
//   9  – Directory upload note: requires per-file URLs, see in-sample guidance
//   a  – Async download: start in background (async=true), main loop stays responsive
//   m  – Multi-file concurrent download: list directory, download all files simultaneously
//   t/r – Start/replace firmware task monitor including retained MD5 results (1s/3s)
//   s  – Stop active-task monitor without cancelling uploads
//   x  – Active-task monitor self-stop test
//   v  – Active-task monitor invalid-interval test
//   c  – Cancel all in-progress operations
//   d  – Delete a file or directory (asks for confirmation)
//   e  – Error path test: stat a non-existent path (USB returns exists=false)
//   h  – Show this help
//   q  – Quit

#include <libobsensor/ObSensor.hpp>

#if defined(_WIN32)
#  include <windows.h>
#endif

#include "utils.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>   
#include <vector>

// ── Tencent COS V5 pre-signing ────────────────────────────────────────────
// Implements the same algorithm as cos_presign() in test(1).py.
// Reference: https://cloud.tencent.com/document/product/436/7778
//
// Configure test credentials locally before using COS upload.
static const std::string kCosSecretId   = "";
static const std::string kCosSecretKey  = "";
static const std::string kCosBucketHost = "test-1326643791.cos.ap-guangzhou.myqcloud.com";
static const int         kCosExpireSecs = 3600;
static const uint16_t    kDefaultDevicePort = 8090;

// ── SHA-1 (RFC 3174) ──────────────────────────────────────────────────────

static uint32_t sha1Rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

static void sha1ProcessBlock(const uint8_t blk[64], uint32_t H[5]) {
    uint32_t W[80];
    for(int i = 0; i < 16; ++i)
        W[i] = (uint32_t(blk[i*4]) << 24) | (uint32_t(blk[i*4+1]) << 16) |
               (uint32_t(blk[i*4+2]) << 8)  | uint32_t(blk[i*4+3]);
    for(int i = 16; i < 80; ++i)
        W[i] = sha1Rol(W[i-3] ^ W[i-8] ^ W[i-14] ^ W[i-16], 1);

    uint32_t a = H[0], b = H[1], c = H[2], d = H[3], e = H[4];
    for(int i = 0; i < 80; ++i) {
        uint32_t f, k;
        if(i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999u; }
        else if(i < 40) { f = b ^ c ^ d;                    k = 0x6ED9EBA1u; }
        else if(i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else            { f = b ^ c ^ d;                    k = 0xCA62C1D6u; }
        uint32_t t = sha1Rol(a, 5) + f + e + k + W[i];
        e = d; d = c; c = sha1Rol(b, 30); b = a; a = t;
    }
    H[0] += a; H[1] += b; H[2] += c; H[3] += d; H[4] += e;
}

static void sha1Hash(const void *data_, size_t len, uint8_t digest[20]) {
    const uint8_t *data = static_cast<const uint8_t *>(data_);
    uint32_t H[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };

    size_t pos = 0;
    while(pos + 64 <= len) { sha1ProcessBlock(data + pos, H); pos += 64; }

    uint8_t pad[128] = {};
    size_t remain = len - pos;
    std::memcpy(pad, data + pos, remain);
    pad[remain] = 0x80;
    size_t padLen = (remain < 56) ? 64 : 128;
    uint64_t bits = uint64_t(len) * 8;
    for(int i = 0; i < 8; ++i) pad[padLen - 1 - i] = uint8_t(bits >> (i * 8));

    sha1ProcessBlock(pad, H);
    if(padLen == 128) sha1ProcessBlock(pad + 64, H);

    for(int i = 0; i < 5; ++i) {
        digest[i*4]   = uint8_t(H[i] >> 24); digest[i*4+1] = uint8_t(H[i] >> 16);
        digest[i*4+2] = uint8_t(H[i] >> 8);  digest[i*4+3] = uint8_t(H[i]);
    }
}

static std::string hexStr(const uint8_t *d, size_t n) {
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');
    for(size_t i = 0; i < n; ++i) ss << std::setw(2) << int(d[i]);
    return ss.str();
}

// ── HMAC-SHA-1 ────────────────────────────────────────────────────────────
static void hmacSha1(const std::string &key, const std::string &msg, uint8_t out[20]) {
    uint8_t k[64] = {};
    if(key.size() > 64) sha1Hash(key.data(), key.size(), k);
    else std::memcpy(k, key.data(), key.size());

    uint8_t ipad[64], opad[64];
    for(int i = 0; i < 64; ++i) { ipad[i] = k[i] ^ 0x36u; opad[i] = k[i] ^ 0x5Cu; }

    std::vector<uint8_t> inner(64 + msg.size());
    std::memcpy(inner.data(), ipad, 64);
    std::memcpy(inner.data() + 64, msg.data(), msg.size());
    uint8_t innerHash[20];
    sha1Hash(inner.data(), inner.size(), innerHash);

    uint8_t outer_[84];
    std::memcpy(outer_, opad, 64);
    std::memcpy(outer_ + 64, innerHash, 20);
    sha1Hash(outer_, 84, out);
}

// ── Tencent COS V5 presign URL (https://, PUT method) ────────────────────
// Produces an HTTPS URL; the COS signature itself is independent of the scheme.
static std::string cosPresign(const std::string &secretId, const std::string &secretKey,
                               const std::string &host, const std::string &objectKey,
                               int expireSecs = 600) {
    std::time_t now = std::time(nullptr);
    std::string signTime = std::to_string(now - 60) + ";" + std::to_string(now + expireSecs);

    std::string path = (objectKey.empty() || objectKey[0] != '/') ? ("/" + objectKey) : objectKey;
    std::string formatStr = "put\n" + path + "\n\nhost=" + host + "\n";

    uint8_t sha1Fmt[20];
    sha1Hash(formatStr.data(), formatStr.size(), sha1Fmt);
    std::string strToSign = "sha1\n" + signTime + "\n" + hexStr(sha1Fmt, 20) + "\n";

    uint8_t signKeyBytes[20];
    hmacSha1(secretKey, signTime, signKeyBytes);
    uint8_t sigBytes[20];
    hmacSha1(hexStr(signKeyBytes, 20), strToSign, sigBytes);

    std::string q = "q-sign-algorithm=sha1"
                    "&q-ak=" + secretId +
                    "&q-sign-time=" + signTime +
                    "&q-key-time=" + signTime +
                    "&q-header-list=host"
                    "&q-url-param-list="
                    "&q-signature=" + hexStr(sigBytes, 20);

    // Percent-encode object key (keep /-_.~ safe)
    std::string raw = (objectKey.empty() || objectKey[0] == '/') ? objectKey.substr(1) : objectKey;
    std::string encoded;
    for(unsigned char c : raw) {
        if(std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
            encoded += c;
        } else {
            std::ostringstream ss;
            ss << '%' << std::uppercase << std::hex << std::setw(2) << std::setfill('0') << int(c);
            encoded += ss.str();
        }
    }
    return "https://" + host + "/" + encoded + "?" + q;
}

// ── helpers ────────────────────────────────────────────────────────────────

static std::string readLine(const char *prompt) {
#if defined(_WIN32)
    // Restore console echo mode in case waitForKeyPressed() left it disabled.
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD  mode = 0;
    GetConsoleMode(hIn, &mode);
    SetConsoleMode(hIn, mode | ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT);
#endif
    std::cout << prompt;
    std::string s;
    std::getline(std::cin, s);
    return s;
}

static std::string humanSize(uint64_t bytes) {
    const char *units[] = { "B", "KB", "MB", "GB", "TB" };
    double      v       = static_cast<double>(bytes);
    int         u       = 0;
    while(v >= 1024.0 && u < 4) {
        v /= 1024.0;
        ++u;
    }
    char buf[32];
    if(u == 0) {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    else {
        std::snprintf(buf, sizeof(buf), "%.1f %s", v, units[u]);
    }
    return buf;
}

struct DirectoryUpload {
    uint64_t requestId = 0;
    std::string path;
};

struct TransferCallbackState {
    std::mutex printMutex;
    bool shuttingDown = false;
    std::unordered_map<std::string, int> lastProgress;
    std::unordered_map<std::string, std::string> printedDoneMd5;
    uint64_t nextUploadRequestId = 0;
    std::unordered_map<uint64_t, std::shared_ptr<DirectoryUpload>> directoryUploads;
};

// Old asynchronous upload operations may outlive main(). Keep the callback
// gate alive until process termination; shutdown clears contexts under this
// gate, and late callbacks return without dereferencing user_data or printing.
static TransferCallbackState &g_transferCallbacks = *new TransferCallbackState;
static std::mutex &g_printMutex = g_transferCallbacks.printMutex;
static std::unordered_map<std::string, int> &g_lastProgress = g_transferCallbacks.lastProgress;
static uint64_t &g_nextUploadRequestId = g_transferCallbacks.nextUploadRequestId;
// Local request IDs, not firmware task IDs. Repeated paths have separate entries.
static std::unordered_map<uint64_t, std::shared_ptr<DirectoryUpload>> &g_directoryUploads = g_transferCallbacks.directoryUploads;

struct TransferCallbackShutdown {
    ~TransferCallbackShutdown() {
        std::lock_guard<std::mutex> lock(g_printMutex);
        g_transferCallbacks.shuttingDown = true;
        g_directoryUploads.clear();
        g_lastProgress.clear();
        g_transferCallbacks.printedDoneMd5.clear();
    }
};

// Progress callback (static function, compatible with C callback signature)
static void onProgress(ob_sdcard_download_state state, const char *fileName, int percent, const char *md5_base64, void *) {
    std::lock_guard<std::mutex> lock(g_printMutex);
    if(g_transferCallbacks.shuttingDown) return;
    const std::string file = fileName ? fileName : "<unknown>";
    switch(state) {
    case OB_SDCARD_DOWNLOAD_TRANSFERRING:
        {
        const auto previous = g_lastProgress.find(file);
        if(previous != g_lastProgress.end() && previous->second == percent) break;
        g_lastProgress[file] = percent;
        if(percent < 0)
            std::cout << "  [" << file << "] transferring..." << std::endl;
        else if(percent < 100)
            std::cout << "  [" << file << "] " << percent << "%" << std::endl;
        }
        break;
    case OB_SDCARD_DOWNLOAD_DONE:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] done.";
        if(md5_base64 && *md5_base64)
            std::cout << "  MD5=" << md5_base64;
        std::cout << std::endl;
        break;
    case OB_SDCARD_DOWNLOAD_FAILED:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] FAILED." << std::endl;
        break;
    case OB_SDCARD_DOWNLOAD_CANCELLED:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] cancelled." << std::endl;
        break;
    case OB_SDCARD_DOWNLOAD_FAILED_NOT_FOUND:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] FAILED: not found." << std::endl;
        break;
    case OB_SDCARD_DOWNLOAD_FAILED_TIMEOUT:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] FAILED: timeout." << std::endl;
        break;
    case OB_SDCARD_DOWNLOAD_FAILED_NETWORK:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] FAILED: network error." << std::endl;
        break;
    case OB_SDCARD_DOWNLOAD_FAILED_SERVER:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] FAILED: server rejected." << std::endl;
        break;
    case OB_SDCARD_DOWNLOAD_FAILED_BUSY:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] FAILED: device busy." << std::endl;
        break;
    case OB_SDCARD_DOWNLOAD_FAILED_CAMERA_STREAMING:
        g_lastProgress.erase(file);
        std::cout << "  [" << file << "] FAILED: camera streaming." << std::endl;
        break;
    default:
        break;
    }
}

// ── operations ─────────────────────────────────────────────────────────────

static void onDirectoryUploadProgress(ob_sdcard_download_state state, const char *, int percent,
                                      const char *md5, void *userData) {
    auto *context = static_cast<DirectoryUpload *>(userData);
    std::shared_ptr<DirectoryUpload> upload;
    {
        std::lock_guard<std::mutex> lock(g_printMutex);
        if(g_transferCallbacks.shuttingDown) return;
        const auto it = g_directoryUploads.find(context->requestId);
        if(it == g_directoryUploads.end() || it->second.get() != context) return;
        upload = it->second;
    }
    // Use one stable path for initial SDK and subsequent firmware callbacks.
    const std::string label = "request " + std::to_string(upload->requestId) + ": " + upload->path;
    onProgress(state, label.c_str(), percent, md5, nullptr);
    if(state != OB_SDCARD_DOWNLOAD_TRANSFERRING) {
        std::lock_guard<std::mutex> lock(g_printMutex);
        g_directoryUploads.erase(upload->requestId);
    }
}

static void onUploadTaskList(const ob::SdcardUploadTaskListResult &result) {
    std::lock_guard<std::mutex> lock(g_printMutex);
    if(g_transferCallbacks.shuttingDown) return;
    if(result.queryState != ob::SdcardUploadTaskQueryState::Success) {
        std::cout << "\n  [firmware task list] query failed, code=" << result.queryErrorCode
                  << ": " << result.queryErrorMessage
                  << "\n  Previous progress is stale; this does not mean uploads failed." << std::endl;
        return;
    }
    size_t activeCount = 0;
    for(const auto &task : result.list.tasks) {
        if(task.state != ob::SdcardUploadTaskState::Done) ++activeCount;
    }
    std::cout << "\n  [firmware task list] " << activeCount << " active, "
              << result.list.tasks.size() - activeCount << " retained completed task(s)" << std::endl;
    std::unordered_map<std::string, std::string> currentDoneMd5;
    for(const auto &task : result.list.tasks) {
        if(task.state == ob::SdcardUploadTaskState::Done) {
            currentDoneMd5.emplace(task.taskId, task.md5Base64);
            const auto previous = g_transferCallbacks.printedDoneMd5.find(task.taskId);
            if(previous != g_transferCallbacks.printedDoneMd5.end() && previous->second == task.md5Base64) continue;
            std::cout << "  [taskId=" << task.taskId << "] " << task.filePath << " done. MD5="
                      << (task.md5Base64.empty() ? "<not provided by firmware>" : task.md5Base64) << std::endl;
            continue;
        }
        std::cout << "  [taskId=" << task.taskId << "] " << task.filePath << "  "
                  << (task.state == ob::SdcardUploadTaskState::Pending ? "pending" : "uploading")
                  << "  " << task.percent << "%" << std::endl;
    }
    // Bound the cache to records still retained by firmware. A later MD5 value
    // is printed even if the same task was previously reported done without it.
    g_transferCallbacks.printedDoneMd5.swap(currentDoneMd5);
    if(result.list.tasks.empty()) {
        std::cout << "  No active or retained completed tasks. Missing records do not establish earlier results." << std::endl;
    }
}

static void doList(ob::DataAcquisitionDevice &dev, const std::string &path, bool recursive, bool includeFileInfo = false) {
    const auto entries = dev.getSdcardFileList(path, recursive);
    if(entries.empty()) {
        std::cout << "  (empty)" << std::endl;
        return;
    }
    std::cout << "  " << entries.size() << " entries:" << std::endl;
    for(size_t i = 0; i < entries.size(); ++i) {
        const auto &e = entries[i];
        std::cout << "  " << std::setw(4) << (i + 1) << "  "
                  << (e.isDir ? "[DIR]  " : "[FILE] ")
                  << std::left << std::setw(52) << e.name;
        if(!e.isDir) {
            std::cout << "  " << humanSize(e.size);
            if(includeFileInfo) {
                const auto entryPath = path.empty() ? e.name : path + "/" + e.name;
                try {
                    const auto info = dev.getSdcardFileInfo(entryPath);
                    if(!info.exists) {
                        std::cout << "  [file no longer exists]";
                    } else if(info.hasDuration) {
                        std::cout << "  Has duration: yes"
                                  << "  Duration: " << info.durationMs << " ms";
                    }
                }
                catch(const ob::Error &error) {
                    std::cout << "  [stat failed: " << error.what() << ']';
                }
            }
        }
        std::cout << std::endl;
    }
}

static void doStat(ob::DataAcquisitionDevice &dev, const std::string &path) {
    const auto info = dev.getSdcardFileInfo(path);
    if(!info.exists) {
        std::cout << "  Path does not exist: " << path << std::endl;
    }
    else {
        std::cout << "  Path : " << path << std::endl;
        std::cout << "  Type : " << (info.isDir ? "directory" : "file") << std::endl;
        if(!info.isDir) {
            std::cout << "  Size : " << humanSize(info.size) << " (" << info.size << " bytes)" << std::endl;
            std::cout << "  Has duration : " << (info.hasDuration ? "yes" : "no") << std::endl;
            if(info.hasDuration) {
                std::cout << "  Duration : " << info.durationMs << " ms" << std::endl;
            }
        }
    }
}

static void doDownloadToLocal(ob::DataAcquisitionDevice &dev, const std::string &devicePath, const std::string &localPath) {
    std::cout << "  Downloading '" << devicePath << "' -> '" << localPath << "' ..." << std::endl;
    dev.downloadSdcardFile(devicePath, OB_SDCARD_DOWNLOAD_TO_LOCAL, localPath, onProgress, nullptr);
}

static void doDownloadToUrl(ob::DataAcquisitionDevice &dev, const std::string &devicePath, const std::string &remoteUrl) {
    std::cout << "  Pushing '" << devicePath << "' -> '" << remoteUrl << "' ..." << std::endl;
    std::cout << "  (blocks until device reports completion)" << std::endl;
    dev.downloadSdcardFile(devicePath, OB_SDCARD_DOWNLOAD_TO_URL, remoteUrl, onProgress, nullptr);
}

static void doDelete(ob::DataAcquisitionDevice &dev, const std::string &path) {
    const std::string prompt  = "  Confirm delete '" + path + "'? [y/N]: ";
    const std::string confirm = readLine(prompt.c_str());
    if(confirm != "y" && confirm != "Y") {
        std::cout << "  Cancelled." << std::endl;
        return;
    }
    dev.deleteSdcardFile(path);
    std::cout << "  Deleted: " << path << std::endl;
}

static void printHelp() {
    std::cout << "\n"
              << "  +-- SD-card File Service ---------------------------------------------------+\n"
              << "  |  1  List SD card root (non-recursive)                                     |\n"
              << "  |  2  Stat a path (exists=false for non-existent, no exception thrown)      |\n"
              << "  |  3  List a directory, including recording duration when available         |\n"
              << "  |  4  List recursively, including recording duration when available         |\n"
              << "  |  5  Download single file to local                                         |\n"
              << "  |  6  Resume download: re-download same file, SDK resumes (Range header)    |\n"
              << "  |  7  Download directory: list + download each file (app-level loop)       |\n"
              << "  |  8  HTTPS upload test: push a file to COS (COS V5 presign)                 |\n"
              << "  |  U  Push directory to COS: list + per-file presign + upload all async        |\n"
              << "  |  9  Directory upload note (per-file URLs required, see guidance)          |\n"
              << "  |  a  Async download (async=true): starts in background, main loop free    |\n"
              << "  |  m  Multi-file concurrent download: list dir, download all files async   |\n"
              << "  |  t  Monitor firmware tasks + retained done/MD5 every 1 second            |\n"
              << "  |  r  Replace task-list callback; monitor every 3 seconds                  |\n"
              << "  |  s  Stop task-list monitoring (uploads continue)                         |\n"
              << "  |  x  Monitor test: stop from inside the first callback                    |\n"
              << "  |  v  Monitor test: reject a zero interval                                |\n"
              << "  |  c  Cancel all in-progress operations                                    |\n"
              << "  |  d  Delete a file or directory                                            |\n"
              << "  |  e  Error-path test: stat a non-existent path (USB: exists=false)         |\n"
              << "  |  h  Show this help                                                        |\n"
              << "  |  q  Quit                                                                  |\n"
              << "  +---------------------------------------------------------------------------+\n"
              << std::endl;
}

// ── main ───────────────────────────────────────────────────────────────────

int main() try {
    ob::Context                 context;
    ob::Context::setLoggerToFile(OB_LOG_SEVERITY_DEBUG, "Log/ego_sdcard_files/");
    ob::Context::setLoggerToConsole(OB_LOG_SEVERITY_WARN);
    std::cout << "SDK diagnostic logs: Log/ego_sdcard_files/ (relative to working directory)" << std::endl;
    std::shared_ptr<ob::Device> rawDevice;

    const auto connection = readLine("Connection [u]sb / [n]etwork: ");
    if(connection == "u" || connection == "U") {
        auto deviceList = context.queryDeviceList();
        for(uint32_t index = 0; index < deviceList->getCount(); ++index) {
            const char *type = deviceList->getConnectionType(index);
            // Check the enumeration metadata before opening: a device list
            // can contain network devices as well as USB devices.
            if(type && std::string(type).compare(0, 3, "USB") == 0) {
                rawDevice = deviceList->getDevice(index);
                std::cout << "Using USB device: " << deviceList->getName(index)
                          << " (" << type << "; firmware " << rawDevice->getDeviceInfo()->getFirmwareVersion() << ")." << std::endl;
                break;
            }
        }
        if(!rawDevice) {
            std::cerr << "No USB device found. Network devices are excluded in USB mode." << std::endl;
            return EXIT_FAILURE;
        }
    }
    else if(connection == "n" || connection == "N") {
        const auto ip = readLine("Enter device IP address: ");
        if(ip.empty()) {
            std::cerr << "No IP address entered." << std::endl;
            return EXIT_FAILURE;
        }
        rawDevice = context.createNetDevice(ip.c_str(), kDefaultDevicePort);
        std::cout << "Connected to network device " << ip << ':' << kDefaultDevicePort
                  << " (firmware " << rawDevice->getDeviceInfo()->getFirmwareVersion() << ")." << std::endl;
    }
    else {
        std::cerr << "Unknown connection mode. Use u or n." << std::endl;
        return EXIT_FAILURE;
    }

    auto device = ob::DataAcquisitionDevice::fromDevice(rawDevice);
    // Destroyed before device/context, including exception exits. This only
    // disables sample output; firmware uploads are not cancelled.
    TransferCallbackShutdown callbackShutdown;

    printHelp();

    while(true) {
        std::cout << "Key> " << std::flush;
        const char key = ob_smpl::waitForKeyPressed();
        std::cout << key << std::endl;

        try {
            switch(key) {
            case '1':
                std::cout << "  Listing SD card root (non-recursive) ..." << std::endl;
                doList(*device, "", false);
                break;

            case '2': {
                const auto path = readLine("  Path to stat (try a non-existent path too): ");
                if(path.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                doStat(*device, path);
                break;
            }
            case '3': {
                const auto path = readLine("  Directory to list non-recursively (empty=root): ");
                std::cout << "  Listing '" << (path.empty() ? "/" : path) << "' (non-recursive) ..." << std::endl;
                doList(*device, path, false, true);
                break;
            }
            case '4': {
                const auto path = readLine("  Path to list recursively (empty=root): ");
                std::cout << "  Listing '" << (path.empty() ? "/" : path) << "' recursively ..." << std::endl;
                doList(*device, path, true, true);
                break;
            }
            case '5': {
                const auto devicePath = readLine("  Device file path (e.g. rec/2026/09/14/a.mp4): ");
                if(devicePath.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                const auto slash     = devicePath.rfind('/');
                const auto fileName  = (slash == std::string::npos) ? devicePath : devicePath.substr(slash + 1);
                const auto localDir  = readLine("  Local save directory (empty = current dir): ");
                const auto localPath = localDir.empty() ? fileName : localDir + "/" + fileName;
                doDownloadToLocal(*device, devicePath, localPath);
                break;
            }
            case '6': {
                // Resume test: download the same file again; SDK sends Range: bytes=N- to resume.
                const auto devicePath = readLine("  Device file path to resume-download: ");
                if(devicePath.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                const auto slash     = devicePath.rfind('/');
                const auto localName = (slash == std::string::npos) ? devicePath : devicePath.substr(slash + 1);

                // Check if local file already exists and show resume offset
                std::ifstream existing(localName, std::ios::binary | std::ios::ate);
                if(existing.is_open()) {
                    const auto offset = static_cast<int64_t>(existing.tellg());
                    existing.close();
                    std::cout << "  Local file '" << localName << "' exists (" << offset
                              << " bytes) - SDK will resume from offset " << offset << std::endl;
                }
                else {
                    std::cout << "  No local file found - starting fresh download" << std::endl;
                }
                doDownloadToLocal(*device, devicePath, localName);
                break;
            }
            case '7': {
                // Directory download: list all files then download each one individually.
                // This demonstrates how the application should handle directory download.
                const auto dirPath = readLine("  Device directory path to download: ");
                if(dirPath.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                const auto localDir = readLine("  Local save directory (empty = current dir): ");
                const auto outBase  = localDir.empty() ? std::string(".") : localDir;

                std::cout << "  Listing '" << dirPath << "' recursively ..." << std::endl;
                const auto entries = device->getSdcardFileList(dirPath, true);

                std::vector<ob_device_sdcard_file_entry> files;
                for(const auto &e : entries) {
                    if(!e.isDir) files.push_back(e);
                }
                if(files.empty()) { std::cout << "  No files found." << std::endl; break; }
                std::cout << "  Found " << files.size() << " files, downloading..." << std::endl;

                int done = 0;
                for(const auto &f : files) {
                    const std::string localPath = outBase + "/" + f.name;
                    // Create parent directories for nested files
                    const auto slash = localPath.find_last_of("/\\");
                    if(slash != std::string::npos) {
                        std::string dirToCreate = localPath.substr(0, slash);
#if defined(_WIN32)
                        std::string cmd = "if not exist \"" + dirToCreate + "\" mkdir \"" + dirToCreate + "\"";
                        std::system(cmd.c_str());
#else
                        std::system(("mkdir -p \"" + dirToCreate + "\"").c_str());
#endif
                    }
                    std::cout << "  [" << (++done) << "/" << files.size() << "] " << f.name << std::endl;
                    try {
                        doDownloadToLocal(*device, f.name, localPath);
                    }
                    catch(const ob::Error &e) {
                        std::cerr << "    FAILED: " << e.what() << std::endl;
                    }
                }
                std::cout << "  Directory download complete: " << done << "/" << files.size() << " files." << std::endl;
                break;
            }
            case '8': {
                // HTTPS integration test: push a file to Tencent COS using an
                // auto-generated COS V5 pre-signed URL.
                // Credentials: configure kCosSecretId / kCosSecretKey locally before testing.
                const auto devicePath = readLine("  Device file path to push to COS: ");
                if(devicePath.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                const std::string url  = cosPresign(kCosSecretId, kCosSecretKey,
                                                     kCosBucketHost, devicePath, kCosExpireSecs);
                std::cout << "  COS V5 presign URL (valid " << kCosExpireSecs << "s):\n"
                          << "  " << url << std::endl;
                doDownloadToUrl(*device, devicePath, url);
                break;
            }
            case 'U': case 'u': {
                // Push an entire directory to Tencent COS.
                // Repeated paths create independent upload requests. Use t to
                // monitor firmware tasks, including tasks from earlier sessions.
                // Network queueing is selected by Device model and firmware.
                // EGONetDevice/WristNetDevice >= 1.2.10 queue in firmware;
                // other network devices (including EgoPro) use legacy SDK slots.
                // USB EGODevice/WristDevice >= 1.2.10 also queue in firmware; older firmware keeps two slots.
                const auto dirPath = readLine("  Device directory path to push to COS: ");
                if(dirPath.empty()) { std::cout << "  (cancelled)" << std::endl; break; }

                std::cout << "  Listing '" << dirPath << "' recursively ..." << std::endl;
                const auto entries = device->getSdcardFileList(dirPath, true);

                std::vector<ob_device_sdcard_file_entry> files;
                for(const auto &e : entries) {
                    if(!e.isDir) files.push_back(e);
                }
                if(files.empty()) { std::cout << "  No files found." << std::endl; break; }
                std::cout << "  Found " << files.size()
                          << " files, scheduling async uploads to COS (duplicates allowed) ..." << std::endl;
                std::cout << "  (EGO/Wrist USB or network >= 1.2.10: firmware queue; older firmware/EgoPro: SDK limits to 2; press c to cancel all)" << std::endl;

                const std::string directoryPrefix = dirPath + (dirPath.back() == '/' ? "" : "/");
                size_t scheduled = 0, failed = 0;
                for(const auto &f : files) {
                    // Some firmware returns SD-card-relative names with the query
                    // directory already included; other versions return names relative to it.
                    const std::string entryPath = f.name;
                    const std::string devicePath = entryPath.compare(0, directoryPrefix.size(), directoryPrefix) == 0
                                                       ? entryPath : directoryPrefix + entryPath;
                    auto upload = std::make_shared<DirectoryUpload>();
                    upload->path = devicePath;
                    {
                        std::lock_guard<std::mutex> lock(g_printMutex);
                        upload->requestId = ++g_nextUploadRequestId;
                        g_directoryUploads.emplace(upload->requestId, upload);
                    }
                    try {
                        const std::string url = cosPresign(kCosSecretId, kCosSecretKey,
                                                           kCosBucketHost, devicePath, kCosExpireSecs);
                        device->downloadSdcardFile(devicePath, OB_SDCARD_DOWNLOAD_TO_URL, url,
                                                   onDirectoryUploadProgress, upload.get(), true);
                        ++scheduled;
                    }
                    catch(const std::exception &e) {
                        std::lock_guard<std::mutex> lock(g_printMutex);
                        g_directoryUploads.erase(upload->requestId);
                        g_lastProgress.erase("request " + std::to_string(upload->requestId) + ": " + devicePath);
                        ++failed;
                        std::cerr << "  [" << devicePath << "] could not schedule: " << e.what() << std::endl;
                    }
                }
                {
                    std::lock_guard<std::mutex> lock(g_printMutex);
                    std::cout << "  Upload requests: " << scheduled << " newly scheduled, " << failed << " could not schedule.\n"
                              << "  Scheduled does not confirm firmware acceptance or completion; wait for progress/done.\n"
                              << "  Request IDs are local; press t to view firmware task IDs and active progress." << std::endl;
                }
                break;
            }

            case '9': {
                // Directory upload: the new firmware requires per-file pre-signed URLs
                // (POST with JSON body {"files":[{file,url},...]}). That API is not yet
                // implemented in this sample — use key 8 for single-file upload instead.
                std::cout << "  Directory upload to URL requires per-file pre-signed URLs.\n"
                          << "  Use key 8 to upload a single file, or call ob_device_get_sdcard_file_list\n"
                          << "  to enumerate files, generate URLs externally, then upload each via key 8."
                          << std::endl;
                break;
            }
            // ── async / concurrent tests ──────────────────────────────
            case 'a': case 'A': {
                // Async single-file download: SDK starts a background thread and
                // returns immediately. The main loop stays responsive — press other
                // keys while the download is happening. Press 'c' to cancel.
                const auto devicePath = readLine("  Device file path (async=true): ");
                if(devicePath.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                const auto localDir  = readLine("  Local save directory (empty = current dir): ");
                const auto slash     = devicePath.rfind('/');
                const auto fileName  = (slash == std::string::npos) ? devicePath : devicePath.substr(slash + 1);
                const auto localPath = localDir.empty() ? fileName : localDir + "/" + fileName;
                std::cout << "  Starting async download '" << devicePath << "' -> '" << localPath << "' ..." << std::endl;
                std::cout << "  (running in background — press other keys while it downloads; press c to cancel)" << std::endl;
                device->downloadSdcardFile(devicePath, OB_SDCARD_DOWNLOAD_TO_LOCAL, localPath, onProgress, nullptr, true);
                break;
            }
            case 'm': case 'M': {
                // Multi-file concurrent download: list a directory, then start an
                // async download for EVERY file simultaneously. Each file has its own
                // background thread and independent progress/cancel.
                const auto dirPath = readLine("  Device directory to download concurrently: ");
                if(dirPath.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                const auto localDir = readLine("  Local save directory (empty = current dir): ");
                const auto outBase  = localDir.empty() ? std::string(".") : localDir;

                std::cout << "  Listing '" << dirPath << "' recursively ..." << std::endl;
                const auto entries = device->getSdcardFileList(dirPath, true);

                std::vector<ob_device_sdcard_file_entry> files;
                for(const auto &e : entries) {
                    if(!e.isDir) files.push_back(e);
                }
                if(files.empty()) { std::cout << "  No files found." << std::endl; break; }

                std::cout << "  Starting " << files.size() << " concurrent async downloads ..." << std::endl;
                std::cout << "  (all running in background simultaneously; press c to cancel all)" << std::endl;

                for(const auto &f : files) {
                    const std::string localPath = outBase + "/" + f.name;
                    // Create parent directories
                    const auto lastSlash = localPath.find_last_of("/\\");
                    if(lastSlash != std::string::npos) {
                        std::string dirToCreate = localPath.substr(0, lastSlash);
#if defined(_WIN32)
                        std::string cmd = "if not exist \"" + dirToCreate + "\" mkdir \"" + dirToCreate + "\"";
                        std::system(cmd.c_str());
#else
                        std::system(("mkdir -p \"" + dirToCreate + "\"").c_str());
#endif
                    }
                    device->downloadSdcardFile(f.name, OB_SDCARD_DOWNLOAD_TO_LOCAL, localPath,
                                               onProgress, nullptr, true);  // async=true
                }
                break;
            }
            case 't': case 'T':
            case 'r': case 'R': {
                const uint32_t intervalMs = (key == 'r' || key == 'R') ? 3000 : 1000;
                device->setSdcardUploadTaskListCallback(onUploadTaskList, intervalMs);
                std::lock_guard<std::mutex> lock(g_printMutex);
                std::cout << "  Firmware task-list monitor set: " << intervalMs
                          << " ms (pending/uploading/done + MD5). Press s to stop; uploads continue.\n"
                          << "  Network: GET /api/fs/upload/tasks; USB EGO/Wrist >= 1.2.10: Raw Data 4074." << std::endl;
                break;
            }
            case 'x': case 'X': {
                auto *devicePtr = device.get();
                device->setSdcardUploadTaskListCallback([devicePtr](const ob::SdcardUploadTaskListResult &result) {
                    onUploadTaskList(result);
                    devicePtr->setSdcardUploadTaskListCallback(nullptr);
                    std::lock_guard<std::mutex> lock(g_printMutex);
                    std::cout << "  Self-stop returned from inside callback; uploads were not cancelled." << std::endl;
                });
                break;
            }
            case 'v': case 'V': {
                try {
                    device->setSdcardUploadTaskListCallback(onUploadTaskList, 0);
                    std::cout << "  ERROR: zero interval was unexpectedly accepted." << std::endl;
                }
                catch(const std::invalid_argument &e) {
                    std::cout << "  Expected invalid interval rejection: " << e.what() << std::endl;
                }
                break;
            }
            case 's': case 'S': {
                // Also exercises idempotent stop if monitoring is not running.
                device->setSdcardUploadTaskListCallback(nullptr);
                std::lock_guard<std::mutex> lock(g_printMutex);
                std::cout << "  Task-list monitoring stopped. Firmware uploads continue." << std::endl;
                break;
            }
            case 'c': case 'C': {
                // Cancel all in-progress download/upload operations.
                std::cout << "  Cancelling all in-progress operations ..." << std::endl;
                device->cancelSdcardFileOperation();
                std::cout << "  Cancel signal sent." << std::endl;
                break;
            }

            case 'd': case 'D': {
                const auto path = readLine("  Path to delete: ");
                if(path.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                doDelete(*device, path);
                break;
            }
            case 'e': case 'E': {
                // USB STAT returns exists=false for a non-existent path.
                const auto badPath = readLine("  Invalid path to test (e.g. ../escape or /absolute): ");
                if(badPath.empty()) { std::cout << "  (cancelled)" << std::endl; break; }
                std::cout << "  Stating non-existent path '" << badPath << "' (USB returns exists=false) ..." << std::endl;
                doStat(*device, badPath);
                break;
            }
            case 'h': case 'H':
                printHelp();
                break;
            case 'q': case 'Q':
                device->setSdcardUploadTaskListCallback(nullptr);
                std::cout << "Quitting." << std::endl;
                return EXIT_SUCCESS;
            default:
                std::cout << "  Unknown key '" << key << "'. Press h for help." << std::endl;
                break;
            }
        }
        catch(const ob::Error &e) {
            std::cerr << "  [error] " << e.what() << std::endl;
        }
    }
}
catch(const ob::Error &e) {
    std::cerr << "SDK error: " << e.what() << " (status=" << e.getStatus() << ")" << std::endl;
    return EXIT_FAILURE;
}
catch(const std::exception &e) {
    std::cerr << "Error: " << e.what() << std::endl;
    return EXIT_FAILURE;
}
