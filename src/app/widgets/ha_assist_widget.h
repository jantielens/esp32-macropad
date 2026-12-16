#pragma once

#include "../board_config.h"

#if HAS_HA_ASSIST
struct WidgetConfig;
void ha_assist_widget_tap(const WidgetConfig& config);
#endif
