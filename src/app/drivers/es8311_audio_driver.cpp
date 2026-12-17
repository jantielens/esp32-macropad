#include "drivers/es8311_audio_driver.h"

#include <Wire.h>
#include "driver/i2s_std.h"
#include "i2c_bus.h"
#include "log_manager.h"
#include <atomic>

#define TAG "Audio"

#define ES8311_RESET_REG00         0x00
#define ES8311_CLK_MANAGER_REG01   0x01
#define ES8311_CLK_MANAGER_REG02   0x02
#define ES8311_CLK_MANAGER_REG03   0x03
#define ES8311_CLK_MANAGER_REG04   0x04
#define ES8311_CLK_MANAGER_REG05   0x05
#define ES8311_CLK_MANAGER_REG06   0x06
#define ES8311_CLK_MANAGER_REG07   0x07
#define ES8311_CLK_MANAGER_REG08   0x08
#define ES8311_SDPIN_REG09         0x09
#define ES8311_SDPOUT_REG0A        0x0A
#define ES8311_SYSTEM_REG0B        0x0B
#define ES8311_SYSTEM_REG0C        0x0C
#define ES8311_SYSTEM_REG0D        0x0D
#define ES8311_SYSTEM_REG0E        0x0E
#define ES8311_SYSTEM_REG10        0x10
#define ES8311_SYSTEM_REG11        0x11
#define ES8311_SYSTEM_REG12        0x12
#define ES8311_SYSTEM_REG13        0x13
#define ES8311_SYSTEM_REG14        0x14
#define ES8311_ADC_REG15           0x15
#define ES8311_ADC_REG16           0x16
#define ES8311_ADC_REG17           0x17
#define ES8311_ADC_REG1B           0x1B
#define ES8311_ADC_REG1C           0x1C
#define ES8311_DAC_REG31           0x31
#define ES8311_DAC_REG32           0x32
#define ES8311_DAC_REG37           0x37
#define ES8311_GPIO_REG44          0x44
#define ES8311_GP_REG45            0x45

#if HAS_ES7210_MIC
#define ES7210_RESET_REG00          0x00
#define ES7210_MAINCLK_REG02        0x02
#define ES7210_LRCK_DIVH_REG04      0x04
#define ES7210_LRCK_DIVL_REG05      0x05
#define ES7210_POWER_DOWN_REG06     0x06
#define ES7210_OSR_REG07            0x07
#define ES7210_TIME_CONTROL0_REG09  0x09
#define ES7210_TIME_CONTROL1_REG0A  0x0A
#define ES7210_SDP_INTERFACE1_REG11 0x11
#define ES7210_SDP_INTERFACE2_REG12 0x12
#define ES7210_ADC34_HPF2_REG20     0x20
#define ES7210_ADC34_HPF1_REG21     0x21
#define ES7210_ADC12_HPF2_REG22     0x22
#define ES7210_ADC12_HPF1_REG23     0x23
#define ES7210_ANALOG_REG40         0x40
#define ES7210_MIC12_BIAS_REG41     0x41
#define ES7210_MIC34_BIAS_REG42     0x42
#define ES7210_MIC1_GAIN_REG43      0x43
#define ES7210_MIC2_GAIN_REG44      0x44
#define ES7210_MIC3_GAIN_REG45      0x45
#define ES7210_MIC4_GAIN_REG46      0x46
#define ES7210_MIC1_POWER_REG47     0x47
#define ES7210_MIC2_POWER_REG48     0x48
#define ES7210_MIC3_POWER_REG49     0x49
#define ES7210_MIC4_POWER_REG4A     0x4A
#define ES7210_MIC12_POWER_REG4B    0x4B
#define ES7210_MIC34_POWER_REG4C    0x4C
#endif

struct ES8311Coeff {
    uint32_t mclk_hz;
    uint32_t sample_rate;
    uint8_t pre_div;
    uint8_t pre_multi;
    uint8_t adc_div;
    uint8_t dac_div;
    uint8_t fs_mode;
    uint8_t lrck_h;
    uint8_t lrck_l;
    uint8_t bclk_div;
    uint8_t adc_osr;
    uint8_t dac_osr;
};

