#pragma once

#include <array>
#include <charconv>
#include <cstring>
#include <string_view>

namespace ct {
/** 只在启动时加载一次，所有网络任务共用同一份已校验的配置。 */
struct DeviceConfig {
    static constexpr size_t sectorSize = 4096;
    char ssid[33]{};
    char password[64]{};
    char serverUrl[193]{};
    char authorization[sizeof("Bearer ") + 96]{};

    using Fields = std::array<std::string_view, 5>;

    /** 仅全 FF 的完整分区使用编译期配置。解析失败清空输出，禁止混用两套凭据。 */
    bool parse(std::string_view sector, const Fields &defaults) {
        *this = {};
        if (sector.size() != sectorSize) return false;
        const auto end = sector.find_last_not_of('\xff');
        Fields fields{};
        if (end == sector.npos) fields = defaults;
        else if (end == sectorSize - 1 || !readFields(sector.substr(0, end + 1), fields)) return false;

        const auto &[name, pass, url, key, http] = fields;
        if (name.empty() || name.size() >= sizeof(ssid) || pass.size() >= sizeof(password) ||
            !validText(name) || !validText(pass) || (http != "0" && http != "1") ||
            url.size() >= sizeof(serverUrl) || !validOrigin(url, http == "1") ||
            key.size() < 32 || key.size() > 96 ||
            key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != key.npos) {
            return false;
        }
        std::memcpy(ssid, name.data(), name.size());
        if (!pass.empty()) std::memcpy(password, pass.data(), pass.size());
        std::memcpy(serverUrl, url.data(), url.size());
        std::memcpy(authorization, "Bearer ", 7);
        std::memcpy(authorization + 7, key.data(), key.size());
        return true;
    }

private:
    /** 只剥离文件开头的 BOM 和行尾 CRLF，保留等号之后的全部值。 */
    static bool readFields(std::string_view text, Fields &fields) {
        constexpr Fields names{"ssid", "password", "server_url", "device_key", "allow_http"};
        if (text.substr(0, 3) == "\xef\xbb\xbf") text.remove_prefix(3);
        unsigned seen = 0;
        bool first = true;
        while (!text.empty()) {
            const auto nl = text.find('\n');
            auto line = text.substr(0, nl);
            if (nl != text.npos && !line.empty() && line.back() == '\r') line.remove_suffix(1);
            text = nl == text.npos ? std::string_view{} : text.substr(nl + 1);
            if (first) {
                if (line != "[cleartone]") return false;
                first = false;
                continue;
            }
            const auto eq = line.find('=');
            if (eq == line.npos) return false;
            size_t i = 0;
            while (i < names.size() && names[i] != line.substr(0, eq)) ++i;
            if (i == names.size() || (seen & (1u << i))) return false;
            fields[i] = line.substr(eq + 1);
            seen |= 1u << i;
        }
        return seen == (1u << names.size()) - 1;
    }

    /** 检查 Wi-Fi 文本的 UTF-8 标量值，拒绝截断、非最短编码、代理项和内嵌换行。 */
    static bool validText(std::string_view text) {
        if (text.find_first_of("\0\r\n", 0, 3) != text.npos) return false;
        while (!text.empty()) {
            const unsigned char lead = text.front();
            text.remove_prefix(1);
            if (lead < 0x80) continue;
            if (lead < 0xc2 || lead > 0xf4 || text.empty()) return false;
            const unsigned char second = text.front();
            if ((lead == 0xe0 && second < 0xa0) || (lead == 0xed && second > 0x9f) ||
                (lead == 0xf0 && second < 0x90) || (lead == 0xf4 && second > 0x8f)) return false;
            const size_t count = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
            if (text.size() < count) return false;
            for (size_t i = 0; i < count; ++i) {
                if ((text[i] & 0xc0) != 0x80) return false;
            }
            text.remove_prefix(count);
        }
        return true;
    }

    /** 只接受协议、主机和可选端口，阻止凭据、路径、转义和查询串改变请求目标。 */
    static bool validOrigin(std::string_view url, bool allowHttp) {
        if (url.substr(0, 8) == "https://") url.remove_prefix(8);
        else if (allowHttp && url.substr(0, 7) == "http://") url.remove_prefix(7);
        else return false;

        const auto colon = url.find(':');
        if (colon != url.npos) {
            unsigned port = 0;
            const auto end = url.data() + url.size();
            const auto result = std::from_chars(url.data() + colon + 1, end, port);
            if (result.ec != std::errc{} || result.ptr != end || !port || port > 65535) return false;
            url = url.substr(0, colon);
        }
        if (url.empty() || url.back() == '.') return false;
        const bool numeric = url.find_first_not_of("0123456789.") == url.npos;
        int parts = 0;
        while (!url.empty()) {
            const auto dot = url.find('.');
            const auto label = url.substr(0, dot);
            if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-' ||
                label.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") != label.npos)
                return false;
            if (numeric && (label.size() > 3 || (label.size() > 1 && label.front() == '0') ||
                            (label.size() == 3 && label > "255"))) return false;
            ++parts;
            if (dot == url.npos) break;
            url.remove_prefix(dot + 1);
        }
        return !numeric || parts == 4;
    }
};

/** 启动时读取独立配置分区，读取或校验失败时保持离线。 */
bool loadDeviceConfig();

/** 获取控制与媒体任务共用的只读配置。 */
const DeviceConfig &deviceConfig();
} // namespace ct
