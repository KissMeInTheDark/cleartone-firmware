#include <atomic>
#include <cstdio>
#include <cstring>
#include "acoustic.hpp"
#include "board.hpp"
#include "control.hpp"
#include "player.hpp"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace {
using namespace ct;
constexpr char tag[] = "cleartone";
std::atomic_bool detected{}, connected{};
QueueHandle_t targets, reports;

/** 只传递定长状态，无音频指针和会话密钥。 */
struct Report {
    unsigned generation;
    bool listening;
    int gain;
    Playback player;
    Levels input;
};

struct Reply {
    size_t length{};
    char text[128]{};
    bool invalid{};
};

/** 在接收边界拒绝截断、内嵌零字节和超长响应。 */
esp_err_t collect(esp_http_client_event_t *event) {
    if (event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
    auto &reply = *static_cast<Reply *>(event->user_data);
    if (event->data_len < 0 || reply.length + event->data_len >= sizeof(reply.text) ||
        std::memchr(event->data, 0, event->data_len)) {
        reply.invalid = true;
        return ESP_FAIL;
    }
    std::memcpy(reply.text + reply.length, event->data, event->data_len);
    reply.length += event->data_len;
    return ESP_OK;
}

/** 复用控制连接。媒体连接和声学处理完全独立。 */
int exchange(esp_http_client_handle_t client, Reply &reply, const Report &r) {
    const auto &p = r.player;
    const auto &m = r.input;
    char form[512];
    int n = std::snprintf(form, sizeof(form),
        "generation=%u&state=%s&error=%s&bufferedMs=%d&playedMs=%d&retries=%d&underruns=%d"
        "&mic1=%d&mic2=%d&ref=%d&clean=%d&clips=%d&wakes=%d&listening=%d&volume=%d",
        r.generation, p.state, p.error, p.bufferedMs, p.playedMs, p.retries, p.underruns,
        m.mic1, m.mic2, m.ref, m.clean, m.clips, m.wakes, r.listening, r.gain);
    reply = {};
    if (n <= 0 || n >= int(sizeof(form)) || esp_http_client_set_post_field(client, form, n) != ESP_OK ||
        esp_http_client_perform(client) != ESP_OK) return -1;
    const int code = esp_http_client_get_status_code(client);
    if (code != 200) return code;
    Target command{};
    if (reply.invalid || !command.parse(reply.text)) return -2;
    xQueueOverwrite(targets, &command);
    return 200;
}

/** 断网只延迟命令同步。已缓存的数据可继续播放，重连有上限退避。 */
void network(void *) {
    Reply reply{};
    esp_http_client_config_t cfg{};
    cfg.url = CONFIG_CT_SERVER_URL "/api/sync";
    cfg.method = HTTP_METHOD_POST;
    cfg.event_handler = collect;
    cfg.user_data = &reply;
    cfg.timeout_ms = 2500;
    cfg.disable_auto_redirect = true;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    auto client = esp_http_client_init(&cfg);
    if (!client) {
        ESP_LOGE(tag, "Control initialization failed");
        vTaskDelete(nullptr);
        return;
    }
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Authorization", "Bearer " CONFIG_CT_DEVICE_KEY));
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded"));
    int last = 0;
    int delay = 500;
    for (;;) {
        Report r{};
        int status = 0;
        if (!connected) {
            auto err = esp_wifi_connect();
            if (err != ESP_OK && err != ESP_ERR_WIFI_CONN) ESP_LOGW(tag, "Wi-Fi connect=%d", err);
        } else if (xQueuePeek(reports, &r, pdMS_TO_TICKS(200)) == pdTRUE) {
            status = exchange(client, reply, r);
            if (status != 200) esp_http_client_close(client);
        }
        if (last != status) {
            ESP_LOGI(tag, "sync=%d (0 offline, -1 transport, -2 protocol)", status);
            last = status;
        }
        delay = status == 200 ? 500 : std::min(4000, delay * 2);
        vTaskDelay(pdMS_TO_TICKS(delay));
    }
}

/** Wi-Fi 事件中不执行阻塞操作，也不输出 SSID、地址或密钥。 */
void onLink(void *, esp_event_base_t base, int32_t event, void *data) {
    if (base == IP_EVENT && event == IP_EVENT_STA_GOT_IP) connected = true;
    if (base == WIFI_EVENT && event == WIFI_EVENT_STA_DISCONNECTED) {
        connected = false;
        ESP_LOGW(tag, "Wi-Fi disconnected, reason=%d", static_cast<wifi_event_sta_disconnected_t *>(data)->reason);
    }
}

/** 生产默认仅接受 HTTPS，本地隔离实验需单独编译开启 HTTP。 */
bool configured() {
    const char *url = CONFIG_CT_SERVER_URL;
    const char *key = CONFIG_CT_DEVICE_KEY;
    bool tls = std::strncmp(url, "https://", 8) == 0;
    bool allowed = tls;
#ifdef CONFIG_CT_ALLOW_HTTP
    allowed |= std::strncmp(url, "http://", 7) == 0;
#endif
    const size_t skip = tls ? 8 : 7;
    return allowed && std::strlen(url) > skip && std::strlen(url) <= 192 &&
           std::strpbrk(url + skip, "/@?# \r\n\t") == nullptr &&
           std::strlen(key) >= 32 && std::strlen(key) <= 96 &&
           std::strspn(key, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == std::strlen(key) &&
           std::strlen(CONFIG_CT_WIFI_SSID) > 0 && std::strlen(CONFIG_CT_WIFI_SSID) <= 32 &&
           std::strlen(CONFIG_CT_WIFI_PASSWORD) <= 63;
}

void startNetwork() {
    if (!configured()) {
        ESP_LOGW(tag, "Offline acoustic mode: check local settings");
        return;
    }
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_sta() ? ESP_OK : ESP_ERR_NO_MEM);
    esp_log_level_set("wifi", ESP_LOG_ERROR);
    esp_log_level_set("esp_netif_handlers", ESP_LOG_ERROR);
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, onLink, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onLink, nullptr));
    wifi_config_t station{};
    std::memcpy(station.sta.ssid, CONFIG_CT_WIFI_SSID, std::min(sizeof(station.sta.ssid), std::strlen(CONFIG_CT_WIFI_SSID)));
    std::memcpy(station.sta.password, CONFIG_CT_WIFI_PASSWORD,
                std::min(sizeof(station.sta.password), std::strlen(CONFIG_CT_WIFI_PASSWORD)));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &station));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    if (std::strncmp(CONFIG_CT_SERVER_URL, "https://", 8) == 0) {
        esp_sntp_config_t clock = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        ESP_ERROR_CHECK(esp_netif_sntp_init(&clock));
    }
    ESP_ERROR_CHECK(xTaskCreate(network, "control-net", 10240, nullptr, 3, nullptr) == pdPASS ?
                    ESP_OK : ESP_ERR_NO_MEM);
}

