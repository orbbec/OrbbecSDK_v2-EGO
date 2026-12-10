// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#if (defined(WIN32) || defined(_WIN32) || defined(WINCE))
#define _WINSOCK_DEPRECATED_NO_WARNINGS disable
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#pragma comment(lib, "Iphlpapi.lib")
#else
#include <netdb.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/time.h>

#if defined(__APPLE__)
#include <net/if_dl.h>
#endif

#endif

#include <thread>
#include <algorithm>
#include <iostream>
#include <string>
#include <sstream>
#include <iomanip>
#include <future>
#include <vector>

#include "GVCPClient.hpp"
#include "ethernet/socket/SocketPoller.hpp"
#include "exception/ObException.hpp"

#include "logger/LoggerInterval.hpp"
#include "logger/LoggerHelper.hpp"
#include "utils/StringUtils.hpp"

#if defined(__ANDROID__) && (__ANDROID_API__ < 24)
#ifdef __cplusplus
extern "C" {
#endif
#include "ifaddrs_add.h"
#ifdef __cplusplus
}
#endif
#endif  // __ANDROID__ and API < 24

namespace libobsensor {

constexpr int GVCPClient::MAX_SOCKETS;

GVCPClient::GVCPClient() {
    runtimeConfig_ = GVCPRuntimeConfig::getInstance();

#if (defined(WIN32) || defined(_WIN32) || defined(WINCE))
    WSADATA wsaData;
    if(WSAStartup(MAKEWORD(2, 2), &wsaData)) {
        THROW_IO_EXCEPTION(utils::string::to_string() << "Failed to initialize WinSock! err_code=" << GET_LAST_ERROR());
    }
#endif
    std::fill(actionSocks_, actionSocks_ + MAX_SOCKETS, INVALID_SOCKET);
    // The destructor does not run if construction fails; release published
    // sockets and WinSock before rethrowing.
    try {
        openClientSockets();
    }
    catch(...) {
        closeClientSockets();
#if (defined(WIN32) || defined(_WIN32) || defined(WINCE))
        WSACleanup();
#endif
        throw;
    }
}

GVCPClient::~GVCPClient() {
    std::lock_guard<std::mutex> lck(queryMtx_);
    std::lock_guard<std::mutex> actionLck(actionSocketMtx_);
    closeClientSockets();
#if (defined(WIN32) || defined(_WIN32) || defined(WINCE))
    WSACleanup();
#endif
}

std::vector<GVCPDeviceInfo> GVCPClient::queryNetDeviceList() {
    std::lock_guard<std::mutex> lck(queryMtx_);
    auto                        tmpList = devInfoList_;
    try {
        if(!checkAndUpdateSockets()) {
            return tmpList;
        }
        devInfoList_.clear();

        // Futures join every started worker on success or unwinding and bring
        // worker exceptions back to this boundary before the next query.
        std::vector<std::future<void>> futures;
        for(int i = 0; i < sockCount_; ++i) {
            futures.emplace_back(std::async(std::launch::async, &GVCPClient::sendGVCPDiscovery, this, socketInfos_[i]));
        }
        for(auto &future: futures) {
            future.get();
        }

        // devInfoList_ remove duplication
        if(!devInfoList_.empty()) {
            auto iter = devInfoList_.begin();
            while(iter != devInfoList_.end()) {
                auto it = std::find_if(iter + 1, devInfoList_.end(), [&](const GVCPDeviceInfo &other) { return *iter == other; });
                if(it != devInfoList_.end()) {
                    devInfoList_.erase(it);
                    continue;
                }
                iter++;
            }
        }
        // devInfoList_ remove duplication from different virtual netinterface bind to the same physical netinterface
        if(devInfoList_.size() > 1) {
            // devInfoList_ to map
            std::map<std::string, std::vector<GVCPDeviceInfo>> groups;
            for(auto &info: devInfoList_) {
                groups[info.mac].push_back(info);
            }
            devInfoList_.clear();
            for(auto &infos: groups) {
                GVCPDeviceInfo *best = nullptr;
                for(auto &info: infos.second) {
                    if(utils::isSameSubnet(info.localIp, info.ip, info.localSubnetLength)) {
                        best = &info;
                        break;
                    }
                }
                if(!best) {
                    std::sort(infos.second.begin(), infos.second.end(), [](const GVCPDeviceInfo &a, const GVCPDeviceInfo &b) { return a.localIp < b.localIp; });
                    best = &infos.second[0];
                }
                devInfoList_.push_back(*best);
            }
        }

        // Compare two std::vector:
        // 1. elements are unique in both vectors
        // 2. order of the item may be different
        auto compare = [](const std::vector<GVCPDeviceInfo> &vec1, std::vector<GVCPDeviceInfo> &vec2) -> bool {
            if(vec1.size() != vec2.size()) {
                return false;
            }
            // For small vectors, linear search might be faster
            for(const auto &item: vec2) {
                if(std::find(vec1.begin(), vec1.end(), item) == vec1.end()) {
                    return false;
                }
            }

            return true;
        };

        if(!compare(tmpList, devInfoList_)) {
            LOG_DEBUG("queryNetDevice completed ({}):", devInfoList_.size());
            for(auto &&info: devInfoList_) {
                LOG_DEBUG("\t- mac:{}, ip:{}, sn:{}, pid:0x{:04x}, localIp: {}", info.mac, info.ip, info.sn, info.pid, info.localIp);
            }
        }

        return devInfoList_;
    }
    CATCH_EXCEPTION
    devInfoList_.swap(tmpList);
    return devInfoList_;
}

bool GVCPClient::forceIpConfig(std::string macAddress, const OBNetIpConfig &config) {
    std::lock_guard<std::mutex> lck(queryMtx_);

    std::vector<std::future<bool>> futures;

    for(int i = 0; i < sockCount_; ++i) {
        futures.push_back(std::async(std::launch::async, &GVCPClient::sendGVCPForceIP, this, socketInfos_[i], macAddress, config));
    }
    bool success = false;
    for(auto &f: futures) {
        if(f.get()) {
            success = true;
        }
    }
    if(success) {
        LOG_INFO("Change net device ip config successfully. MAC: {}", macAddress);
        return true;
    }
    LOG_INFO("Failed to change net device ip config. MAC: {}", macAddress);
    return false;
}

bool GVCPClient::sendActionCommand(uint32_t deviceKey, uint32_t groupKey, uint32_t groupMask, const std::string &destIp, uint64_t scheduledTime) {
    std::lock_guard<std::mutex> lck(actionSocketMtx_);

    SOCKADDR_IN destAddr;
    memset(&destAddr, 0, sizeof(destAddr));
    destAddr.sin_family        = AF_INET;
    destAddr.sin_port          = htons(runtimeConfig_->getGvcpPort());
    const bool globalBroadcast = destIp.empty() || destIp == "255.255.255.255";
    if(globalBroadcast) {
        destAddr.sin_addr.s_addr = INADDR_BROADCAST;
    }
    else if(inet_pton(AF_INET, destIp.c_str(), &destAddr.sin_addr) != 1) {
        LOG_ERROR("Invalid Action Command destination IP: {}", destIp);
        return false;
    }

    const uint32_t destination           = ntohl(destAddr.sin_addr.s_addr);
    const auto     isSameSubnetForSocket = [&](int index) {
        if(index < 0 || index >= sockCount_ || socketInfos_[index].subnetLength == 0 || socketInfos_[index].subnetLength > 32) {
            return false;
        }

        in_addr localAddr{};
        if(inet_pton(AF_INET, socketInfos_[index].address.c_str(), &localAddr) != 1) {
            return false;
        }

        const uint32_t prefix = socketInfos_[index].subnetLength;
        const uint32_t mask   = prefix == 32 ? 0xFFFFFFFFu : 0xFFFFFFFFu << (32 - prefix);
        const uint32_t local  = ntohl(localAddr.s_addr);
        return (destination & mask) == (local & mask);
    };
    const auto isDirectedBroadcastForSocket = [&](int index) {
        if(index < 0 || index >= sockCount_ || socketInfos_[index].subnetLength == 0 || socketInfos_[index].subnetLength >= 31) {
            return false;
        }

        in_addr localAddr{};
        if(inet_pton(AF_INET, socketInfos_[index].address.c_str(), &localAddr) != 1) {
            return false;
        }

        const uint32_t prefix = socketInfos_[index].subnetLength;
        const uint32_t mask   = 0xFFFFFFFFu << (32 - prefix);
        const uint32_t local  = ntohl(localAddr.s_addr);
        return (destination & mask) == (local & mask) && (destination & ~mask) == ~mask;
    };

    bool isDirectedBroadcast = false;
    int  unicastSocketIndex  = -1;
    if(!globalBroadcast) {
        for(int i = 0; i < actionSockCount_; ++i) {
            if(isValidSocket(actionSocks_[i]) && isDirectedBroadcastForSocket(i)) {
                isDirectedBroadcast = true;
                break;
            }
        }

        if(!isDirectedBroadcast) {
            // Let the OS select the route, then map its selected source address to
            // the corresponding bound Action Command socket. This also handles
            // destinations reachable through a gateway.
            SOCKET routeSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if(routeSocket != INVALID_SOCKET) {
                if(connect(routeSocket, reinterpret_cast<SOCKADDR *>(&destAddr), sizeof(destAddr)) == 0) {
                    SOCKADDR_IN localAddr;
                    memset(&localAddr, 0, sizeof(localAddr));
                    socklen_t localAddrLen = sizeof(localAddr);
                    if(getsockname(routeSocket, reinterpret_cast<SOCKADDR *>(&localAddr), &localAddrLen) == 0) {
                        const char *localIp = inet_ntoa(localAddr.sin_addr);
                        if(localIp != nullptr) {
                            for(int i = 0; i < actionSockCount_; ++i) {
                                if(isValidSocket(actionSocks_[i]) && socketInfos_[i].address == localIp) {
                                    unicastSocketIndex = i;
                                    break;
                                }
                            }
                        }
                    }
                }
                closesocket(routeSocket);
            }

            if(unicastSocketIndex < 0) {
                // A direct-subnet match is a deterministic fallback when route
                // probing is unavailable or the selected interface is not ready.
                uint8_t bestPrefix = 0;
                for(int i = 0; i < actionSockCount_; ++i) {
                    if(isValidSocket(actionSocks_[i]) && isSameSubnetForSocket(i) && (unicastSocketIndex < 0 || socketInfos_[i].subnetLength > bestPrefix)) {
                        unicastSocketIndex = i;
                        bestPrefix         = socketInfos_[i].subnetLength;
                    }
                }
            }

            if(unicastSocketIndex < 0) {
                LOG_ERROR("No local network interface can route Action Command destination: {}", destIp);
                return false;
            }
        }
    }

    struct gvcp_cmd_header header;
    header.cMsgKeyCode = GVCP_KEY_CODE;
    header.cFlag       = scheduledTime != 0 ? GVCP_ACTION_FLAGS_SCHEDULED : GVCP_ACTION_FLAGS_NO_ACK;
    header.wCmd        = htons(GVCP_ACTION_CMD);
    header.wReqID      = htons(GVCP_REQUEST_ID);

    uint8_t  buffer[64];
    uint16_t payloadLen;
    if(scheduledTime != 0) {
        payloadLen  = sizeof(gvcp_action_cmd_scheduled_payload);
        header.wLen = htons(payloadLen);
        memcpy(buffer, &header, sizeof(header));
        uint32_t dk = htonl(deviceKey);
        uint32_t gk = htonl(groupKey);
        uint32_t gm = htonl(groupMask);
        memcpy(buffer + sizeof(header), &dk, 4);
        memcpy(buffer + sizeof(header) + 4, &gk, 4);
        memcpy(buffer + sizeof(header) + 8, &gm, 4);
        uint64_t at = scheduledTime;
        for(int i = 7; i >= 0; i--) {
            buffer[sizeof(header) + 12 + i] = static_cast<uint8_t>(at & 0xFF);
            at >>= 8;
        }
    }
    else {
        payloadLen  = sizeof(gvcp_action_cmd_payload);
        header.wLen = htons(payloadLen);
        memcpy(buffer, &header, sizeof(header));
        uint32_t dk = htonl(deviceKey);
        uint32_t gk = htonl(groupKey);
        uint32_t gm = htonl(groupMask);
        memcpy(buffer + sizeof(header), &dk, 4);
        memcpy(buffer + sizeof(header) + 4, &gk, 4);
        memcpy(buffer + sizeof(header) + 8, &gm, 4);
    }

    bool actionCommandSent = false;
    for(int i = 0; i < actionSockCount_; ++i) {
        if(!isValidSocket(actionSocks_[i])) {
            continue;
        }
        if(!globalBroadcast && ((isDirectedBroadcast && !isDirectedBroadcastForSocket(i)) || (!isDirectedBroadcast && i != unicastSocketIndex))) {
            continue;
        }
        int sent = sendto(actionSocks_[i], reinterpret_cast<char *>(buffer), sizeof(header) + payloadLen, 0, reinterpret_cast<SOCKADDR *>(&destAddr),
                          sizeof(destAddr));
        if(sent == static_cast<int>(sizeof(header) + payloadLen)) {
            actionCommandSent = true;
        }
    }
    if(!actionCommandSent) {
        LOG_WARN("Action Command send failed: no usable action socket, sockets={}, destIp={}, scheduled={}", actionSockCount_, destIp, scheduledTime != 0);
    }
    return actionCommandSent;
}

#if defined(__APPLE__)
const uint8_t *GVCPClient::getMACAddress(struct ifaddrs *ifap, const char *interface_name) {
    struct ifaddrs *p = ifap;

    while(p != NULL) {
        if(p->ifa_addr && p->ifa_addr->sa_family == AF_LINK && strcmp(p->ifa_name, interface_name) == 0) {
            struct sockaddr_dl *sdl = (struct sockaddr_dl *)p->ifa_addr;
            if(sdl->sdl_alen == 6) {
                return (uint8_t *)LLADDR(sdl);
            }
            return nullptr;
        }
        p = p->ifa_next;
    }
    return nullptr;
}
#endif  // __APPLE__

#if (defined(__linux__) || defined(__ANDROID__))
std::string getGateway(const std::string &ifName) {
    std::ifstream routeFile("/proc/net/route");
    std::string   line;
    std::string   gateway = "0.0.0.0";

    while(std::getline(routeFile, line)) {
        std::istringstream iss(line);
        std::string        iface, destination, gatewayHex, flags;
        if(!(iss >> iface >> destination >> gatewayHex >> flags)) {
            continue;
        }

        if(iface == ifName && destination == "00000000") {
            unsigned long     gw;
            std::stringstream ss;
            ss << std::hex << gatewayHex;
            ss >> gw;

            struct in_addr addr;
            addr.s_addr = gw;
            gateway     = std::string(inet_ntoa(addr));
            break;
        }
    }
    return gateway;
}
#endif  // __linux__ || __ANDROID__

static std::string formatMacAddress(const unsigned char *mac) {
    std::ostringstream macAddressStream;
    for(int i = 0; i < 6; ++i) {
        macAddressStream << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(mac[i]);
        if(i < 5) {
            macAddressStream << ":";
        }
    }
    return macAddressStream.str();
}

bool GVCPClient::getLocalInterfaces(std::vector<GVCPLocalInterfaceInfo> &interfaces) {
    interfaces.clear();

#if (defined(WIN32) || defined(_WIN32) || defined(WINCE))
    DWORD                                                                   ret;
    DWORD                                                                   size = 0;
    std::unique_ptr<IP_ADAPTER_ADDRESSES, void (*)(IP_ADAPTER_ADDRESSES *)> adapterAddresses(nullptr, [](IP_ADAPTER_ADDRESSES *p) { free(p); });

    ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, NULL, NULL, &size);
    if(ret == ERROR_NO_DATA) {
        // No usable address; a genuine empty result.
        return true;
    }
    if(ret != ERROR_BUFFER_OVERFLOW) {
        LOG_ERROR_INTVL_MS(MAX_LOG_INTERVAL, "GetAdaptersAddresses() failed to query buffer size, err_code={}", ret);
        return false;
    }

