#pragma once

#include "audio_input_driver.h"
#include "driver/i2s_std.h"
#include "log_manager.h"
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

class I2sSharedInput final : public AudioInputDriver {
public:
    I2sSharedInput() : mutex_(xSemaphoreCreateMutexStatic(&mutex_storage_)) {}

    i2s_chan_handle_t* channelSlot() { return &channel_; }

    bool configure(const i2s_std_config_t& config, uint32_t rate) {
        esp_err_t error = i2s_channel_init_std_mode(channel_, &config);
        if (error == ESP_OK) {
            i2s_event_callbacks_t callbacks = {};
            callbacks.on_recv_q_ovf = onOverrun;
            error = i2s_channel_register_event_callback(channel_, &callbacks, this);
        }
        if (error != ESP_OK) {
            LOGE("AudioInput", "I2S RX configuration failed: %s", esp_err_to_name(error));
            return false;
        }
        rate_.store(rate);
        return true;
    }

    void setReady() { ready_.store(true); }

    bool inputAvailable() const override { return ready_.load(); }

    bool captureStart() override {
        xSemaphoreTake(mutex_, portMAX_DELAY);
        bool ok = ready_.load();
        if (ok && !active_) {
            portENTER_CRITICAL(&overrun_mux_);
            overrun_ = false;
            portEXIT_CRITICAL(&overrun_mux_);
            failed_ = false;
            const esp_err_t error = i2s_channel_enable(channel_);
            ok = error == ESP_OK;
            if (ok) active_ = true;
            else LOGE("AudioInput", "I2S RX start failed: %s", esp_err_to_name(error));
        }
        xSemaphoreGive(mutex_);
        return ok;
    }

    AudioInputReadResult readFrames(int16_t* frames, size_t count, uint32_t timeout_ms) override {
        xSemaphoreTake(mutex_, portMAX_DELAY);
        AudioInputReadResult result = {0, AudioInputReadStatus::Error};
        if (ready_.load() && active_ && frames && count && status() == AudioInputReadStatus::Ok) {
            size_t bytes = 0;
            const esp_err_t error = i2s_channel_read(channel_, frames, count * 2 * sizeof(int16_t),
                                                      &bytes, timeout_ms);
            if ((error != ESP_OK && error != ESP_ERR_TIMEOUT) || bytes % (2 * sizeof(int16_t))) {
                LOGE("AudioInput", "I2S read failed: %s, bytes=%u", esp_err_to_name(error), (unsigned)bytes);
                failed_ = true;
            } else {
                result.status = status();
                if (result.status == AudioInputReadStatus::Ok) {
                    result.frames = bytes / (2 * sizeof(int16_t));
                    if (error == ESP_ERR_TIMEOUT) result.status = AudioInputReadStatus::Timeout;
                }
            }
        } else if (ready_.load() && active_ && frames && count) {
            result.status = status();
        }
        xSemaphoreGive(mutex_);
        return result;
    }

    AudioInputReadStatus captureStatus() override {
        xSemaphoreTake(mutex_, portMAX_DELAY);
        const AudioInputReadStatus result = ready_.load() && active_ ? status() : AudioInputReadStatus::Error;
        xSemaphoreGive(mutex_);
        return result;
    }

    bool captureStop() override {
        xSemaphoreTake(mutex_, portMAX_DELAY);
        const bool ok = stopLocked();
        xSemaphoreGive(mutex_);
        return ok;
    }

    AudioInputFormat inputFormat() const override { return {rate_.load(), 2, 16}; }

    bool shutdown() {
        xSemaphoreTake(mutex_, portMAX_DELAY);
        ready_.store(false);
        bool ok = stopLocked();
        if (ok && channel_) {
            const esp_err_t error = i2s_del_channel(channel_);
            if (error == ESP_OK) channel_ = nullptr;
            else {
                LOGE("AudioInput", "I2S RX deletion failed: %s", esp_err_to_name(error));
                ok = false;
            }
        }
        if (ok) rate_.store(0);
        xSemaphoreGive(mutex_);
        return ok;
    }

private:
    bool stopLocked() {
        if (!active_) return true;
        const esp_err_t error = i2s_channel_disable(channel_);
        if (error != ESP_OK) {
            LOGE("AudioInput", "I2S RX stop failed: %s", esp_err_to_name(error));
            return false;
        }
        active_ = false;
        return true;
    }

    AudioInputReadStatus status() {
        portENTER_CRITICAL(&overrun_mux_);
        const bool overrun = overrun_;
        portEXIT_CRITICAL(&overrun_mux_);
        if (overrun) return AudioInputReadStatus::Overrun;
        return failed_ ? AudioInputReadStatus::Error : AudioInputReadStatus::Ok;
    }

    static bool IRAM_ATTR onOverrun(i2s_chan_handle_t, i2s_event_data_t*, void* context) {
        auto* self = static_cast<I2sSharedInput*>(context);
        portENTER_CRITICAL_ISR(&self->overrun_mux_);
        self->overrun_ = true;
        portEXIT_CRITICAL_ISR(&self->overrun_mux_);
        return false;
    }

    StaticSemaphore_t mutex_storage_ = {};
    SemaphoreHandle_t mutex_;
    i2s_chan_handle_t channel_ = nullptr;
    std::atomic<bool> ready_{false};
    std::atomic<uint32_t> rate_{0};
    bool active_ = false;
    bool failed_ = false;
    portMUX_TYPE overrun_mux_ = portMUX_INITIALIZER_UNLOCKED;
    bool overrun_ = false;
};
