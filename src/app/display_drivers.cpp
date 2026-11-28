#include "board_config.h"

#if HAS_DISPLAY

// Arduino build system only compiles .cpp files in the sketch root directory.
// This translation unit centralizes the required driver implementation includes
// so manager code stays focused on logic.

#if DISPLAY_DRIVER == DISPLAY_DRIVER_TFT_ESPI
#include "drivers/tft_espi_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX
#include "drivers/arduino_gfx_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_ST77916
#include "drivers/arduino_gfx_st77916_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_NV3041A
#include "drivers/arduino_gfx_nv3041a_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_CO5300
#include "drivers/arduino_gfx_co5300_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7701_RGB
#include "drivers/st7701_rgb_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7703_DSI
#include "drivers/mipi_dsi_driver.cpp"
#include "drivers/st7703_dsi_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7701_DSI
#include "drivers/mipi_dsi_driver.cpp"
#include "drivers/st7701_dsi_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_JD9165_DSI
#include "drivers/mipi_dsi_driver.cpp"
#include "drivers/jd9165_dsi_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_EK79007_DSI
#include "drivers/mipi_dsi_driver.cpp"
#include "drivers/ek79007_dsi_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_TAB5_DSI
#include "drivers/mipi_dsi_driver.cpp"
#include "boards/m5stack-tab5/drivers/tab5_dsi_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_INKPLATE6FLICK
#include "boards/inkplate6flick-interactive/drivers/inkplate6flick_epaper_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_IT8951
#include "drivers/it8951_epaper_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_CROWPANEL_42
#include "boards/crowpanel-4.2-interactive/drivers/display/crowpanel42_epaper_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_STICKY_EPAPER
#include "boards/reterminal-sticky-interactive/drivers/display/sticky_epaper/panel.cpp"
#include "boards/reterminal-sticky-interactive/drivers/display/sticky_epaper_driver.cpp"
#else
#error "No display driver selected or unknown driver type"
#endif

#endif // HAS_DISPLAY
