#include "board.hpp"

#include <algorithm>
#include <atomic>
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "esp_codec_dev_defaults.h"
#include "esp_io_expander_tca95xx_16bit.h"
#include "esp_log.h"
#include "sdkconfig.h"

namespace ct {
namespace {
constexpr char tag[] = "board";
constexpr unsigned rate = 24000;
constexpr uint32_t amp = IO_EXPANDER_PIN_NUM_8;
constexpr uint32_t keys = IO_EXPANDER_PIN_NUM_9 | IO_EXPANDER_PIN_NUM_10 | IO_EXPANDER_PIN_NUM_11;
i2s_chan_handle_t tx, rx;
esp_io_expander_handle_t io;
const audio_codec_if_t *dac;
std::atomic<unsigned> lost{0};

/** 在中断中只标记丢帧，留给采集任务记录。 */
bool IRAM_ATTR onOverflow(i2s_chan_handle_t, i2s_event_data_t *, void *) {
    lost.fetch_add(1, std::memory_order_relaxed);
    return false;
}

/** TX 产生 24 kHz WS、1.536 MHz BCLK 和 6.144 MHz MCLK，RX 共用帧边界。 */
void initDuplex() {
    i2s_chan_config_t bus = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    bus.dma_frame_num = 120;
    // 一次双麦处理覆盖 64 ms。每个描述符 5 ms，预留一个完整处理周期及调度余量。
    bus.dma_desc_num = 16;
    bus.auto_clear_after_cb = true;
    ESP_ERROR_CHECK(i2s_new_channel(&bus, &tx, &rx));

    // ES8311 每半帧取 16 位。硬件将单声道样本复制到左右槽。
    i2s_std_config_t out{};
    out.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    out.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    out.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    out.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    out.slot_cfg.ws_width = 32;
    out.gpio_cfg.mclk = GPIO_NUM_12;
    out.gpio_cfg.bclk = GPIO_NUM_13;
    out.gpio_cfg.ws = GPIO_NUM_14;
    out.gpio_cfg.dout = GPIO_NUM_16;
    out.gpio_cfg.din = I2S_GPIO_UNUSED;
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx, &out));

    // 同一 64 位帧在 ES7210 一侧承载四路独立的 16 位采样。
    i2s_tdm_config_t in{};
    in.clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(rate);
    constexpr auto mask = static_cast<i2s_tdm_slot_mask_t>(
        I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3);
    in.slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, mask);
    in.gpio_cfg.mclk = GPIO_NUM_12;
    in.gpio_cfg.bclk = GPIO_NUM_13;
    in.gpio_cfg.ws = GPIO_NUM_14;
    in.gpio_cfg.dout = I2S_GPIO_UNUSED;
    in.gpio_cfg.din = GPIO_NUM_15;
    ESP_ERROR_CHECK(i2s_channel_init_tdm_mode(rx, &in));
    i2s_event_callbacks_t callbacks{};
    callbacks.on_recv_q_ovf = onOverflow;
    ESP_ERROR_CHECK(i2s_channel_register_event_callback(rx, &callbacks, nullptr));
    ESP_ERROR_CHECK(i2s_channel_enable(tx));
}

/** I2C 只负责寄存器，数据面固定格式，不在播放和采集切换时重配时钟。 */
void initCodecs(i2c_master_bus_handle_t bus) {
    audio_codec_i2c_cfg_t control{};
    control.bus_handle = bus;
    control.addr = ES8311_CODEC_DEFAULT_ADDR;
    es8311_codec_cfg_t output{};
    output.ctrl_if = audio_codec_new_i2c_ctrl(&control);
    output.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
    output.pa_pin = -1;
    output.use_mclk = true;
    dac = es8311_codec_new(&output);
    ESP_ERROR_CHECK(dac ? ESP_OK : ESP_ERR_NOT_FOUND);
    esp_codec_dev_sample_info_t format{};
    format.sample_rate = rate;
    format.bits_per_sample = 16;
    format.channel = 1;
    ESP_ERROR_CHECK(dac->set_fs(dac, &format));
    ESP_ERROR_CHECK(dac->enable(dac, true));
    ESP_ERROR_CHECK(dac->mute(dac, true));

    control.addr = ES7210_CODEC_DEFAULT_ADDR;
    es7210_codec_cfg_t input{};
    input.ctrl_if = audio_codec_new_i2c_ctrl(&control);
    input.mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4;
    const auto *adc = es7210_codec_new(&input);
    ESP_ERROR_CHECK(adc ? ESP_OK : ESP_ERR_NOT_FOUND);
    format.channel = 4;
    ESP_ERROR_CHECK(adc->set_fs(adc, &format));
    ESP_ERROR_CHECK(adc->enable(adc, true));
    // 增益掩码按物理输入编号，和 TDM 的槽顺序不同。
    ESP_ERROR_CHECK(adc->set_mic_channel_gain(adc, ES7210_SEL_MIC1 | ES7210_SEL_MIC2, CONFIG_CT_MIC_GAIN));
    ESP_ERROR_CHECK(adc->set_mic_channel_gain(adc, ES7210_SEL_MIC3, CONFIG_CT_REF_GAIN));
}
} // namespace

