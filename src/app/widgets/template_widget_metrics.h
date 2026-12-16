#pragma once

#include "../board_config.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include <stdbool.h>
#include <stdint.h>

struct TemplateWidgetMetrics {
    uint32_t update_us = 0;
    uint32_t layout_us = 0;
    uint32_t peak_update_us = 0;
    uint32_t peak_layout_us = 0;
    uint16_t expanded_nodes = 0;
    uint16_t expanded_objects = 0;
    uint16_t expanded_items = 0;
    uint8_t repeat_depth = 0;
    uint16_t peak_expanded_nodes = 0;
    uint16_t peak_expanded_objects = 0;
    uint16_t peak_expanded_items = 0;
    uint8_t peak_repeat_depth = 0;
    uint16_t source_ready = 0;
    uint16_t source_loading = 0;
    uint16_t source_errors = 0;
    uint32_t error_count = 0;
    uint32_t free_psram_bytes = 0;
    uint32_t min_psram_bytes = 0;
    uint32_t free_internal_bytes = 0;
    uint32_t min_internal_bytes = 0;
    char template_id[33] = {};
    char error_template_id[33] = {};
    char last_error[48] = {};
    char node_path[192] = {};
    char property_path[192] = {};
    char binding[96] = {};
    char item_path[192] = {};
};

bool template_widget_metrics_snapshot(TemplateWidgetMetrics* output);

#endif