    // The adapter set can change between the size query and the data query, so
    // ERROR_BUFFER_OVERFLOW can still be returned here. Retry with the updated
    // size instead of reporting a failure.
    for(int attempt = 0; attempt < 3; ++attempt) {
        adapterAddresses.reset(reinterpret_cast<IP_ADAPTER_ADDRESSES *>(malloc(size)));
        if(adapterAddresses == nullptr) {
            LOG_ERROR_INTVL_MS(MAX_LOG_INTERVAL, "failed to allocate adapter address buffer");
            return false;
        }

        ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, NULL, adapterAddresses.get(), &size);
        if(ret == ERROR_SUCCESS) {
            break;
        }
        if(ret == ERROR_NO_DATA) {
            // No usable address; a genuine empty result.
            return true;
        }
        if(ret != ERROR_BUFFER_OVERFLOW) {
            LOG_ERROR_INTVL_MS(MAX_LOG_INTERVAL, "GetAdaptersAddresses() failed, err_code={}", ret);
            return false;
        }
    }
    if(ret != ERROR_SUCCESS) {
        LOG_ERROR_INTVL_MS(MAX_LOG_INTERVAL, "GetAdaptersAddresses() failed after retries, err_code={}", ret);
        return false;
    }

    for(PIP_ADAPTER_ADDRESSES aa = adapterAddresses.get(); aa != NULL; aa = aa->Next) {
        std::string macAddress = aa->PhysicalAddressLength >= 6 ? formatMacAddress(aa->PhysicalAddress) : "unknown";

        for(PIP_ADAPTER_UNICAST_ADDRESS ua = aa->FirstUnicastAddress; ua != NULL; ua = ua->Next) {
            SOCKADDR_IN addrSrv;
            addrSrv            = *(SOCKADDR_IN *)ua->Address.lpSockaddr;
            addrSrv.sin_family = AF_INET;
            addrSrv.sin_port   = htons(0);
            std::string ipStr  = inet_ntoa(addrSrv.sin_addr);
            // "127.0.0.1" is loopback address
            if(strcmp(ipStr.c_str(), "127.0.0.1") == 0) {
                continue;
            }

            GVCPLocalInterfaceInfo info;
            info.mac          = macAddress;
            info.ip           = ipStr;
            info.subnetLength = ua->OnLinkPrefixLength;
            if(aa->FirstGatewayAddress != nullptr) {
                SOCKADDR_IN *gatewayAddr = reinterpret_cast<SOCKADDR_IN *>(aa->FirstGatewayAddress->Address.lpSockaddr);
                info.gateway             = inet_ntoa(gatewayAddr->sin_addr);
            }
            interfaces.push_back(info);
        }
    }
