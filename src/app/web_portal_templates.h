#pragma once

#include "board_config.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include <ESPAsyncWebServer.h>

void handleGetTemplateCatalog(AsyncWebServerRequest* request);
void handlePostTemplateCatalogComplete(AsyncWebServerRequest* request);
void handlePostTemplateCatalogBody(AsyncWebServerRequest* request, uint8_t* data,
                                   size_t length, size_t index, size_t total);

#endif
