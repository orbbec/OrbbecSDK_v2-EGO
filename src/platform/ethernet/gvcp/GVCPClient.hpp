// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once
#include "libobsensor/h/ObTypes.h"
#include "ethernet/socket/SocketTypes.hpp"
#include "common/DeviceSeriesInfo.hpp"
#include "GVCPTypes.hpp"
#include "GVCPRuntimeConfig.hpp"
#include <vector>
#include <string>
#include <mutex>

namespace libobsensor {

struct GVCPDeviceInfo {
    std::string netInterfaceName  = "unknown";
    std::string localIp           = "unknown";
    std::string localMac          = "unknown";
    std::string localGateway      = "unknown";
    uint8_t     localSubnetLength = 0;
    std::string mac               = "unknown";
    std::string ip                = "unknown";
    std::string mask              = "unknown";
    std::string gateway           = "unknown";
    std::string sn                = "unknown";
    std::string name              = "unknown";
    uint32_t    pid               = 0;
    uint32_t    vid               = 0;
    std::string devVersion        = "0.0.0.0";
    uint32_t    curIpConfig       = 0;
    std::string userName          = "unknown";
    // std::string manufacturer = "";

    virtual bool operator==(const GVCPDeviceInfo &other) const {
        return other.mac == mac && other.sn == sn && other.ip == ip && other.localIp == localIp;
    }
    virtual ~GVCPDeviceInfo() {}
};

struct GVCPSocketInfo {
    std::string mac              = "unknown";
    std::string address          = "unknown";
    std::string netInterfaceName = "unknown";
    std::string gateway          = "unknown";
    uint8_t     subnetLength     = 0;
    SOCKET      sock             = INVALID_SOCKET;
    SOCKET      sockRecv         = INVALID_SOCKET;
};

/**
 * @brief Snapshot of a local IPv4 network interface.
 *
 * Holds the interface metadata only (address, MAC, gateway, subnet) and owns
 * no sockets. GVCPClient::getLocalInterfaces() fills it, and
 * GVCPClient::addSocketInfo() uses it to create the discovery sockets for that
 * interface.
 */
struct GVCPLocalInterfaceInfo {
    std::string mac              = "unknown";
    std::string ip               = "unknown";
    std::string netInterfaceName = "unknown";
    std::string gateway          = "unknown";
    uint8_t     subnetLength     = 0;
};

class GVCPClient {
public:
    GVCPClient();
    ~GVCPClient();

    // Returns the previous device list if discovery fails.
    std::vector<GVCPDeviceInfo> queryNetDeviceList();
    bool                        forceIpConfig(std::string macAddress, const OBNetIpConfig &config);
    bool                        sendActionCommand(uint32_t deviceKey, uint32_t groupKey, uint32_t groupMask,
                                                 const std::string &destIp, uint64_t scheduledTime);

private:
    // 64 keeps container/VPN-heavy hosts below the table limit while keeping
    // the worst case at 64 * 3 = 192 discovery sockets, well within typical
    // per-process descriptor budgets (poll() itself has no FD_SETSIZE limit).
    static constexpr int MAX_SOCKETS = 64;

    static bool isValidSocket(SOCKET sock) {
        return sock != INVALID_SOCKET;
    }
    static void closeSocket(SOCKET sock) {
        if(isValidSocket(sock)) {
            closesocket(sock);
        }
    }

    /**
     * @brief Enumerates local IPv4 interface metadata (sockets are opened by
     * addSocketInfo()).
     *
     * Enumeration failure is an expected, retryable condition reported by the
     * return value: false means the reason was logged here and the output is
     * empty, so the caller must skip reconciliation; true with an empty list
     * means the host really has no usable address.
     */
    bool getLocalInterfaces(std::vector<GVCPLocalInterfaceInfo> &interfaces);

    int    openClientSockets();
    void   closeClientSockets();

    /**
     * @brief Creates and publishes the discovery sockets for one local interface.
     *
     * Expected socket failures return false; a standard exception closes the
     * sockets created for this interface before rethrowing.
     */
    bool   addSocketInfo(const GVCPLocalInterfaceInfo &iface);
    SOCKET openClientSocket(SOCKADDR_IN addr);
    SOCKET openActionSocket(SOCKADDR_IN addr);
    /**
     * @brief receive parse gvcp response
     *
     * @param[in] socketInfo socket info
     *
     * @return < 0: error
     *         other: device count
     */
    int  recvAndParseGVCPResponse(SOCKET sock, const GVCPSocketInfo &socketInfo, uint16_t dstPort);
    void sendGVCPDiscovery(GVCPSocketInfo socketInfo);
    bool sendGVCPForceIP(GVCPSocketInfo socketInfo, std::string mac, const OBNetIpConfig &config);

#if defined(__APPLE__)
    const uint8_t *getMACAddress(struct ifaddrs *ifap, const char *interface_name);
#endif

    //
    bool checkAndUpdateSockets();

    SOCKET openClientRecvSocket(SOCKET srcSock);

private:
    GVCPSocketInfo              socketInfos_[MAX_SOCKETS];
    SOCKET                      actionSocks_[MAX_SOCKETS];
    int                         actionSockCount_ = 0;
    int                         sockCount_       = 0;
    std::mutex                  actionSocketMtx_;
    std::vector<GVCPDeviceInfo> devInfoList_;
    std::mutex                  queryMtx_;
    std::mutex                  devInfoListMtx_;

    std::shared_ptr<GVCPRuntimeConfig> runtimeConfig_;
};

}  // namespace libobsensor