#else
    struct ifaddrs *ifaddr = nullptr;
    if(getifaddrs(&ifaddr) == -1) {
        LOG_ERROR_INTVL_MS(MAX_LOG_INTERVAL, "getifaddrs() failed, err_code={}", GET_LAST_ERROR());
        return false;
    }
    std::unique_ptr<struct ifaddrs, void (*)(struct ifaddrs *)> ifaddrGuard(ifaddr, [](struct ifaddrs *p) {
        if(p != nullptr) {
            freeifaddrs(p);
        }
    });

    // A temporary socket is only needed to query the MAC address with ioctl.
    SOCKET ctrlSock = INVALID_SOCKET;
#if !defined(__APPLE__)
    ctrlSock = socket(AF_INET, SOCK_DGRAM, 0);
#endif
    std::unique_ptr<SOCKET, void (*)(SOCKET *)> ctrlSockGuard(&ctrlSock, [](SOCKET *s) { closeSocket(*s); });

    int  family;
    char host[NI_MAXHOST];
    for(struct ifaddrs *ifa = ifaddr; ifa != NULL; ifa = ifa->ifa_next) {
        if(ifa->ifa_addr == NULL) {
            continue;
        }

        family = ifa->ifa_addr->sa_family;
        if(family == AF_INET) {
            struct sockaddr_in *sin = reinterpret_cast<struct sockaddr_in *>(ifa->ifa_addr);
            if(inet_ntop(AF_INET, &sin->sin_addr, host, NI_MAXHOST) == nullptr) {
                // Abort the whole enumeration: skipping just this interface
                // would make reconciliation close its discovery sockets.
                interfaces.clear();
                LOG_ERROR_INTVL_MS(MAX_LOG_INTERVAL, "inet_ntop() failed, err_code={}", GET_LAST_ERROR());
                return false;
            }
            std::string ipStr(host);
            // "127.0.0.1" is loopback address
            if(strcmp(ipStr.c_str(), "127.0.0.1") == 0) {
                continue;
            }

            GVCPLocalInterfaceInfo info;
            info.ip               = ipStr;
            info.netInterfaceName = ifa->ifa_name;
            info.mac              = "unknown";
            info.gateway          = "unknown";
            int prefixLength      = 0;
            if(ifa->ifa_netmask != NULL) {
                struct sockaddr_in *netmask = (struct sockaddr_in *)ifa->ifa_netmask;
                uint32_t            mask    = ntohl(netmask->sin_addr.s_addr);
                while(mask) {
                    prefixLength += (mask & 1);
                    mask >>= 1;
                }
            }
            info.subnetLength = static_cast<uint8_t>(prefixLength);

#if defined(__APPLE__)
            auto mac = getMACAddress(ifaddr, ifa->ifa_name);
            if(mac != nullptr) {
                info.mac = formatMacAddress(reinterpret_cast<const unsigned char *>(mac));
            }
            // TODO get gateway for macOS
            info.gateway = "0.0.0.0";
#else
            if(isValidSocket(ctrlSock)) {
                struct ifreq ifr;
                std::memset(&ifr, 0, sizeof(ifr));
                std::strncpy(ifr.ifr_name, ifa->ifa_name, IFNAMSIZ - 1);
                if(ioctl(ctrlSock, SIOCGIFHWADDR, &ifr) >= 0) {
                    unsigned char *mac = reinterpret_cast<unsigned char *>(ifr.ifr_hwaddr.sa_data);
                    info.mac           = formatMacAddress(mac);
                }
            }
            info.gateway = getGateway(info.netInterfaceName);
#endif

            interfaces.push_back(info);
        }
    }

