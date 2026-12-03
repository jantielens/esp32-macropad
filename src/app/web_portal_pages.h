#ifndef WEB_PORTAL_PAGES_H
#define WEB_PORTAL_PAGES_H

#include <ESPAsyncWebServer.h>

// Legacy page handlers (kept for backward-compatible redirects)
void handleRoot(AsyncWebServerRequest *request);
void handleHome(AsyncWebServerRequest *request);
void handlePad(AsyncWebServerRequest *request);
void handleNetwork(AsyncWebServerRequest *request);
void handleFirmware(AsyncWebServerRequest *request);

// Asset handlers — portal.js.bundle is split into named chunks, and the
// minifier emits one pre-gzipped PROGMEM blob per HAS_* flag combination.
// Each board ships exactly one combined variant, so GET /portal.js returns
// the entire portal JS in a single HTTP response and a single gzip member.
void handlePortalJS(AsyncWebServerRequest *request);
void handlePortalAllCSS(AsyncWebServerRequest *request);
#if HAS_AUTO_SHUTDOWN
void handlePortalPowerSavingsJS(AsyncWebServerRequest *request);
#endif
#if HAS_BLE || HAS_BLE_HID
void handlePortalBluetoothJS(AsyncWebServerRequest *request);
#endif
#if HAS_TTF_FONTS
void handlePortalFontsJS(AsyncWebServerRequest *request);
#endif
#if ALARM_ENABLED
void handlePortalAlarmsJS(AsyncWebServerRequest *request);
#endif
#if HAS_REMOTE_LOG
void handlePortalLogsJS(AsyncWebServerRequest *request);
#endif
#if HAS_EXTERNAL_DATA
void handlePortalExternalDataJS(AsyncWebServerRequest *request);
#endif
#if HAS_VOICE_NOTES
void handlePortalVoiceNotesJS(AsyncWebServerRequest *request);
#endif
#if HAS_MICROPHONE_STREAMING
void handlePortalLiveMicrophoneJS(AsyncWebServerRequest *request);
#endif
#if HAS_AUDIO_INPUT
void handlePortalMicrophoneJS(AsyncWebServerRequest *request);
#endif
#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM
void handlePortalTemplatesJS(AsyncWebServerRequest *request);
#endif
#if HAS_CAMERA
void handlePortalCameraJS(AsyncWebServerRequest *request);
void handlePortalCameraCSS(AsyncWebServerRequest *request);
#endif
#if HAS_LVGL_EPAPER
void handlePortalEpaperRefreshJS(AsyncWebServerRequest *request);
#endif

// Shell handler (new single-page root)
void handleShell(AsyncWebServerRequest *request);

// Fragment handler — serves gzipped fragment HTML by id
void handleFragment(AsyncWebServerRequest *request);

#endif // WEB_PORTAL_PAGES_H
