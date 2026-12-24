#include "acoustic.hpp"
#include "board.hpp"
#include "resample.hpp"

#include <climits>
#include <cstdlib>
#include <cstring>
#include "esp_afe_sr_models.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

namespace ct {
namespace {
constexpr char tag[] = "acoustic";
#ifdef CONFIG_CT_SINGLE_MIC
constexpr bool dual = false;
#else
constexpr bool dual = true;
#endif
constexpr int channels = dual ? 3 : 2;
constexpr int rate = 16000;
constexpr int pre = rate * 600 / 1000;
constexpr int post = rate * 4;
constexpr int slot[] = {0, 2, 1}; // MIC1、MIC2、扬声器模拟回采

portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
Levels meter{};
const esp_afe_sr_iface_t *afe;
esp_afe_sr_data_t *engine;
void (*wake)();

/** 仅供设备本地测试。预卷环持续更新，最近一次唤醒片段按时间顺序连续存放。 */
struct Snapshot {
    int16_t ring[pre];
    int16_t pcm[pre + post];
    int next;
    int remaining;

    /** 将当前块计入预卷，确认唤醒后的下一块才开始计算后续四秒。 */
    void append(const int16_t *data, int count, bool confirmed) {
        for (int i = 0; i < count; ++i) {
            ring[next++] = data[i];
            if (next == pre) next = 0;
        }
        if (confirmed) {
            std::memcpy(pcm, ring + next, (pre - next) * sizeof(int16_t));
            std::memcpy(pcm + pre - next, ring, next * sizeof(int16_t));
            remaining = post;
        } else if (remaining) {
            const int n = std::min(count, remaining);
            std::memcpy(pcm + pre + post - remaining, data, n * sizeof(int16_t));
            remaining -= n;
            if (!remaining) ESP_LOGI(tag, "Local snapshot ready: %d samples", pre + post);
        }
    }
};
Snapshot *snapshot;

/** 从同一批四槽帧计算三个物理输入的峰值，单麦模式仍可检查闲置麦克风。 */
void measure(const int16_t *raw, int frames) {
    int peak[3]{};
    int clipped = 0;
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < 3; ++c) {
            const int x = raw[4 * i + slot[c]];
            peak[c] = std::max(peak[c], std::abs(x));
            clipped += x == INT16_MIN || x == INT16_MAX;
        }
    }
    portENTER_CRITICAL(&guard);
    meter.mic1 = peak[0];
    meter.mic2 = peak[1];
    meter.ref = peak[2];
    meter.clips += std::min(clipped, INT_MAX - meter.clips);
    portEXIT_CRITICAL(&guard);
}

// 两个工作块在采集和 AFE 间交替交接。没有空块时阻塞，硬件溢出仍由 RX 计数。
QueueHandle_t freeInput, readyInput;

/** 把计算较重的 AFE 工作留在核心 0，处理结束后再归还该块。 */
void feedTask(void *) {
    int16_t *input;
    for (;;) {
        if (xQueueReceive(readyInput, &input, portMAX_DELAY) != pdTRUE) continue;
        const auto begin = esp_timer_get_time();
        const int fed = afe->feed(engine, input);
        const unsigned elapsed = unsigned(esp_timer_get_time() - begin);
        portENTER_CRITICAL(&guard);
        if (fed > 0) ++meter.blocks;
        else ++meter.discarded;
        meter.feedUs = std::max(meter.feedUs, elapsed);
        portEXIT_CRITICAL(&guard);
        if (fed <= 0) ESP_LOGE(tag, "AFE feed failed: %d", fed);
        xQueueSend(freeInput, &input, portMAX_DELAY);
    }
}