#endif

    return true;
}

int GVCPClient::openClientSockets() {
    sockCount_       = 0;
    actionSockCount_ = 0;

    std::vector<GVCPLocalInterfaceInfo> interfaces;
    if(!getLocalInterfaces(interfaces)) {
        // Enumeration failure is logged inside getLocalInterfaces().
        return 0;
    }

    for(const auto &iface: interfaces) {
        if(sockCount_ >= MAX_SOCKETS) {
            LOG_ERROR("too many local network interfaces, only the first {} are used", MAX_SOCKETS);
            break;
        }
        // Expected failures return false; a standard exception is a real
        // construction failure and aborts, so the constructor can clean up.
        addSocketInfo(iface);
    }

    return sockCount_;
}

bool GVCPClient::addSocketInfo(const GVCPLocalInterfaceInfo &iface) {
    SOCKADDR_IN addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(0);
    if(inet_pton(AF_INET, iface.ip.c_str(), &addr.sin_addr) != 1) {
        LOG_WARN_INTVL_MS(MAX_LOG_INTERVAL, "invalid local ip address {}", iface.ip);
        return false;
    }

    SOCKET sock = openClientSocket(addr);
    if(!isValidSocket(sock)) {
        LOG_WARN_INTVL_MS(MAX_LOG_INTERVAL, "failed to open discovery socket on {} ({})", iface.ip, iface.netInterfaceName);
        return false;
    }

    SOCKET recvSock   = INVALID_SOCKET;
    SOCKET actionSock = INVALID_SOCKET;
    try {
        recvSock   = openClientRecvSocket(sock);
        actionSock = openActionSocket(addr);

        GVCPSocketInfo info;
        info.mac              = iface.mac;
        info.address          = iface.ip;
        info.netInterfaceName = iface.netInterfaceName;
        info.gateway          = iface.gateway;
        info.subnetLength     = iface.subnetLength;
        info.sock             = sock;
        info.sockRecv         = recvSock;

        // Keep the log above the publish point: spdlog formatting may allocate
        // and throw.
        LOG_DEBUG("local mac address: {},local ip address:{}, interfaceName:{}", iface.mac, iface.ip, iface.netInterfaceName);

        int index = sockCount_;
        // Publish point. socketInfos_[index] is the last statement allowed to
        // throw: it runs before the counts are updated, so a failure leaves the
        // entry unpublished. After sockCount_ / actionSockCount_ are updated,
        // no statement may throw; otherwise catch(...) below would close
        // descriptors that are already visible to the discovery thread and
        // counted as live, i.e. use-after-close once the OS reuses the numbers.
        {
            // socketInfos_ and actionSocks_ are indexed together; publish both
            // under the same lock so sendActionCommand() never sees a
            // half-updated pair.
            std::lock_guard<std::mutex> actionLock(actionSocketMtx_);
            socketInfos_[index] = info;
            actionSocks_[index] = actionSock;
            actionSockCount_    = index + 1;
            sockCount_          = index + 1;
        }
        return true;
    }
    catch(...) {
        closeSocket(sock);
        closeSocket(recvSock);
        closeSocket(actionSock);
        throw;
    }
}

void GVCPClient::closeClientSockets() {
    for(int i = 0; i < sockCount_; i++) {
        closeSocket(socketInfos_[i].sock);
        closeSocket(socketInfos_[i].sockRecv);
        socketInfos_[i].sock     = INVALID_SOCKET;
        socketInfos_[i].sockRecv = INVALID_SOCKET;
    }
    for(int i = 0; i < actionSockCount_; i++) {
        closeSocket(actionSocks_[i]);
        actionSocks_[i] = INVALID_SOCKET;
    }
    sockCount_       = 0;
    actionSockCount_ = 0;
}

SOCKET GVCPClient::openActionSocket(SOCKADDR_IN addr) {
    // No success log: the caller does not own the descriptor yet, so a throwing
    // log would leak it. Failure only disables sendActionCommand().
    auto sock = openClientSocket(addr);
    if(!isValidSocket(sock)) {
        LOG_WARN_INTVL_MS(MAX_LOG_INTERVAL, "failed to create Action Command socket on {}", inet_ntoa(addr.sin_addr));
    }
    return sock;
}