static const ES8311Coeff ES8311_COEFFS[] = {
    {6144000, 16000, 0x03, 0x02, 0x01, 0x01, 0x00, 0x00, 0xFF, 0x04, 0x10, 0x20},
    {12288000, 48000, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0xFF, 0x04, 0x10, 0x10},
};

static constexpr i2s_mclk_multiple_t kEs8311MclkMultiple = I2S_MCLK_MULTIPLE_256;

static const ES8311Coeff* es8311_find_coeff(uint32_t mclk_hz, uint32_t sample_rate) {
    for (const ES8311Coeff& coeff : ES8311_COEFFS) {
        if (coeff.mclk_hz == mclk_hz && coeff.sample_rate == sample_rate) {
            return &coeff;
        }
    }
    return nullptr;
}

static std::atomic<bool> codec_io_failed{false};

static bool es8311_write(uint8_t reg, uint8_t val) {
    if (!i2c_bus_lock()) {
        codec_io_failed = true;
        return false;
    }
    Wire.beginTransmission(AUDIO_CODEC_ADDR);
    const bool reg_written = Wire.write(reg) == 1;
    const bool val_written = Wire.write(val) == 1;
    bool ok = Wire.endTransmission() == 0 && reg_written && val_written;
    i2c_bus_unlock();
    if (!ok) codec_io_failed = true;
    return ok;
}

static uint8_t es8311_read(uint8_t reg) {
    if (!i2c_bus_lock()) {
        codec_io_failed = true;
        return 0xff;
    }
    Wire.beginTransmission(AUDIO_CODEC_ADDR);
    const bool written = Wire.write(reg) == 1;
    const bool ok = Wire.endTransmission(false) == 0 &&
        written &&
        Wire.requestFrom((uint8_t)AUDIO_CODEC_ADDR, (uint8_t)1) == 1 &&
        Wire.available() > 0;
    uint8_t val = ok ? Wire.read() : 0xFF;
    i2c_bus_unlock();
    if (!ok) codec_io_failed = true;
    return val;
}

#if HAS_ES7210_MIC
static bool es7210_write(uint8_t reg, uint8_t val) {
    if (!i2c_bus_lock()) return false;
    Wire.beginTransmission(AUDIO_MIC_ADC_ADDR);
    const bool written = Wire.write(reg) == 1 && Wire.write(val) == 1;
    bool ok = Wire.endTransmission() == 0 && written;
    i2c_bus_unlock();
    return ok;
}

static bool es7210_init(uint32_t sample_rate) {
    if (sample_rate != 48000) {
        LOGE(TAG, "ES7210 only configured for 48 kHz, got %lu Hz", sample_rate);
        return false;
    }

    struct RegisterWrite { uint8_t reg; uint8_t value; };
    static const RegisterWrite config[] = {
        {ES7210_RESET_REG00, 0xFF}, {ES7210_RESET_REG00, 0x32},
        {ES7210_TIME_CONTROL0_REG09, 0x30}, {ES7210_TIME_CONTROL1_REG0A, 0x30},
        {ES7210_ADC12_HPF1_REG23, 0x2A}, {ES7210_ADC12_HPF2_REG22, 0x0A},
        {ES7210_ADC34_HPF1_REG21, 0x2A}, {ES7210_ADC34_HPF2_REG20, 0x0A},
        {ES7210_SDP_INTERFACE1_REG11, 0x60}, {ES7210_SDP_INTERFACE2_REG12, 0x00},
        {ES7210_ANALOG_REG40, 0xC3}, {ES7210_MIC12_BIAS_REG41, 0x70},
        {ES7210_MIC34_BIAS_REG42, 0x70}, {ES7210_MIC1_GAIN_REG43, 0x1A},
        {ES7210_MIC2_GAIN_REG44, 0x1A}, {ES7210_MIC3_GAIN_REG45, 0x1A},
        {ES7210_MIC4_GAIN_REG46, 0x1A}, {ES7210_MIC1_POWER_REG47, 0x08},
        {ES7210_MIC2_POWER_REG48, 0x08}, {ES7210_MIC3_POWER_REG49, 0x08},
        {ES7210_MIC4_POWER_REG4A, 0x08}, {ES7210_OSR_REG07, 0x20},
        {ES7210_MAINCLK_REG02, 0xC1}, {ES7210_LRCK_DIVH_REG04, 0x01},
        {ES7210_LRCK_DIVL_REG05, 0x00}, {ES7210_POWER_DOWN_REG06, 0x04},
        {ES7210_MIC12_POWER_REG4B, 0x0F}, {ES7210_MIC34_POWER_REG4C, 0x0F},
        {ES7210_RESET_REG00, 0x71}, {ES7210_RESET_REG00, 0x41},
    };
    for (const RegisterWrite& entry : config) {
        if (!es7210_write(entry.reg, entry.value)) {
            LOGE(TAG, "ES7210 write failed reg=0x%02X", entry.reg);
            return false;
        }
    }
    LOGI(TAG, "ES7210 microphone ADC initialized (Fs=%lu Hz)", sample_rate);
    return true;
}
#endif

