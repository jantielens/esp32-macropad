#pragma once
#include "i2s_pdm.h"

struct i2s_std_config_t {};

inline esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t, const i2s_std_config_t*) {
    return audio_test_init_fails ? 3 : ESP_OK;
}