SOCKET GVCPClient::openClientRecvSocket(SOCKET srcSock) {
#if (defined(WIN32) || defined(_WIN32) || defined(WINCE))
    // for windows, do nothing
    (void)(srcSock);
    return INVALID_SOCKET;
#else
    // get source socket port
    SOCKADDR_IN srcAddr;
    socklen_t   addrLen = sizeof(srcAddr);
    if(getsockname(srcSock, (struct sockaddr *)&srcAddr, &addrLen) == -1) {
        LOG_DEBUG_INTVL_MS(MAX_LOG_INTERVAL, "getsockname() failed, err_code={}", GET_LAST_ERROR());
        return INVALID_SOCKET;
    }

    // create new socket
    SOCKADDR_IN addrSrv;
    memset(&addrSrv, 0, sizeof(addrSrv));
    addrSrv.sin_family      = AF_INET;
    addrSrv.sin_addr.s_addr = INADDR_ANY;
    addrSrv.sin_port        = srcAddr.sin_port;

    SOCKET recvSock = openClientSocket(addrSrv);
    if(!isValidSocket(recvSock)) {
        // Reconciliation retries the creation on every round while it keeps
        // failing.
        LOG_WARN_INTVL_MS(MAX_LOG_INTERVAL, "failed to create discovery receive socket on port {}", ntohs(srcAddr.sin_port));
    }
    return recvSock;
#endif
}

SOCKET GVCPClient::openClientSocket(SOCKADDR_IN addr) {
    // A throwing log would leak the unpublished descriptor, so log only before
    // socket() or after closesocket().
    std::string ip = inet_ntoa(addr.sin_addr);
    LOG_INTVL(LOG_INTVL_OBJECT_TAG + "GVCP bind", MAX_LOG_INTERVAL, spdlog::level::debug, "bind {}:{}", ip, ntohs(addr.sin_port));

    // Create socket
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if(sock == INVALID_SOCKET) {
        LOG_DEBUG_INTVL_MS(MAX_LOG_INTERVAL, "Failed to create socket, err_code={}", GET_LAST_ERROR());
        return INVALID_SOCKET;
    }

    // Set broadcast options
    int bBroadcast = 1;
#if (defined(WIN32) || defined(_WIN32) || defined(WINCE))
    int err = setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (char *)&bBroadcast, sizeof(bBroadcast));
    if(err == SOCKET_ERROR) {
        int errCode = GET_LAST_ERROR();
        closesocket(sock);
        LOG_DEBUG_INTVL_MS(MAX_LOG_INTERVAL, "Failed to set socket broadcast option, err_code={}", errCode);
        return INVALID_SOCKET;
    }
#else
    // int     err = setsockopt(sock, SOL_SOCKET, SO_BROADCAST | SO_REUSEADDR, (char *)&bBroadcast, sizeof(bBroadcast));
    int err = setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (char *)&bBroadcast, sizeof(bBroadcast));
    if(err == SOCKET_ERROR) {
        int errCode = GET_LAST_ERROR();
        closesocket(sock);
        LOG_DEBUG_INTVL_MS(MAX_LOG_INTERVAL, "Failed to set socket boardcast option, err_code={}", errCode);
        return INVALID_SOCKET;
    }
    err = setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, (char *)&bBroadcast, sizeof(bBroadcast));
    if(err == SOCKET_ERROR) {
        int errCode = GET_LAST_ERROR();
        closesocket(sock);
        LOG_DEBUG_INTVL_MS(MAX_LOG_INTERVAL, "Failed to set socket reuseaddr option, err_code={}", errCode);
        return INVALID_SOCKET;
    }
#endif

// Set receive timeout options
#if (defined(WIN32) || defined(_WIN32) || defined(WINCE))
    uint32_t dwTimeout = 5000;
#else
    TIMEVAL dwTimeout;
    dwTimeout.tv_sec  = 5;
    dwTimeout.tv_usec = 0;
#endif
    err = setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char *)&dwTimeout, sizeof(dwTimeout));
    if(err == SOCKET_ERROR) {
        int errCode = GET_LAST_ERROR();
        closesocket(sock);
        LOG_DEBUG_INTVL_MS(MAX_LOG_INTERVAL, "Failed to set socket timeout option, err_code={}", errCode);
        return INVALID_SOCKET;
    }

#if (defined(__linux__) || defined(OS_IOS) || defined(OS_MACOS) || defined(__ANDROID__))
    // addr.sin_addr.s_addr = inet_addr("0.0.0.0");
#endif
    err = bind(sock, (SOCKADDR *)&addr, sizeof(SOCKADDR));
    if(err == SOCKET_ERROR) {
        int errCode = GET_LAST_ERROR();
        closesocket(sock);
        LOG_DEBUG_INTVL_MS(MAX_LOG_INTERVAL, "Failed to bind discovery socket on {}:{}, err_code={}", ip, ntohs(addr.sin_port), errCode);
        return INVALID_SOCKET;
    }

    return sock;
}