bool ES8311AudioDriver::initCodec(uint32_t sample_rate) {
    const uint32_t mclk_hz = sample_rate * static_cast<uint32_t>(kEs8311MclkMultiple);
    const ES8311Coeff* coeff = es8311_find_coeff(mclk_hz, sample_rate);
    if (!coeff) {
        LOGE(TAG, "No ES8311 coefficients for MCLK=%lu Hz, Fs=%lu Hz", mclk_hz, sample_rate);
        return false;
    }

    es8311_write(ES8311_GPIO_REG44, 0x08);
    es8311_write(ES8311_GPIO_REG44, 0x08);
    es8311_write(ES8311_CLK_MANAGER_REG01, 0x30);
    es8311_write(ES8311_CLK_MANAGER_REG02, 0x00);
    es8311_write(ES8311_CLK_MANAGER_REG03, 0x10);
    es8311_write(ES8311_ADC_REG16, 0x24);
    es8311_write(ES8311_CLK_MANAGER_REG04, 0x10);
    es8311_write(ES8311_CLK_MANAGER_REG05, 0x00);
    es8311_write(ES8311_SYSTEM_REG0B, 0x00);
    es8311_write(ES8311_SYSTEM_REG0C, 0x00);
    es8311_write(ES8311_SYSTEM_REG10, 0x1F);
    es8311_write(ES8311_SYSTEM_REG11, 0x7F);
    es8311_write(ES8311_RESET_REG00, 0x80);

    uint8_t regv = es8311_read(ES8311_RESET_REG00);
    regv &= 0xBF;
    es8311_write(ES8311_RESET_REG00, regv);

    es8311_write(ES8311_CLK_MANAGER_REG01, 0x3F);
    regv = es8311_read(ES8311_CLK_MANAGER_REG01);
    regv &= 0x7F;
    regv &= ~0x40;
    es8311_write(ES8311_CLK_MANAGER_REG01, regv);

    regv = es8311_read(ES8311_CLK_MANAGER_REG02) & 0x07;
    regv |= (coeff->pre_div - 1) << 5;
    uint8_t datmp = (coeff->pre_multi == 1) ? 0 : (coeff->pre_multi == 2) ? 1
                  : (coeff->pre_multi == 4) ? 2 : 3;
    regv |= datmp << 3;
    es8311_write(ES8311_CLK_MANAGER_REG02, regv);

    regv = es8311_read(ES8311_CLK_MANAGER_REG05) & 0x00;
    regv |= (coeff->adc_div - 1) << 4;
    regv |= (coeff->dac_div - 1) << 0;
    es8311_write(ES8311_CLK_MANAGER_REG05, regv);

    regv = es8311_read(ES8311_CLK_MANAGER_REG03) & 0x80;
    regv |= coeff->fs_mode << 6;
    regv |= coeff->adc_osr;
    es8311_write(ES8311_CLK_MANAGER_REG03, regv);

    regv = es8311_read(ES8311_CLK_MANAGER_REG04) & 0x80;
    regv |= coeff->dac_osr;
    es8311_write(ES8311_CLK_MANAGER_REG04, regv);

    regv = es8311_read(ES8311_CLK_MANAGER_REG07) & 0xC0;
    regv |= coeff->lrck_h;
    es8311_write(ES8311_CLK_MANAGER_REG07, regv);
    es8311_write(ES8311_CLK_MANAGER_REG08, coeff->lrck_l);

    regv = es8311_read(ES8311_CLK_MANAGER_REG06) & 0xE0;
    regv |= (coeff->bclk_div - 1);
    regv &= ~0x20;
    es8311_write(ES8311_CLK_MANAGER_REG06, regv);

    es8311_write(ES8311_SYSTEM_REG13, 0x10);
    es8311_write(ES8311_ADC_REG1B, 0x0A);
    es8311_write(ES8311_ADC_REG1C, 0x6A);

    uint8_t dac_iface = es8311_read(ES8311_SDPIN_REG09) & 0xBF;
    dac_iface &= ~(1 << 6);
    es8311_write(ES8311_SDPIN_REG09, dac_iface);

    uint8_t adc_iface = es8311_read(ES8311_SDPOUT_REG0A) & 0xBF;
#if !HAS_AUDIO_INPUT || AUDIO_INPUT_DRIVER != AUDIO_INPUT_DRIVER_ES8311 || HAS_ES7210_MIC
    adc_iface |= (1 << 6);
#endif
    es8311_write(ES8311_SDPOUT_REG0A, adc_iface);

    es8311_write(ES8311_ADC_REG17, 0xBF);
    es8311_write(ES8311_SYSTEM_REG0E, 0x02);
    es8311_write(ES8311_SYSTEM_REG12, 0x00);
    es8311_write(ES8311_SYSTEM_REG14, 0x1A);
    es8311_write(ES8311_SYSTEM_REG0D, 0x01);
    es8311_write(ES8311_ADC_REG15, 0x40);
    es8311_write(ES8311_DAC_REG37, 0x08);
    es8311_write(ES8311_GP_REG45, 0x00);
    es8311_write(ES8311_GPIO_REG44, 0x58);

    dac_iface = es8311_read(ES8311_SDPIN_REG09);
    dac_iface &= 0xF0;
    dac_iface |= 0x0C;
    es8311_write(ES8311_SDPIN_REG09, dac_iface);

    adc_iface = es8311_read(ES8311_SDPOUT_REG0A);
    adc_iface &= 0xF0;
    adc_iface |= 0x0C;
    es8311_write(ES8311_SDPOUT_REG0A, adc_iface);

    regv = es8311_read(ES8311_DAC_REG31) & 0x9F;
    es8311_write(ES8311_DAC_REG31, regv);

    if (codec_io_failed) return false;
    LOGI(TAG, "ES8311 codec initialized (MCLK=%lu Hz, Fs=%lu Hz)", mclk_hz, sample_rate);
    return true;
}

