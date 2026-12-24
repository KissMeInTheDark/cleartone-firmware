#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include "acoustic.hpp"
#include "board.hpp"
#include "control.hpp"
#include "device_config.hpp"
#include "player.hpp"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace {
using namespace ct;
constexpr char tag[] = "cleartone";
std::atomic_bool detected{}, connected{};
QueueHandle_t targets, reports;

/** 只传递定长状态，无音频指针和会话密钥。 */
struct Report {
    SyncVersion applied;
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

/** 客户端保留表单和回调指针，缓冲区与网络任务同寿命。 */
struct SyncExchange {
    char form[512]{};
    Reply reply{};
    SyncVersion header{}, received{};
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
int exchange(esp_http_client_handle_t client, SyncExchange &sync, const Report &r) {
    const auto &p = r.player;
    const auto &m = r.input;
    // 首次尚未应用目标时不带等待头。后续只在版本变化时让客户端重新分配头值。
    if (r.applied != sync.header) {
        char value[33];
        r.applied.format(value);
        if (esp_http_client_set_header(client, "X-ClearTone-Wait", value) != ESP_OK) return -1;
        sync.header = r.applied;
    }
    auto &form = sync.form;
    auto &reply = sync.reply;
    int n = std::snprintf(form, sizeof(form),
        "generation=%u&state=%s&error=%s&bufferedMs=%d&playedMs=%d&retries=%d&underruns=%d"
        "&mic1=%d&mic2=%d&ref=%d&clean=%d&clips=%d&wakes=%d&listening=%d&volume=%d",
        r.applied.generation, p.state, p.error, p.bufferedMs, p.playedMs, p.retries, p.underruns,
        m.mic1, m.mic2, m.ref, m.clean, m.clips, m.wakes, r.listening, r.gain);
    reply = {};
    if (n <= 0 || n >= int(sizeof(form)) || esp_http_client_set_post_field(client, form, n) != ESP_OK ||
        esp_http_client_perform(client) != ESP_OK) return -1;
    const int code = esp_http_client_get_status_code(client);
    if (code != 200) return code;
    Target command{};
    if (reply.invalid || !command.parse(reply.text)) return -2;
    sync.received = command.version();
    xQueueOverwrite(targets, &command);
    return 200;
}

/** 断网只延迟命令同步。已缓存的数据可继续播放，重连有上限退避。 */
void network(void *) {
    SyncExchange sync{};
    SyncSchedule schedule{};
    const auto &device = deviceConfig();
    char url[sizeof(device.serverUrl) + sizeof("/api/sync") - 1];
    std::snprintf(url, sizeof(url), "%s/api/sync", device.serverUrl);
    esp_http_client_config_t cfg{};
    cfg.url = url;
    cfg.method = HTTP_METHOD_POST;
    cfg.event_handler = collect;
    cfg.user_data = &sync.reply;
    cfg.timeout_ms = 2500;
    cfg.disable_auto_redirect = true;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    auto client = esp_http_client_init(&cfg);
    if (!client) {
        ESP_LOGE(tag, "Control initialization failed");
        vTaskDelete(nullptr);
        return;
    }
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Authorization", device.authorization));
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded"));
    ESP_LOGI(tag, "control wait enabled, period_ms=%d", SyncSchedule::periodMs);
    int last = 0;
    for (;;) {
        const int64_t start = esp_timer_get_time();
        Report r{};
        int status = 0;
        if (!connected) {
            auto err = esp_wifi_connect();
            if (err != ESP_OK && err != ESP_ERR_WIFI_CONN) ESP_LOGW(tag, "Wi-Fi connect=%d", err);
        } else if (xQueuePeek(reports, &r, pdMS_TO_TICKS(200)) == pdTRUE) {
            status = exchange(client, sync, r);
            if (status != 200) esp_http_client_close(client);
        }
        if (last != status) {
            ESP_LOGI(tag, "sync=%d (0 offline, -1 transport, -2 protocol)", status);
            last = status;
        }
        const int64_t elapsedMs = (esp_timer_get_time() - start) / 1000;
        const int delay = schedule.delayMs(status, r.applied, sync.received, elapsedMs);
        vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(delay)));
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

/** 低优先级采样无线质量与资源余量。只输出计数，不打印网络标识、凭据或录音。 */
void monitorRadio(void *) {
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    static TaskStatus_t stats[48];
    uint64_t previousIdle[2] = {};
    int64_t previous = 0;
#endif
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        wifi_ap_record_t ap{};
        bool joined = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
        // 旧的本机 sdkconfig 可能未开启运行统计。无基线时用 -1 表示不可用。
        int busy[2] = {-1, -1};
        unsigned count = 0;
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
        const auto now = esp_timer_get_time();
        count = uxTaskGetSystemState(stats, 48, nullptr);
        for (int core = 0; core != 2; ++core) {
            const auto idle = xTaskGetIdleTaskHandleForCore(core);
            for (unsigned i = 0; i < count; ++i) {
                if (stats[i].xHandle != idle) continue;
                uint64_t us = stats[i].ulRunTimeCounter;
                if (previous && us >= previousIdle[core]) {
                    busy[core] = std::clamp(1000 - int((us - previousIdle[core]) * 1000 / (now - previous)), 0, 1000);
                }
                previousIdle[core] = us;
                break;
            }
        }
        previous = count ? now : 0;
#endif
        ESP_LOGI(tag, "radio ch=%d rssi=%d cpu0=%d cpu1=%d tasks=%u int_free=%u int_total=%u ext_free=%u ext_total=%u",
                 joined ? int(ap.primary) : 0, joined ? int(ap.rssi) : -127,
                 busy[0], busy[1], count,
                 unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                 unsigned(heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                 unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
                 unsigned(heap_caps_get_total_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    }
}

/** 仅在整套配置校验成功后初始化网络，凭据只交给内存中的 Wi-Fi 配置。 */
void startNetwork() {
    const auto &device = deviceConfig();
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_sta() ? ESP_OK : ESP_ERR_NO_MEM);
    // DNS 和 HTTP 库在连接失败时也可能打印主机名或 URL。
    for (auto name : {"wifi", "esp_netif_handlers", "HTTP_CLIENT", "esp-tls", "esp-tls-mbedtls", "transport_base"})
        esp_log_level_set(name, ESP_LOG_NONE);
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, onLink, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onLink, nullptr));
    wifi_config_t station{};
    // 同名接入点可能跨信道，扫描完成后再按信号强度选择。
    station.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    station.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    std::memcpy(station.sta.ssid, device.ssid, std::strlen(device.ssid));
    std::memcpy(station.sta.password, device.password, std::strlen(device.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &station));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(xTaskCreate(monitorRadio, "rf-monitor", 4096, nullptr, 1, nullptr) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    if (std::strncmp(device.serverUrl, "https://", 8) == 0) {
        esp_sntp_config_t clock = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        ESP_ERROR_CHECK(esp_netif_sntp_init(&clock));
    }
    ESP_ERROR_CHECK(xTaskCreate(network, "control-net", 10240, nullptr, 3, nullptr) == pdPASS ?
                    ESP_OK : ESP_ERR_NO_MEM);
}

/** 只有识别器确认才进入四秒收听窗口。暂停或停止不会被窗口超时撤销。 */
void controls(void *) {
    Controls c;
    int output = 0;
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
        // 离线检测只运行静音帧，既没有远端目标也不能开启功放。
        if (c.desired.generation) setPaused(c.hold(now));
        const int gain = c.speakerGain(now);
        if (output != gain) volume(output = gain);
        Report report{c.desired.version(), c.listening(now), c.gain, playback(), levels()};
        xQueueOverwrite(reports, &report);
        if (now >= next) {
            const auto &m = report.input;
            const auto &p = report.player;
            ESP_LOGI(tag, "mic=%d/%d ref=%d clean=%d clips=%d wakes=%d state=%s cause=%s "
                     "buffer_ms=%d position_ms=%d retries=%d gaps=%d output=%d heap_min=%u",
                     m.mic1, m.mic2, m.ref, m.clean, m.clips, m.wakes, p.state, p.error,
                     p.bufferedMs, p.playedMs, p.retries, p.underruns, output, unsigned(esp_get_minimum_free_heap_size()));
            ESP_LOGI(tag, "rx_blocks=%u discarded=%u dma_lost=%u max_us(read/filter/feed)=%u/%u/%u "
                     "internal_min=%u internal_largest=%u",
                     m.blocks, m.discarded, m.drops, m.readUs, m.filterUs, m.feedUs,
                     unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                     unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
            next = now + 5000000;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
} // namespace

extern "C" void app_main() {
    const bool configured = ct::loadDeviceConfig();
    targets = xQueueCreate(1, sizeof(ct::Target));
    reports = xQueueCreate(1, sizeof(Report));
    ESP_ERROR_CHECK(targets && reports ? ESP_OK : ESP_ERR_NO_MEM);
    ct::initBoard();
    ct::startPlayer(configured);
    ct::startAcoustic([] { detected = true; });
    ESP_ERROR_CHECK(xTaskCreate(controls, "control", 5120, nullptr, 7, nullptr) == pdPASS ?
                    ESP_OK : ESP_ERR_NO_MEM);
    if (configured) startNetwork();
    else ESP_LOGW(tag, "Offline acoustic mode: check local settings");
}
