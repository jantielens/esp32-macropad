// ============================================================================
// Test stub: ESPAsyncWebServer.h — minimal shim for host-native compilation
// ============================================================================
// Provides just enough types so component_registry.h compiles on the host
// without pulling in the real ESP32 SDK or AsyncTCP.

#pragma once

#include <cstdint>
#include <cstddef>
#include <functional>
#include <string>
#include <map>
#include <new>

class AsyncWebParameter {
public:
    std::string text;
    const std::string& value() const { return text; }
};

class AsyncWebServerResponse {
public:
    using Filler = std::function<size_t(uint8_t*, size_t, size_t)>;
    AsyncWebServerResponse(int response_code, std::string response_type, size_t response_length, Filler response_filler)
        : code(response_code), type(std::move(response_type)), length(response_length), filler(std::move(response_filler)) {}
    void addHeader(const char*, const char*) {}
    int code;
    std::string type;
    size_t length;
    Filler filler;
    std::string read_all() {
        std::string result;
        uint8_t buffer[256];
        size_t index = 0;
        while (true) {
            const size_t count = filler(buffer, sizeof(buffer), index);
            if (!count) break;
            result.append(reinterpret_cast<const char*>(buffer), count);
            index += count;
        }
        return result;
    }
};

class AsyncWebServerRequest {
public:
    using ResponseFiller = AsyncWebServerResponse::Filler;
    ~AsyncWebServerRequest() { delete response; }
    void* _tempObject = nullptr;
    bool isSent() const { return response_code != 0 && !defer_response_send; }
    AsyncWebServerResponse* getResponse() {
        return response ? response : response_code ? &pending_response : nullptr;
    }
    int response_code = 0;
    std::string response_body;
    bool authorized = true;
    bool fail_response_allocation = false;
    bool defer_response_send = false;
    AsyncWebServerResponse* response = nullptr;
    AsyncWebServerResponse pending_response{0, "", 0, {}};
    size_t body_length = 0;
    std::map<std::string, AsyncWebParameter> parameters;
    std::function<void()> disconnect_handler;
    bool hasParam(const char* name) const { return parameters.count(name) != 0; }
    AsyncWebParameter* getParam(const char* name) { return &parameters[name]; }
    size_t contentLength() const { return body_length; }
    void onDisconnect(std::function<void()> handler) { disconnect_handler = std::move(handler); }
    void disconnect() { if (disconnect_handler) disconnect_handler(); }
    AsyncWebServerResponse* beginResponse(const char* type, size_t length, ResponseFiller filler) {
        if (fail_response_allocation) return nullptr;
        return new (std::nothrow) AsyncWebServerResponse(200, type, length, std::move(filler));
    }

    void send(int code, const char* = nullptr, const char* body = nullptr) {
        response_code = code;
        response_body = body ? body : "";
    }
    void send(AsyncWebServerResponse* value) {
        response = value;
        response_code = value ? value->code : 500;
    }
};

typedef std::function<void(AsyncWebServerRequest*)> ArRequestHandlerFunction;
typedef std::function<void(AsyncWebServerRequest*, uint8_t*, size_t, size_t, size_t)> ArBodyHandlerFunction;
typedef int WebRequestMethodComposite;

#define HTTP_GET     0b00000001
#define HTTP_POST    0b00000010
#define HTTP_DELETE  0b00000100
#define HTTP_PUT     0b00001000
#define HTTP_OPTIONS 0b01000000
