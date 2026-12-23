#include "device_config.hpp"

#include <memory>
#include <new>
#include "esp_partition.h"
#include "sdkconfig.h"

namespace ct {
namespace {
DeviceConfig settings{};
}

bool loadDeviceConfig() {
    const auto *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
        static_cast<esp_partition_subtype_t>(0x40), "ctconfig");
    if (!part || part->address != 0xe10000 || part->size != DeviceConfig::sectorSize) return false;
    // 原始分区不保证有字符串终止符，也不能占用主任务一半的栈。
    std::unique_ptr<char[]> bytes(new (std::nothrow) char[DeviceConfig::sectorSize]);
    if (!bytes || esp_partition_read(part, 0, bytes.get(), part->size) != ESP_OK) return false;
    constexpr DeviceConfig::Fields defaults{
        CONFIG_CT_WIFI_SSID, CONFIG_CT_WIFI_PASSWORD, CONFIG_CT_SERVER_URL, CONFIG_CT_DEVICE_KEY,
#ifdef CONFIG_CT_ALLOW_HTTP
        "1"
#else
        "0"
#endif
    };
    return settings.parse({bytes.get(), part->size}, defaults);
}

const DeviceConfig &deviceConfig() {
    return settings;
}
} // namespace ct
