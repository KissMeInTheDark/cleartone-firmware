#include "../main/device_config.hpp"

#include <cassert>
#include <string>

using ct::DeviceConfig;

namespace {
const std::string token(32, 'x');
const DeviceConfig::Fields fallback{"fallback", "", "https://fallback.invalid", token, "0"};

/** 只构造内存中的测试扇区，所有地址为保留示例或虚构主机名。 */
std::string sector(std::string text) {
    assert(text.size() <= DeviceConfig::sectorSize);
    text.resize(DeviceConfig::sectorSize, '\xff');
    return text;
}

/** 生成五个字段完整的本地配置，便于单独改变某个边界条件。 */
std::string ini(std::string url = "https://audio.invalid", std::string allow = "0",
                std::string name = "test", std::string password = "", std::string key = token) {
    return "[cleartone]\nssid=" + name + "\npassword=" + password + "\nserver_url=" + url +
           "\ndevice_key=" + key + "\nallow_http=" + allow;
}
} // namespace

/** 验证全空白回退、非空优先、损坏拒绝和字段原样保留。 */
int main() {
    DeviceConfig cfg;
    assert(!cfg.parse(sector(""), {}));
    assert(cfg.parse(sector(""), fallback));
    assert(std::string(cfg.ssid) == "fallback");
    assert(!cfg.parse(std::string(4095, '\xff'), fallback));
    assert(!cfg.parse(std::string(4097, '\xff'), fallback));

    const std::string bom = "\xef\xbb\xbf[cleartone]\r\nallow_http=1\r\nssid= 客厅=一 \r\n"
                            "server_url=http://speaker-1:8080\r\npassword= a=b;c#d \r\ndevice_key=";
    assert(cfg.parse(sector(bom + token + "_-\r\n"), fallback));
    assert(std::string(cfg.ssid) == " 客厅=一 " && std::string(cfg.password) == " a=b;c#d ");
    assert(std::string(cfg.serverUrl) == "http://speaker-1:8080");
    assert(std::string(cfg.authorization) == "Bearer " + token + "_-");
    assert(cfg.parse(sector(ini("http://192.0.2.1:65535", "1") + "\n"), {}));
    assert(cfg.parse(sector(ini("https://a.b.invalid:1", "1")), {}));
    assert(cfg.parse(sector(ini()), {}));
    assert(std::string(cfg.password).empty());

    const std::string longest = "https://" + std::string(63, 'a') + "." + std::string(63, 'b') +
                                "." + std::string(48, 'c') + ".invalid";
    assert(longest.size() == 192);
    assert(cfg.parse(sector(ini(longest, "0", std::string(32, 's'), std::string(63, 'p'),
                                std::string(96, 'k'))), {}));
    assert(std::strlen(cfg.ssid) == 32 && std::strlen(cfg.password) == 63);
    assert(std::strlen(cfg.authorization) == 103 && std::string(cfg.serverUrl) == longest);

    // 即使编译期有合法配置，损坏的设备配置也不能退回另一台服务器。
    const auto reject = [&](const std::string &text) {
        assert(!cfg.parse(sector(text), fallback));
        assert(!cfg.ssid[0] && !cfg.password[0] && !cfg.serverUrl[0] && !cfg.authorization[0]);
    };
    reject(std::string(4096, 'a'));
    reject(std::string(4095, 'a'));
    reject(ini() + "\nssid=duplicate");
    reject(ini() + "\npassword=");
    reject(ini() + "\nextra=1");
    reject(ini() + "\n\n");
    reject(ini() + "\r");
    reject(ini() + '\0');
    reject(ini() + "\xff\xffx");
    reject(ini().substr(0, ini().find("\nallow_http")));
    reject(" " + ini());
    reject(ini("http://audio.invalid"));
    reject(ini(longest + "a"));
    reject(ini(longest, "2"));
    reject(ini(longest, "0", ""));
    reject(ini(longest, "0", std::string(33, 's')));
    reject(ini(longest, "0", "s", std::string(64, 'p')));
    reject(ini(longest, "0", "s", "", std::string(31, 'k')));
    reject(ini(longest, "0", "s", "", std::string(97, 'k')));
    reject(ini(longest, "0", "s", "", token + "\rInjected: x"));
    reject(ini(longest, "0", "s", "", token + "/"));
    reject(ini(longest, "0", std::string("a\0b", 3)));
    for (auto bad : {"\xc0\x80", "\xe0\x80\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80",
                     "\xe4\xb8", "\x80", "a\rb", "a\nb"}) {
        reject(ini(longest, "0", "s", bad));
    }
    for (auto bad : {"", "https://", "ftp://a", "https://a/", "https://a/path", "https://a?b",
                     "https://a#b", "https://user:pass@a", "https://a\\b", "https://a%2fb",
                     "https://a b", "https://a:", "https://a:0", "https://a:65536", "https://a:1x",
                     "https://a:+1", "https://a:1:2", "https://a..b", "https://-a", "https://a-.b",
                     "https://a.", "https://[::1]", "https://192.0.2", "https://192.0.2.256",
                     "https://192.0.2.01", "https://a\rInjected: x"}) {
        reject(ini(bad, "1"));
    }
}