/** 只有识别器确认才进入四秒收听窗口。暂停或停止不会被窗口超时撤销。 */
void controls(void *) {
    Controls c;
    int gain = -1;
    unsigned previous = 0, held = 0;
    int64_t next = 0;
    for (;;) {
        const auto now = esp_timer_get_time();
        if (detected.exchange(false)) c.wake(now);
        Target target{};
        if (xQueueReceive(targets, &target, 0) == pdTRUE && c.update(target)) {
            setPaused(c.hold(now));
            selectTrack(target.id, target.generation);
            ESP_LOGI(tag, "target generation=%u play=%u", target.generation, target.play);
        }
        unsigned keys = buttons();
        if (keys == previous) {
            c.key(keys & ~held);
            held = keys;
        }
        previous = keys;
        setPaused(c.hold(now));
        if (gain != c.gain) volume(gain = c.gain);
        Report report{c.desired.generation, c.listening(now), gain, playback(), levels()};
        xQueueOverwrite(reports, &report);
        if (now >= next) {
            const auto &m = report.input;
            const auto &p = report.player;
            ESP_LOGI(tag, "mic=%d/%d ref=%d clean=%d clips=%d wakes=%d state=%s cause=%s "
                     "buffer_ms=%d position_ms=%d retries=%d gaps=%d heap_min=%u",
                     m.mic1, m.mic2, m.ref, m.clean, m.clips, m.wakes, p.state, p.error,
                     p.bufferedMs, p.playedMs, p.retries, p.underruns, unsigned(esp_get_minimum_free_heap_size()));
            next = now + 5000000;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
} // namespace

extern "C" void app_main() {
    targets = xQueueCreate(1, sizeof(ct::Target));
    reports = xQueueCreate(1, sizeof(Report));
    ESP_ERROR_CHECK(targets && reports ? ESP_OK : ESP_ERR_NO_MEM);
    ct::initBoard();
    ct::startPlayer();
    ct::startAcoustic([] { detected = true; });
    ESP_ERROR_CHECK(xTaskCreate(controls, "control", 5120, nullptr, 7, nullptr) == pdPASS ?
                    ESP_OK : ESP_ERR_NO_MEM);
    startNetwork();
}