void initBoard() {
    i2c_master_bus_config_t config{};
    config.i2c_port = I2C_NUM_0;
    config.scl_io_num = GPIO_NUM_10;
    config.sda_io_num = GPIO_NUM_11;
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_new_master_bus(&config, &bus));
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(bus, ESP_IO_EXPANDER_I2C_TCA9555_ADDRESS_000, &io));
    // TCA9555 复位时输出锁存全高。先预置低电平，再切到输出，避免在 DAC 初始化时打开功放。
    uint32_t latch = 0;
    ESP_ERROR_CHECK(io->read_output_reg(io, &latch));
    ESP_ERROR_CHECK(io->write_output_reg(io, latch & ~amp));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(io, amp, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(io, keys, IO_EXPANDER_INPUT));
    initDuplex();
    initCodecs(bus);
    // 直接回读引脚和 ES8311 静音位，不以驱动写入成功代替硬件回执。
    int reg = 0;
    ESP_ERROR_CHECK(io->read_input_reg(io, &latch));
    ESP_ERROR_CHECK(dac->get_reg(dac, 0x31, &reg));
    ESP_LOGI(tag, "startup pa=%u dac_mute=%u", unsigned(bool(latch & amp)), unsigned((reg & 0x60) == 0x60));
    ESP_ERROR_CHECK(!(latch & amp) && (reg & 0x60) == 0x60 ? ESP_OK : ESP_ERR_INVALID_STATE);
    ESP_LOGI(tag, "24 kHz, TX 2x32 / RX 4x16, mic=%d dB ref=%d dB", CONFIG_CT_MIC_GAIN, CONFIG_CT_REF_GAIN);
}

void volume(int value) {
    value = std::clamp(value, 0, 100);
    if (value == 0) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_io_expander_set_level(io, amp, 0));
        ESP_ERROR_CHECK_WITHOUT_ABORT(dac->mute(dac, true));
        return;
    }
    if (dac->set_vol(dac, (value - 100) * 0.5f) != ESP_OK || dac->mute(dac, false) != ESP_OK) {
        ESP_LOGE(tag, "DAC volume failed");
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_io_expander_set_level(io, amp, 0));
        return;
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_io_expander_set_level(io, amp, 1));
}

unsigned buttons() {
    uint32_t raw;
    if (esp_io_expander_get_level(io, keys, &raw) != ESP_OK) return 0;
    return (~raw & keys) >> 9;
}

bool writeSpeaker(const int16_t *mono, size_t samples) {
    size_t bytes = 0;
    const size_t size = samples * sizeof(int16_t);
    esp_err_t err = i2s_channel_write(tx, mono, size, &bytes, 200);
    if (err == ESP_OK && bytes == size) return true;
    ESP_LOGE(tag, "TX %s %zu/%zu bytes", esp_err_to_name(err), bytes, size);
    return false;
}

void beginCapture() {
    ESP_ERROR_CHECK(i2s_channel_enable(rx));
}

bool readCapture(int16_t *slots, size_t frames, unsigned &drops) {
    size_t bytes = 0;
    const size_t size = frames * 4 * sizeof(int16_t);
    esp_err_t err = i2s_channel_read(rx, slots, size, &bytes, 200);
    drops = lost.exchange(0, std::memory_order_relaxed);
    // 中断丢帧由控制任务汇总，避免在采集热路径反复写串口。
    if (err == ESP_OK && bytes == size) return !drops;
    ESP_LOGE(tag, "RX %s %zu/%zu bytes", esp_err_to_name(err), bytes, size);
    return false;
}
} // namespace ct