bool ES8311AudioDriver::begin(uint32_t sample_rate) {
    if (tx_handle) return isAvailable() && setMuted(true);
    codec_io_failed = false;
    if (!setMuted(true) || (control.power && !control.power(true))) {
        cleanup();
        return false;
    }
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    chan_cfg.dma_desc_num = AUDIO_DMA_DESC_NUM;
    chan_cfg.dma_frame_num = AUDIO_DMA_FRAME_NUM;
    esp_err_t err = i2s_new_channel(&chan_cfg, &tx_handle,
#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_ES8311
                                    &rx_handle
#else
                                    nullptr
#endif
    );
    if (err != ESP_OK) {
        LOGE(TAG, "i2s_new_channel failed: %s", esp_err_to_name(err));
        cleanup();
        return false;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = (gpio_num_t)AUDIO_I2S_MCLK,
            .bclk = (gpio_num_t)AUDIO_I2S_BCLK,
            .ws   = (gpio_num_t)AUDIO_I2S_LRCK,
            .dout = (gpio_num_t)AUDIO_I2S_DOUT,
            .din  =
#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_ES8311
                (gpio_num_t)AUDIO_I2S_DIN,
#else
                I2S_GPIO_UNUSED,
#endif
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv   = false,
            },
        },
    };
    std_cfg.clk_cfg.mclk_multiple = kEs8311MclkMultiple;

    err = i2s_channel_init_std_mode(tx_handle, &std_cfg);
    if (err != ESP_OK) {
        LOGE(TAG, "i2s_channel_init_std_mode(TX) failed: %s", esp_err_to_name(err));
        cleanup();
        return false;
    }