int GVCPClient::recvAndParseGVCPResponse(SOCKET sock, const GVCPSocketInfo &socketInfo, uint16_t dstPort) {
    char recvBuf[1024] = { 0 };

    // Receive data
    SOCKADDR_IN srcAddr;
    socklen_t   srcAddrLen = sizeof(srcAddr);

    auto err = recvfrom(sock, recvBuf, sizeof(recvBuf), 0, (SOCKADDR *)&srcAddr, &srcAddrLen);
    if(err == SOCKET_ERROR || err < 0) {
        LOG_INTVL(LOG_INTVL_OBJECT_TAG + "GVCP recvfrom", DEF_MIN_LOG_INTVL, spdlog::level::err, "recvfrom failed with error: {}", GET_LAST_ERROR());
        return err;
    }

    if(dstPort != ntohs(srcAddr.sin_port)) {
        LOG_INTVL(LOG_INTVL_OBJECT_TAG + "GVCP parse response port", MAX_LOG_INTERVAL, spdlog::level::debug,
                  "GVCP response port mismatch: expected dst_port={}, received src_port={}", dstPort, ntohs(srcAddr.sin_port));
        return 0;
    }

    uint32_t respLen = static_cast<uint32_t>(err);
    // Parse response data
    if(respLen < sizeof(gvcp_ack_header)) {
        LOG_INTVL(LOG_INTVL_OBJECT_TAG + "GVCP parse response", MAX_LOG_INTERVAL, spdlog::level::debug, "invalid response data, len={}", respLen);
        return 0;
    }

    gvcp_ack_header *ackHeader = reinterpret_cast<gvcp_ack_header *>(recvBuf);
    respLen -= sizeof(gvcp_ack_header);

    uint16_t status = ntohs(ackHeader->wStatus);
    uint16_t ack    = ntohs(ackHeader->wAck);
    uint16_t len    = ntohs(ackHeader->wLen);
    uint16_t reqID  = ntohs(ackHeader->wReqID);

    if(status == GEV_STATUS_SUCCESS && ack == GVCP_DISCOVERY_ACK && reqID == GVCP_REQUEST_ID) {
        gvcp_discover_ack_payload *ackPayload = reinterpret_cast<gvcp_discover_ack_payload *>(recvBuf + sizeof(gvcp_ack_header));
        if(respLen < sizeof(gvcp_discover_ack_payload)) {
            LOG_INTVL(LOG_INTVL_OBJECT_TAG + "GVCP parse gvcp payload", MAX_LOG_INTERVAL, spdlog::level::debug, "invalid payload len: {}", respLen);
            return 0;
        }

        // auto specVer  = ntohl(ackPayload->dwSpecVer);
        // auto devMode  = ntohl(ackPayload->dwDevMode);
        // auto supIpSet = ntohl(ackPayload->dwSupIpSet);
        auto curIpSet = ntohl(ackPayload->dwCurIpSet);
        auto curPID   = ntohl(ackPayload->dwPID);

        // Get Mac address
        char macStr[18];
        sprintf(macStr, "%02X:%02X:%02X:%02X:%02X:%02X", ackPayload->Mac[2], ackPayload->Mac[3], ackPayload->Mac[4], ackPayload->Mac[5], ackPayload->Mac[6],
                ackPayload->Mac[7]);

        // Read CurIP field
        uint32_t curIP = *((uint32_t *)&ackPayload->CurIP[12]);
        char     curIPStr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &curIP, curIPStr, INET_ADDRSTRLEN);

        // Read the SubMask field
        uint32_t subMask = *((uint32_t *)&ackPayload->SubMask[12]);
        char     subMaskStr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &subMask, subMaskStr, INET_ADDRSTRLEN);

        // Read the Gateway field
        uint32_t gateway = *((uint32_t *)&ackPayload->Gateway[12]);
        char     gatewayStr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &gateway, gatewayStr, INET_ADDRSTRLEN);

        // LOG_INTVL(LOG_INTVL_OBJECT_TAG + "GVCP get ack info", DEF_MIN_LOG_INTVL, spdlog::level::info, "{},{}, {},{}, {},{}, {}, {}, {}, {}, {}, {}, {}, {},
        // {}",
        //           specVer, devMode, std::string(macStr), supIpSet, curIpSet, curPID, std::string(curIPStr), std::string(subMaskStr), std::string(gatewayStr),
        //           std::string(ackPayload->szFacName), std::string(ackPayload->szModelName), std::string(ackPayload->szDevVer),
        //           std::string(ackPayload->szFacInfo), std::string(ackPayload->szSerial), std::string(ackPayload->szUserName));

        // Filter non-Orbbec devices
        std::string deviceManufacturer = ackPayload->szFacName;
        auto        it                 = libobsensor::manufacturerVidMap.find(deviceManufacturer);
        uint32_t    curVID             = 0;
        if(it == manufacturerVidMap.end()) {
            if(!isSupportedOemBootloaderNetworkDevice(deviceManufacturer, curPID, curVID)) {
                return 0;
            }
        }
        else {
            curVID = it->second;
        }

        GVCPDeviceInfo info;
        info.netInterfaceName  = socketInfo.netInterfaceName;
        info.localIp           = socketInfo.address;
        info.localMac          = socketInfo.mac;
        info.localGateway      = socketInfo.gateway;
        info.localSubnetLength = socketInfo.subnetLength;
        info.mac               = macStr;
        info.ip                = curIPStr;
        info.mask              = subMaskStr;
        info.gateway           = gatewayStr;
        info.sn                = ackPayload->szSerial;
        info.name              = ackPayload->szModelName;
        info.pid               = curPID;
        info.vid               = curVID;
        info.devVersion        = ackPayload->szDevVer;
        info.curIpConfig       = curIpSet;
        info.userName          = std::string(ackPayload->szUserName, strnlen(ackPayload->szUserName, sizeof(ackPayload->szUserName)));
        // info.manufacturer      = ackPayload->szFacName;

        if(info.vid == ORBBEC_DEVICE_VID && info.pid == 0x0000 && info.name == "OI-BC300I") {
            // TODO: Treat OI-BC300I (pid=0x0000) as Femto Mega I (pid=0x06c0) for compatibility
            info.pid = 0x06c0;
        }

        std::lock_guard<std::mutex> lock(devInfoListMtx_);
        devInfoList_.push_back(info);
        return 1;
    }
    else {
        LOG_INTVL(LOG_INTVL_OBJECT_TAG + "GVCP get info", DEF_MIN_LOG_INTVL, spdlog::level::debug,
                  "GVCP response error: status:{}, ack:{}, device response reqID:{}, response len:{}", status, ack, reqID, len);
    }
    return 0;
}

