#ifndef ORBBLE_LINUX_DIRECT_GATT_H_
#define ORBBLE_LINUX_DIRECT_GATT_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>

namespace OrbBle {
namespace LinuxDirect {

enum class AddressType {
    Public,
    Random,
};

struct CharacteristicInfo {
    std::string service_uuid;
    std::string characteristic_uuid;
    uint8_t properties = 0;
};

class Error : public std::runtime_error {
  public:
    explicit Error(const std::string& message) : std::runtime_error(message) {}
};

class Connection {
  public:
    struct CharacteristicHandle {
        std::string service_uuid;
        std::string characteristic_uuid;
        uint16_t value_handle = 0;
        uint8_t properties = 0;
    };

    Connection() = default;
    ~Connection();

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    Connection(Connection&& other) noexcept;
    Connection& operator=(Connection&& other) noexcept;

    void connect(const std::string& address, const std::vector<AddressType>& address_types, int timeout_ms);
    void disconnect() noexcept;

    bool is_connected() const noexcept;
    uint16_t att_mtu() const noexcept;
    uint16_t payload_mtu() const noexcept;
    const std::string& address() const noexcept;
    AddressType address_type() const noexcept;

    std::vector<CharacteristicInfo> characteristics() const;
    std::vector<uint8_t> read(const std::string& service_uuid, const std::string& characteristic_uuid,
                              int timeout_ms);
    void write_request(const std::string& service_uuid, const std::string& characteristic_uuid,
                       const uint8_t* data, size_t data_size, int timeout_ms);
    void write_command(const std::string& service_uuid, const std::string& characteristic_uuid,
                       const uint8_t* data, size_t data_size, int timeout_ms);

    /* Enables Notify or Indicate through the characteristic CCCD. */
    void subscribe(const std::string& service_uuid, const std::string& characteristic_uuid, int timeout_ms);
    std::vector<uint8_t> wait_for_notification(const std::string& service_uuid,
                                               const std::string& characteristic_uuid, int timeout_ms);
    void unsubscribe(const std::string& service_uuid, const std::string& characteristic_uuid, int timeout_ms);

 private:
    struct Subscription {
        std::string service_uuid;
        std::string characteristic_uuid;
        uint16_t value_handle = 0;
        uint16_t cccd_handle = 0;
    };

    struct PendingNotification {
        uint16_t value_handle = 0;
        std::vector<uint8_t> payload;
    };

    void exchange_mtu(int timeout_ms);
    void load_cached_characteristics();
    void save_cached_characteristics() const noexcept;
    void discover_protocol_characteristic(int timeout_ms);
    void discover_characteristic(const std::string& service_uuid, const std::string& characteristic_uuid,
                                 int timeout_ms);
    const CharacteristicHandle& rediscover_characteristic(const std::string& service_uuid,
                                                          const std::string& characteristic_uuid, int timeout_ms);
    const CharacteristicHandle& find_characteristic(const std::string& service_uuid,
                                                    const std::string& characteristic_uuid) const;
    const CharacteristicHandle& find_or_discover_characteristic(const std::string& service_uuid,
                                                                const std::string& characteristic_uuid,
                                                                int timeout_ms);
    bool dispatch_notification(const std::vector<uint8_t>& pdu, int timeout_ms);
    bool take_pending_notification(uint16_t value_handle, std::vector<uint8_t>* payload);
    void discard_pending_notifications(uint16_t value_handle);

    int fd_ = -1;
    uint16_t att_mtu_ = 23;
    std::string address_;
    AddressType address_type_ = AddressType::Public;
    std::vector<CharacteristicHandle> characteristics_;
    std::vector<Subscription> subscriptions_;
    std::deque<PendingNotification> pending_notifications_;
};

const char* AddressTypeName(AddressType address_type) noexcept;

}  // namespace LinuxDirect
}  // namespace OrbBle

#endif