/** 每次读取和重采样一个 AFE 输入块，参考与话筒保持完全相同的滤波延迟。 */
void captureTask(void *) {
    const int samples = afe->get_feed_chunksize(engine);
    const int frames = samples / 2 * 3;
    auto *raw = static_cast<int16_t *>(heap_caps_malloc(frames * 4 * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    ESP_ERROR_CHECK(raw ? ESP_OK : ESP_ERR_NO_MEM);
    Resample24To16 filters[channels]{};
    beginCapture();
    while (true) {
        const auto start = esp_timer_get_time();
        unsigned drops = 0;
        if (!readCapture(raw, frames, drops)) {
            portENTER_CRITICAL(&guard);
            ++meter.discarded;
            meter.drops += drops;
            portEXIT_CRITICAL(&guard);
            // 丢帧后不拼接断点两侧的滤波历史。
            for (auto &filter : filters) filter = {};
            continue;
        }
        const auto read = esp_timer_get_time();
        int16_t *input;
        ESP_ERROR_CHECK(xQueueReceive(freeInput, &input, portMAX_DELAY) == pdTRUE ? ESP_OK : ESP_FAIL);
        const auto filtering = esp_timer_get_time();
        measure(raw, frames);
        for (int i = 0; i < samples; i += 2) {
            for (int c = 0; c < channels; ++c) {
                const int offset = i * 6 + slot[c == channels - 1 ? 2 : c];
                filters[c].process(raw[offset], raw[offset + 4], raw[offset + 8],
                                   input[i * channels + c], input[(i + 1) * channels + c]);
            }
        }
        const auto filtered = esp_timer_get_time();
        portENTER_CRITICAL(&guard);
        meter.readUs = std::max(meter.readUs, unsigned(read - start));
        meter.filterUs = std::max(meter.filterUs, unsigned(filtered - filtering));
        portEXIT_CRITICAL(&guard);
        ESP_ERROR_CHECK(xQueueSend(readyInput, &input, portMAX_DELAY) == pdTRUE ? ESP_OK : ESP_FAIL);
    }
}

/** 双麦等待 WakeNet 通道确认。普通语音活动与候选检测均不改变播放状态。 */
void detectTask(void *) {
    while (true) {
        const auto *frame = afe->fetch(engine);
        if (!frame || frame->ret_value != ESP_OK || !frame->data || frame->data_size <= 0) {
            ESP_LOGE(tag, "AFE fetch failed: %d", frame ? frame->ret_value : ESP_FAIL);
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        const int n = frame->data_size / sizeof(int16_t);
        int peak = 0;
        for (int i = 0; i < n; ++i) peak = std::max(peak, std::abs(int(frame->data[i])));
        const bool confirmed = dual ? frame->wakeup_state == WAKENET_CHANNEL_VERIFIED
                                    : frame->wakeup_state == WAKENET_DETECTED;
        portENTER_CRITICAL(&guard);
        meter.clean = peak;
        if (confirmed && meter.wakes < INT_MAX) ++meter.wakes;
        portEXIT_CRITICAL(&guard);
        if (confirmed) {
            wake();
            ESP_LOGI(tag, "Jarvis confirmed, channel=%d", frame->trigger_channel_id);
        }
        snapshot->append(frame->data, n, confirmed);
    }
}
} // namespace

Levels levels() {
    portENTER_CRITICAL(&guard);
    const Levels result = meter;
    portEXIT_CRITICAL(&guard);
    return result;
}

void startAcoustic(void (*onWake)()) {
    wake = onWake;
    srmodel_list_t *models = esp_srmodel_init("model");
    auto *jarvis = models ? esp_srmodel_filter(models, ESP_WN_PREFIX, "jarvis") : nullptr;
    if (!jarvis || !wake) {
        ESP_LOGE(tag, "Wake disabled: missing Jarvis model or callback");
        return;
    }
    constexpr float half = CONFIG_CT_MIC_DISTANCE_MM / 2000.0f;
    const plane_coord_t mics[] = {{-half, 0, 0}, {half, 0, 0}};
    const afe_input_layout_t layout{dual ? "MMR" : "MR", mics};
    auto *config = afe_config_init_with_layout(&layout, models, AFE_TYPE_FD, AFE_MODE_LOW_COST);
    ESP_ERROR_CHECK(config ? ESP_OK : ESP_ERR_INVALID_ARG);
    config->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
    config->aec_init = true;
    config->se_init = dual;
    config->wakenet_init = true;
    config->wakenet_model_name = jarvis;
    config->vad_enable_channel_trigger = false;
    config->vad_mute_playback = false;
    config->output_playback_channel = false;
    config->afe_perferred_core = 1;
    config->afe_perferred_priority = 7;
    config = afe_config_check(config);
    ESP_ERROR_CHECK(config && config->aec_init && config->wakenet_init &&
                    (!dual || config->se_init) ? ESP_OK : ESP_ERR_INVALID_STATE);
    ESP_LOGI(tag, "mode=%d aec=%d taps=%d ring=%d", int(config->afe_mode), int(config->aec_mode),
             config->aec_filter_length, config->afe_ringbuf_size);
    afe = esp_afe_handle_from_config(config);
    engine = afe ? afe->create_from_config(config) : nullptr;
    afe_config_free(config);
    ESP_ERROR_CHECK(engine ? ESP_OK : ESP_ERR_NO_MEM);
    const int samples = afe->get_feed_chunksize(engine);
    ESP_ERROR_CHECK(afe->get_samp_rate(engine) == rate && afe->get_feed_channel_num(engine) == channels &&
                    samples > 0 && samples % 2 == 0 ? ESP_OK : ESP_ERR_INVALID_SIZE);
    ESP_LOGI(tag, "%s, %s, %d samples/feed, spacing=%d mm", layout.input_format, jarvis, samples, CONFIG_CT_MIC_DISTANCE_MM);
    afe->print_pipeline(engine);
    snapshot = static_cast<Snapshot *>(heap_caps_calloc(1, sizeof(Snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    ESP_ERROR_CHECK(snapshot ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(detectTask, "wake", 8192, nullptr, 6, nullptr, 1) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    constexpr int slots = 2;
    freeInput = xQueueCreate(slots, sizeof(int16_t *));
    readyInput = xQueueCreate(slots, sizeof(int16_t *));
    ESP_ERROR_CHECK(freeInput && readyInput ? ESP_OK : ESP_ERR_NO_MEM);
    for (int i = 0; i < slots; ++i) {
        auto *input = static_cast<int16_t *>(heap_caps_malloc(samples * channels * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        ESP_ERROR_CHECK(input && xQueueSend(freeInput, &input, 0) == pdTRUE ? ESP_OK : ESP_ERR_NO_MEM);
    }
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(feedTask, "afe-feed", 6144, nullptr, 19, nullptr, 0) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(captureTask, "capture", 4096, nullptr, 9, nullptr, 1) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
} // namespace ct
