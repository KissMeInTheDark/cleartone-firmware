#include "player.hpp"
#include "board.hpp"
#include "device_config.hpp"
#include "stream_policy.hpp"

#include <mutex>
#include <strings.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_opus_dec.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace ct {
namespace {
using namespace stream;

constexpr char tag[] = "player";
std::mutex guard;
uint8_t *storage;
void *decoder;
TaskHandle_t fetcher;
bool paused;
const char *initError;

Session session;

/** 把响应头与本次请求绑定，不接受多个实体标签或多个范围。 */
struct Headers {
    char etag[67] = {};
    char range[64] = {};
    bool seenTag = false;
    bool matched = false;
    bool seenRange = false;
};

esp_err_t onHeader(esp_http_client_event_t *event) {
    if (event->event_id != HTTP_EVENT_ON_HEADER) return ESP_OK;
    auto &h = *static_cast<Headers *>(event->user_data);
    if (!strcasecmp(event->header_key, "ETag")) {
        h.matched = !h.seenTag && !std::strcmp(h.etag, event->header_value);
        h.seenTag = true;
    } else if (!strcasecmp(event->header_key, "Content-Range")) {
        const size_t len = std::strlen(event->header_value);
        if (!h.seenRange && len < sizeof(h.range)) std::memcpy(h.range, event->header_value, len + 1);
        else h.range[0] = 0;
        h.seenRange = true;
    }
    return ESP_OK;
}

/** 只在整包入队后更新断点。连接中断会丢弃本次请求尚未凑齐的字节。 */
Result receive(esp_http_client_handle_t client, const Session &request, int total) {
    alignas(4) uint8_t packet[packetBytes];
    int filled = 0;
    int burst = 0;
    for (;;) {
        bool full;
        {
            std::lock_guard lock(guard);
            if (!session.current(request.epoch)) return {};
            session.queue.total = total;
            if (session.queue.complete()) return {};
            full = session.queue.size() == capacity;
        }
        if (full) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
            continue;
        }
        const int count = esp_http_client_read(client, reinterpret_cast<char *>(packet + filled),
                                               packetBytes - filled);
        if (count <= 0) return {"read", true};
        filled += count;
        if (filled < packetBytes) continue;
        bool first, yieldCpu;
        {
            std::lock_guard lock(guard);
            if (!session.current(request.epoch)) return {};
            first = !session.queue.received;
            if (!session.queue.push(storage, packet)) return {"queue"};
            session.error = {};
            yieldCpu = session.queue.shouldYield(burst);
        }
        // 在锁外让出一帧的时间，避免高速预取挤占采集和空闲任务。
        if (yieldCpu) vTaskDelay(pdMS_TO_TICKS(packetMs));
        if (first) {
            ESP_LOGI(tag, "gen=%u first_packet_ms=%lld", request.generation,
                     (long long)((esp_timer_get_time() - request.selectedUs) / 1000));
        }
        filled = 0;
    }
}

/** 每次重连都重新验证实体，拒绝把完整响应或其他版本拼入现有队列。 */
Result download(const Session &request) {
    const auto &device = deviceConfig();
    char url[sizeof(device.serverUrl) + sizeof("/api/media/") - 1 + 64];
    std::snprintf(url, sizeof(url), "%s/api/media/%s", device.serverUrl, request.id);
    Headers headers;
    std::snprintf(headers.etag, sizeof(headers.etag), "\"%s\"", request.id);
    esp_http_client_config_t config{};
    config.url = url;
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = 2500;
    config.disable_auto_redirect = true;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = onHeader;
    config.user_data = &headers;
    auto client = esp_http_client_init(&config);
    if (!client) return {"http_init"};
    struct Cleanup {
        esp_http_client_handle_t handle;
        ~Cleanup() { esp_http_client_cleanup(handle); }
    } cleanup{client};

    if (esp_http_client_set_header(client, "Authorization", device.authorization) != ESP_OK)
        return {"http_header"};
    const int64_t offset = request.queue.offset();
    if (offset) {
        char range[32];
        std::snprintf(range, sizeof(range), "bytes=%lld-", (long long)offset);
        if (esp_http_client_set_header(client, "Range", range) != ESP_OK ||
            esp_http_client_set_header(client, "If-Range", headers.etag) != ESP_OK)
            return {"http_header"};
    }
    if (esp_http_client_open(client, 0) != ESP_OK) return {"connect", true};
    const int64_t length = esp_http_client_fetch_headers(client);
    if (length < 0) return {"headers", true};
    int total = request.queue.total;
    auto result = validate(esp_http_client_get_status_code(client), length,
                           esp_http_client_is_chunked_response(client), headers.matched,
                           headers.seenRange ? headers.range : nullptr, offset, total);
    if (result.reason) return result;
    return receive(client, request, total);
}

/** 网络故障不影响已入队的音频。退避可由切歌通知立即唤醒。 */
void fetchTask(void *) {
    unsigned previous = 0;
    int delayMs = 250;
    for (;;) {
        Session request;
        {
            std::lock_guard lock(guard);
            request = session;
        }
        if (!request.id[0] || request.failed() || request.queue.complete()) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (previous != request.epoch) delayMs = 250;
        previous = request.epoch;
        auto result = download(request);
        if (!result.reason) continue;
        int64_t offset;
        {
            std::lock_guard lock(guard);
            if (!session.current(request.epoch)) continue;
            session.error = result;
            if (result.retry) ++session.retries;
            offset = session.queue.offset();
        }
        ESP_LOGW(tag, "gen=%u reason=%s offset=%lld retry=%d", request.generation,
                 result.reason, (long long)offset, result.retry);
        if (result.retry) {
            if (offset != request.queue.offset()) delayMs = 250;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(delayMs));
            if (delayMs < 4000) delayMs *= 2;
        }
    }
}