void GVCPClient::sendGVCPDiscovery(GVCPSocketInfo socketInfo) {
    // LOG_TRACE("send gvcp discovery {}", socketInfo.sock);
    gvcp_discover_cmd discoverCmd;
    auto              gvcpPort = runtimeConfig_->getGvcpPort();

    SOCKADDR_IN destAddr;
    destAddr.sin_family      = AF_INET;
    destAddr.sin_addr.s_addr = INADDR_BROADCAST;  // Broadcast address
    destAddr.sin_port        = htons(gvcpPort);

    // device discovery
    gvcp_cmd_header cmdHeader;
    cmdHeader.cMsgKeyCode = GVCP_KEY_CODE;
    cmdHeader.cFlag       = GVCP_DISCOVERY_FLAGS;
    cmdHeader.wCmd        = htons(GVCP_DISCOVERY_CMD);
    cmdHeader.wLen        = htons(0);
    cmdHeader.wReqID      = htons(1);

    discoverCmd.header = cmdHeader;

    // Get local ip
    // struct sockaddr_in addr;
    // socklen_t addrLen = sizeof(addr);

    // Get the address information of the socket
    // if(getsockname(socketInfo.sock, (struct sockaddr *)&addr, &addrLen) == 0) {
    //     LOG_INFO("cur addr {}:{}", inet_ntoa(addr.sin_addr), ntohs(addr.sin_port));
    // }

    // send data
    int err = sendto(socketInfo.sock, (const char *)&discoverCmd, sizeof(discoverCmd), 0, (SOCKADDR *)&destAddr, sizeof(destAddr));
    if(err == SOCKET_ERROR) {
        LOG_INTVL(LOG_INTVL_OBJECT_TAG + "GVCP sendto", MAX_LOG_INTERVAL, spdlog::level::debug, "sendto failed with error:{}", GET_LAST_ERROR());
    }
    // LOG_INFO("sendto get info with error:{}", GET_LAST_ERROR());

    int res;
    int failedCount = 100;
    do {
        std::vector<SocketPollFd> pollFds = { { socketInfo.sock, SOCKET_POLL_EVENT_READ } };
        if(isValidSocket(socketInfo.sockRecv)) {
            pollFds.push_back({ socketInfo.sockRecv, SOCKET_POLL_EVENT_READ });
        }

        res = waitForSocketEvents(pollFds, 1000);
        if(res > 0) {
            bool pollFailed = false;
            for(const auto &fd: pollFds) {
                if((fd.revents & (SOCKET_POLL_EVENT_ERROR | SOCKET_POLL_EVENT_HANGUP | SOCKET_POLL_EVENT_INVALID)) && !(fd.revents & SOCKET_POLL_EVENT_READ)) {
                    LOG_WARN("GVCP socket poll event error: {}", fd.revents);
                    pollFailed = true;
                    break;
                }
            }
            if(pollFailed) {
                break;
            }
            if(pollFds[0].revents & SOCKET_POLL_EVENT_READ) {
                err = recvAndParseGVCPResponse(socketInfo.sock, socketInfo, gvcpPort);
                if(err == SOCKET_ERROR) {
                    if(failedCount-- < 0) {
                        LOG_WARN("GVCP recvfrom failed!!!");
                        break;
                    }
                }
            }
            if(isValidSocket(socketInfo.sockRecv) && (pollFds[1].revents & SOCKET_POLL_EVENT_READ)) {
                err = recvAndParseGVCPResponse(socketInfo.sockRecv, socketInfo, gvcpPort);
                if(err == SOCKET_ERROR) {
                    if(failedCount-- < 0) {
                        LOG_WARN("GVCP recvfrom failed!!!");
                        break;
                    }
                }
            }
        }
    } while(res > 0);
    // LOG_INFO("finish gvcp discovery {}", sock);
}

bool GVCPClient::sendGVCPForceIP(GVCPSocketInfo socketInfo, std::string mac, const OBNetIpConfig &config) {
    gvcp_forceip_cmd forceIPCmd;
    // gvcp_forceip_ack forceIPAck;

    SOCKADDR_IN destAddr;
    destAddr.sin_family      = AF_INET;
    destAddr.sin_addr.s_addr = INADDR_BROADCAST;  // Broadcast address
    destAddr.sin_port        = htons(runtimeConfig_->getGvcpPort());

    gvcp_cmd_header cmdHeader = {};
    cmdHeader.cMsgKeyCode     = GVCP_KEY_CODE;
    cmdHeader.cFlag           = GVCP_FORCEIP_FLAGS;
    cmdHeader.wCmd            = htons(GVCP_FORCEIP_CMD);
    cmdHeader.wLen            = htons(sizeof(gvcp_forceip_payload));
    cmdHeader.wReqID          = htons(1);

    forceIPCmd.header = cmdHeader;

    gvcp_forceip_payload payload = {};
    sscanf(mac.c_str(), "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", &payload.Mac[2], &payload.Mac[3], &payload.Mac[4], &payload.Mac[5], &payload.Mac[6], &payload.Mac[7]);
    // memcpy(&payload.Mac[2], &discoverAck.payload.Mac[2], 6);

    // IP address that needs to be modified
    // char m_szLocalIp[32];
    // strcpy(m_szLocalIp, config.address);
    // char m_szLocalMask[32];
    // strcpy(m_szLocalMask, config.mask);
    // char m_szLocalGateway[32];
    // strcpy(m_szLocalGateway, config.gateway);

    //*((uint32_t *)&payload.CurIP[12])   = inet_addr(m_szLocalIp);       //last 4 byte
    //*((uint32_t *)&payload.SubMask[12]) = inet_addr(m_szLocalMask);     //last 4 byte
    //*((uint32_t *)&payload.Gateway[12]) = inet_addr(m_szLocalGateway);  //last 4 byte

    memcpy(payload.CurIP + sizeof(payload.CurIP) - 4, config.address, 4);
    memcpy(payload.SubMask + sizeof(payload.SubMask) - 4, config.mask, 4);
    memcpy(payload.Gateway + sizeof(payload.Gateway) - 4, config.gateway, 4);

    forceIPCmd.payload = payload;

    // send data
    int err = sendto(socketInfo.sock, (const char *)&forceIPCmd, sizeof(forceIPCmd), 0, (SOCKADDR *)&destAddr, sizeof(destAddr));
    if(err == SOCKET_ERROR) {
        LOG_TRACE("sendto failed with error: {}", GET_LAST_ERROR());
    }
    const uint8_t FORCEIP_ACK = 0x05;
    int           res;
    int           failedCount = 100;

    do {
        std::vector<SocketPollFd> pollFds = { { socketInfo.sock, SOCKET_POLL_EVENT_READ } };
        if(isValidSocket(socketInfo.sockRecv)) {
            pollFds.push_back({ socketInfo.sockRecv, SOCKET_POLL_EVENT_READ });
        }

        res = waitForSocketEvents(pollFds, 1000);
        if(res > 0) {
            bool pollFailed = false;
            for(const auto &fd: pollFds) {
                if((fd.revents & (SOCKET_POLL_EVENT_ERROR | SOCKET_POLL_EVENT_HANGUP | SOCKET_POLL_EVENT_INVALID)) && !(fd.revents & SOCKET_POLL_EVENT_READ)) {
                    LOG_WARN("GVCP socket poll event error: {}", fd.revents);
                    pollFailed = true;
                    break;
                }
            }
            if(pollFailed) {
                break;
            }
            if(pollFds[0].revents & SOCKET_POLL_EVENT_READ) {
                uint8_t     buffer[1024]{};
                SOCKADDR_IN senderAddr{};
                socklen_t   senderLen = sizeof(senderAddr);

                int recvLen = recvfrom(socketInfo.sock, (char *)buffer, sizeof(buffer), 0, (struct sockaddr *)&senderAddr, &senderLen);
                if(recvLen >= (int)sizeof(gvcp_ack_header)) {
                    gvcp_ack_header *ack = (gvcp_ack_header *)buffer;
                    if(ntohs(ack->wAck) == FORCEIP_ACK && ack->wReqID == forceIPCmd.header.wReqID && ntohs(ack->wStatus) == 0) {
                        std::string ip = inet_ntoa(senderAddr.sin_addr);
                        LOG_TRACE("Received GVCP ForceIP ACK from {}", ip.c_str());
                        return true;
                    }
                }
                else if(failedCount-- < 0) {
                    LOG_WARN("GVCP recvfrom failed on sock");
                    break;
                }
            }
            if(isValidSocket(socketInfo.sockRecv) && (pollFds[1].revents & SOCKET_POLL_EVENT_READ)) {
                uint8_t     buffer[1024]{};
                SOCKADDR_IN senderAddr{};
                socklen_t   senderLen = sizeof(senderAddr);

                int recvLen = recvfrom(socketInfo.sockRecv, (char *)buffer, sizeof(buffer), 0, (struct sockaddr *)&senderAddr, &senderLen);
                if(recvLen >= (int)sizeof(gvcp_ack_header)) {
                    gvcp_ack_header *ack = (gvcp_ack_header *)buffer;

                    if(ntohs(ack->wAck) == FORCEIP_ACK && ack->wReqID == forceIPCmd.header.wReqID) {
                        uint16_t    status = ntohs(ack->wStatus);
                        std::string ipStr  = inet_ntoa(senderAddr.sin_addr);

                        if(status == 0x0000) {
                            // GEV_STATUS_SUCCESS
                            LOG_TRACE("Received GVCP ForceIP ACK from {}, status=0x0000 (SUCCESS)", ipStr.c_str());
                            return true;
                        }
                        else if(status == 0x8003) {
                            // GEV_STATUS_INVALID_ADDRESS
                            LOG_WARN("Received GVCP ForceIP ACK from {}, status=0x8003 (INVALID ADDRESS: IP not acceptable)", ipStr.c_str());
                        }
                        else {
                            LOG_WARN("Received GVCP ForceIP ACK from {}, unknown status=0x{:04x}", ipStr.c_str(), status);
                        }
                    }
                }
                else if(failedCount-- < 0) {
                    LOG_WARN("GVCP recvfrom failed on sockRecv");
                    break;
                }
            }
        }
    } while(res > 0);

    return false;
}