#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_ES8311
    err = i2s_channel_init_std_mode(rx_handle, &std_cfg);
    if (err != ESP_OK) {
        LOGE(TAG, "i2s_channel_init_std_mode(RX) failed: %s", esp_err_to_name(err));
        cleanup();
        return false;
    }
#if HAS_VOICE_NOTES
    i2s_event_callbacks_t callbacks = {};
    callbacks.on_recv_q_ovf = onRxOverrun;
    err = i2s_channel_register_event_callback(rx_handle, &callbacks, this);
    if (err != ESP_OK) {
        LOGE(TAG, "I2S RX callback registration failed: %s", esp_err_to_name(err));
        cleanup();
        return false;
    }
#endif
#endif
    err = i2s_channel_enable(tx_handle);
    if (err != ESP_OK) {
        LOGE(TAG, "i2s_channel_enable(TX) failed: %s", esp_err_to_name(err));
        cleanup();
        return false;
    }
    tx_running = true;
    LOGT(TAG, "I2S TX: %u Hz, 16-bit stereo, MCLK=%lu Hz (%lux)",
         sample_rate, sample_rate * static_cast<uint32_t>(kEs8311MclkMultiple),
         static_cast<uint32_t>(kEs8311MclkMultiple));
    vTaskDelay(pdMS_TO_TICKS(50));
    if (!initCodec(sample_rate)) {
        LOGE(TAG, "ES8311 init failed");
        cleanup();
        return false;
    }
#if HAS_ES7210_MIC
    if (!es7210_init(sample_rate)) {
        LOGE(TAG, "ES7210 init failed");
        cleanup();
        return false;
    }
#endif
#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_ES8311
    this->sample_rate = sample_rate;
#endif
    int16_t silence[64] = {};
    if (!write(silence, 32)) {
        cleanup();
        return false;
    }
    return true;
}

bool ES8311AudioDriver::write(const int16_t* frames, size_t frame_count) {
    if (!isAvailable() || !frames || frame_count == 0) return false;
    size_t written = 0;
    esp_err_t err = i2s_channel_write(tx_handle, frames, frame_count * 2 * sizeof(int16_t), &written, portMAX_DELAY);
    if (err != ESP_OK) {
        LOGE(TAG, "I2S write error: %s", esp_err_to_name(err));
        return false;
    }
    return written == frame_count * 2 * sizeof(int16_t);
}

bool ES8311AudioDriver::setVolume(uint8_t vol_0_100) {
    if (vol_0_100 > 100) vol_0_100 = 100;
    uint8_t reg_val = (uint8_t)((uint16_t)vol_0_100 * 255 / 100);
    bool ok = es8311_write(ES8311_DAC_REG32, reg_val);
    if (!ok) setMuted(true);
    if (ok) LOGT(TAG, "Volume: %u%% -> REG32=0x%02X", vol_0_100, reg_val);
    else LOGW(TAG, "Volume write failed: %u%% REG32=0x%02X", vol_0_100, reg_val);
    return ok;
}

bool ES8311AudioDriver::isAvailable() const {
    return tx_handle != nullptr && tx_running && !codec_io_failed;
}

bool ES8311AudioDriver::setMuted(bool muted) {
    if (!muted && !isAvailable()) {
        if (control.power) control.power(false);
        return false;
    }
    if (control.mute && !control.mute(muted)) {
        codec_io_failed = true;
        LOGW(TAG, "Amplifier control failed");
        if (control.power) control.power(false);
        return false;
    }
    return true;
}

// The microphone shares the ES8311 transport only on input-enabled boards.
#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_ES8311
bool ES8311AudioDriver::inputAvailable() const {
    return rx_handle != nullptr && sample_rate != 0 && isAvailable();
}

