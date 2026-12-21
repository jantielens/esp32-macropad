// Home Assistant portal navigation
#include "board_config.h"
#include "component_registry.h"

#if HAS_HA_NATIVE_API
REGISTER_NAV_COMPONENT(ha_overview, "ha-overview", "home-assistant", "Overview", 10, "ha-overview")
REGISTER_NAV_COMPONENT(ha_connection, "ha-connection", "home-assistant", "Connections", 20, "ha-connection")
#if HAS_HA_ASSIST_SATELLITE
REGISTER_NAV_COMPONENT(ha_voice, "ha-voice", "home-assistant", "Voice Assistant", 30, "ha-voice")
#endif
#if HAS_CAMERA
REGISTER_NAV_COMPONENT(ha_camera, "ha-camera", "home-assistant", "Camera", 40, "ha-camera")
#endif
#else
REGISTER_NAV_COMPONENT(ha_discovery, "ha-discovery", "connectivity", "Home Assistant", 30, "ha-discovery")
#endif