bool GVCPClient::checkAndUpdateSockets() {
    std::vector<GVCPLocalInterfaceInfo> interfaces;
    if(!getLocalInterfaces(interfaces)) {
        // The failure is logged inside getLocalInterfaces(); keep current sockets.
        return false;
    }

    // Entries backed by a current interface or address.
    bool                                present[MAX_SOCKETS] = { false };
    std::vector<GVCPLocalInterfaceInfo> toAdd;

    for(const auto &iface: interfaces) {
        int foundIndex = -1;
        for(int i = 0; i < sockCount_; ++i) {
            if(socketInfos_[i].address == iface.ip) {
                foundIndex = i;
                break;
            }
        }

        if(foundIndex >= 0) {
            present[foundIndex] = true;
            {
                std::lock_guard<std::mutex> actionLock(actionSocketMtx_);
                // Refresh the interface metadata; addresses can change through DHCP, VPN, etc.
                socketInfos_[foundIndex].mac              = iface.mac;
                socketInfos_[foundIndex].netInterfaceName = iface.netInterfaceName;
                socketInfos_[foundIndex].gateway          = iface.gateway;
                socketInfos_[foundIndex].subnetLength     = iface.subnetLength;

                // Retry a receive socket that failed to open at publish time
                // (e.g. fd exhaustion); Windows leaves sockRecv invalid by design.
                if(!isValidSocket(socketInfos_[foundIndex].sockRecv)) {
                    socketInfos_[foundIndex].sockRecv = openClientRecvSocket(socketInfos_[foundIndex].sock);
                }

                if(!isValidSocket(actionSocks_[foundIndex])) {
                    SOCKADDR_IN addr;
                    memset(&addr, 0, sizeof(addr));
                    addr.sin_family = AF_INET;
                    addr.sin_port   = htons(0);
                    if(inet_pton(AF_INET, iface.ip.c_str(), &addr.sin_addr) != 1) {
                        LOG_WARN_INTVL_MS(MAX_LOG_INTERVAL, "invalid local ip address {}", iface.ip);
                    }
                    else {
                        actionSocks_[foundIndex] = openActionSocket(addr);
                    }
                }
            }
            continue;
        }

        toAdd.push_back(iface);
    }

    // Close sockets of disappeared interfaces/addresses and compact the table
    // before adding new ones, so their slots can be reused in this round.
    int writeIndex = 0;
    {
        std::lock_guard<std::mutex> actionLock(actionSocketMtx_);
        for(int i = 0; i < sockCount_; ++i) {
            if(present[i]) {
                if(writeIndex != i) {
                    // Swap is noexcept for GVCPSocketInfo (std::string swap and
                    // SOCKET copy). The destination slot was released by an
                    // earlier absent entry or swap, so the source slot receives
                    // invalid handles. This keeps exactly one owner per
                    // descriptor even if a later log or compaction step throws.
                    std::swap(socketInfos_[writeIndex], socketInfos_[i]);
                    std::swap(actionSocks_[writeIndex], actionSocks_[i]);
                }
                ++writeIndex;
                continue;
            }

            LOG_INFO("removing discovery sockets of vanished address {}, interface:{}", socketInfos_[i].address, socketInfos_[i].netInterfaceName);
            closeSocket(socketInfos_[i].sock);
            closeSocket(socketInfos_[i].sockRecv);
            closeSocket(actionSocks_[i]);
            socketInfos_[i] = GVCPSocketInfo{};
            actionSocks_[i] = INVALID_SOCKET;
        }
        sockCount_       = writeIndex;
        actionSockCount_ = writeIndex;
    }

    for(const auto &iface: toAdd) {
        // getLocalInterfaces() may return the same address twice; the
        // collect/compact/add flow no longer guarantees implicit uniqueness.
        bool duplicate = false;
        for(int i = 0; i < sockCount_; ++i) {
            if(socketInfos_[i].address == iface.ip) {
                duplicate = true;
                break;
            }
        }
        if(duplicate) {
            LOG_DEBUG("ignoring duplicate local address {}", iface.ip);
            continue;
        }
        if(sockCount_ >= MAX_SOCKETS) {
            // A full table persists across rounds; throttle the per-address log.
            LOG_ERROR_INTVL_MS(MAX_LOG_INTERVAL, "socket table is full ({} entries), ignoring new address {}", int(MAX_SOCKETS), iface.ip);
            continue;
        }
        if(addSocketInfo(iface)) {
            LOG_INFO("new ip segment found, ip:{}, mac:{}, interfaceName:{}", iface.ip, iface.mac, iface.netInterfaceName);
        }
    }
    return true;
}

}  // namespace libobsensor