/** 一个媒体包必须恰好产生一帧，避免错误长度导致播放时钟漂移。 */
bool decode(uint8_t *packet, int16_t *pcm) {
    esp_audio_dec_in_raw_t input{};
    input.buffer = packet;
    input.len = packetBytes;
    esp_audio_dec_out_frame_t output{};
    output.buffer = reinterpret_cast<uint8_t *>(pcm);
    output.len = samples * sizeof(int16_t);
    esp_audio_dec_info_t info{};
    return esp_opus_dec_decode(decoder, &input, &output, &info) == ESP_AUDIO_ERR_OK &&
           input.consumed == packetBytes && output.decoded_size == samples * sizeof(int16_t);
}

/** DMA 控制输出节奏。暂停保留已解码但尚未提交的帧，换曲则重置解码器。 */
void renderTask(void *) {
    alignas(4) uint8_t packet[packetBytes];
    alignas(4) int16_t pcm[samples];
    static constexpr int16_t silence[samples] = {};
    unsigned epoch = 0;
    bool decoded = false;
    bool diagnostic = false;
    for (;;) {
        bool play = false;
        bool reset;
        int underruns = 0;
        {
            std::lock_guard lock(guard);
            reset = epoch != session.epoch;
            epoch = session.epoch;
            if (reset) {
                decoded = false;
                diagnostic = !session.id[0] && session.queue.total > 0;
            }
            if (session.active() && session.current(epoch) && !paused) {
                auto &queue = session.queue;
                const int before = queue.underruns;
                play = queue.ready();
                if (before != queue.underruns) underruns = queue.underruns;
                if (play && !decoded) queue.peek(storage, packet);
            }
        }
        if (underruns) ESP_LOGW(tag, "underruns=%d", underruns);
        if (reset && esp_opus_dec_reset(decoder) != ESP_AUDIO_ERR_OK) {
            std::lock_guard lock(guard);
            if (session.current(epoch)) session.error = {"decoder_reset"};
            play = false;
        }
        if (play && !decoded) {
            decoded = decode(packet, pcm);
            std::lock_guard lock(guard);
            if (session.current(epoch) && !decoded) session.error = {"decode"};
            play = session.current(epoch) && !paused;
        }
        // 自检也实际解码每一帧，但始终向 DMA 送零，禁止解码器异常产生有声数据。
        const bool ok = writeSpeaker(play && !diagnostic ? pcm : silence, samples);
        if (play) {
            int64_t firstUs = -1;
            unsigned generation = 0;
            {
                std::lock_guard lock(guard);
                if (session.current(epoch)) {
                    if (ok) {
                        // 首次提交给 I²S 与实际声压出现之间仍有 DMA 和模拟链路延迟。
                        if (session.queue.played++ == 0) {
                            firstUs = esp_timer_get_time() - session.selectedUs;
                            generation = session.generation;
                        }
                    } else session.error = {"speaker"};
                }
            }
            if (firstUs >= 0) ESP_LOGI(tag, "gen=%u first_write_ms=%lld", generation,
                                      (long long)(firstUs / 1000));
            decoded = false;
        }
        if (!ok) vTaskDelay(pdMS_TO_TICKS(20));
    }
}
} // namespace

void startPlayer(bool configured) {
    storage = static_cast<uint8_t *>(heap_caps_malloc(capacity * packetBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    esp_opus_dec_cfg_t cfg{24000, 1, ESP_OPUS_DEC_FRAME_DURATION_20_MS, false};
    if (!storage) initError = "psram";
    else if (esp_opus_dec_open(&cfg, sizeof(cfg), &decoder) != ESP_AUDIO_ERR_OK) initError = "decoder";
    else {
        if (!configured) {
            session.prepareSilence(storage, esp_timer_get_time());
            ESP_LOGI(tag, "offline test: %d silent Opus frames, TX forced to zero", capacity);
        }
        if (xTaskCreate(renderTask, "speaker", 16384, nullptr, 10, nullptr) != pdPASS) initError = "output_task";
        else if (configured && xTaskCreate(fetchTask, "media", 9216, nullptr, 4, &fetcher) != pdPASS) initError = "fetch_task";
    }
    if (initError) ESP_LOGE(tag, "init=%s", initError);
}

void selectTrack(const char *id, unsigned generation) {
    {
        std::lock_guard lock(guard);
        if (initError) return;
        session.select(id, generation, esp_timer_get_time());
    }
    if (fetcher) xTaskNotifyGive(fetcher);
}

void setPaused(bool value) {
    std::lock_guard lock(guard);
    paused = value;
}

Playback playback() {
    std::lock_guard lock(guard);
    const auto &q = session.queue;
    const char *state = initError || session.failed() ? "error" :
                        !session.active() ? "idle" : q.ended() ? "ended" :
                        paused ? "paused" : q.playing ? "playing" : "buffering";
    const char *error = initError ? initError : session.error.reason;
    return {state, error ? error : "none", q.size() * packetMs, q.played * packetMs,
            session.retries, q.underruns};
}
} // namespace ct