bool ES8311AudioDriver::captureStart() {
    if (!inputAvailable()) return false;
    if (capture_active) return true;
    capture_failed = false;
#if HAS_VOICE_NOTES
    portENTER_CRITICAL(&rx_mux);
    rx_overrun = false;
    portEXIT_CRITICAL(&rx_mux);
#endif
    const esp_err_t err = i2s_channel_enable(rx_handle);
    if (err != ESP_OK) {
        LOGE(TAG, "I2S RX enable failed: %s", esp_err_to_name(err));
        return false;
    }
    capture_active = true;
    return true;
}

AudioInputReadResult ES8311AudioDriver::readFrames(int16_t* frames, size_t frame_count, uint32_t timeout_ms) {
    if (!inputAvailable() || !capture_active || !frames || frame_count == 0)
        return {0, AudioInputReadStatus::Error};
    if (captureStatus() != AudioInputReadStatus::Ok) return {0, captureStatus()};
    size_t bytes_read = 0;
    const size_t requested_bytes = frame_count * 2 * sizeof(int16_t);
    const esp_err_t err = i2s_channel_read(rx_handle, frames, requested_bytes, &bytes_read,
                                           timeout_ms);
    if ((err != ESP_OK && err != ESP_ERR_TIMEOUT) || bytes_read % (2 * sizeof(int16_t))) {
        LOGE(TAG, "I2S read error: %s", esp_err_to_name(err));
        capture_failed = true;
        return {0, AudioInputReadStatus::Error};
    }
    const AudioInputReadStatus status = captureStatus();
    if (status != AudioInputReadStatus::Ok) return {0, status};
    return {bytes_read / (2 * sizeof(int16_t)),
            err == ESP_ERR_TIMEOUT ? AudioInputReadStatus::Timeout : AudioInputReadStatus::Ok};
}

AudioInputReadStatus ES8311AudioDriver::captureStatus() {
#if HAS_VOICE_NOTES
    portENTER_CRITICAL(&rx_mux);
    const bool overrun = rx_overrun;
    portEXIT_CRITICAL(&rx_mux);
    if (overrun) return AudioInputReadStatus::Overrun;
#endif
    return capture_failed ? AudioInputReadStatus::Error : AudioInputReadStatus::Ok;
}

#if HAS_VOICE_NOTES
bool IRAM_ATTR ES8311AudioDriver::onRxOverrun(i2s_chan_handle_t, i2s_event_data_t*, void* context) {
    auto* self = static_cast<ES8311AudioDriver*>(context);
    portENTER_CRITICAL_ISR(&self->rx_mux);
    self->rx_overrun = true;
    portEXIT_CRITICAL_ISR(&self->rx_mux);
    return false;
}
#endif

bool ES8311AudioDriver::captureStop() {
    if (!rx_handle || !capture_active) return true;
    const esp_err_t err = i2s_channel_disable(rx_handle);
    if (err != ESP_OK) {
        LOGW(TAG, "I2S RX disable failed: %s", esp_err_to_name(err));
        return false;
    }
    capture_active = false;
    return true;
}

AudioInputFormat ES8311AudioDriver::inputFormat() const {
    return {sample_rate, 2, 16};
}
#endif

bool ES8311AudioDriver::cleanup() {
    bool ok = setMuted(true);
#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_ES8311
    if (rx_handle) {
        if (capture_active && i2s_channel_disable(rx_handle) != ESP_OK) ok = false;
        if (i2s_del_channel(rx_handle) == ESP_OK) {
            rx_handle = NULL;
            capture_active = false;
        } else ok = false;
    }
    sample_rate = 0;
#endif
    if (tx_handle) {
        if (tx_running) {
            if (i2s_channel_disable(tx_handle) == ESP_OK) tx_running = false;
            else ok = false;
        }
        if (i2s_del_channel(tx_handle) == ESP_OK) {
            tx_handle = NULL;
            tx_running = false;
        } else ok = false;
    }
    if (control.power && !control.power(false)) ok = false;
    codec_io_failed = true;
    return ok;
}

AudioOutputDriver* audio_output_driver_create() {
    static ES8311AudioDriver driver(audio_board_control_create());
    return &driver;
}

#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_ES8311
AudioInputDriver* audio_input_driver_create() {
    return static_cast<ES8311AudioDriver*>(audio_output_driver_create());
}
#endif