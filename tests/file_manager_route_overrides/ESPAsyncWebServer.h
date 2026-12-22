#pragma once

#include <Arduino.h>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

constexpr int HTTP_GET = 1;
constexpr int HTTP_POST = 2;
constexpr int HTTP_DELETE = 4;
constexpr int HTTP_OPTIONS = 8;

struct AsyncWebHeader {
    String text;
    const String& value() const { return text; }
};
using AsyncWebParameter = AsyncWebHeader;

struct AsyncClient {
    void setRxTimeout(unsigned) {}
    void close() { closed = true; }
    bool closed = false;
};

class AsyncWebServerRequest;
class AsyncWebServerResponse {
public:
    using Filler = std::function<size_t(uint8_t*, size_t, size_t)>;
    virtual ~AsyncWebServerResponse() = default;
    virtual bool _sourceValid() const { return true; }
    virtual bool _finished() const { return true; }
    virtual bool _failed() const { return false; }
    virtual void _respond(AsyncWebServerRequest*) {}
    virtual size_t _ack(AsyncWebServerRequest*, size_t, uint32_t) { return 0; }
    void addHeader(const char* name, const char* value) { _headers.emplace_back(name, value); }
    void addHeader(const std::pair<String, String>& value) { _headers.push_back(value); }
    int code = 200;
    String body;
    Filler filler;
protected:
    std::vector<std::pair<String, String>> _headers;
};

class AsyncWebServerRequest {
public:
    ~AsyncWebServerRequest() { delete response; }
    String path;
    int verb = HTTP_GET;
    bool authorized = true;
    String mime = "application/octet-stream";
    size_t body_length = 0;
    std::map<std::string, AsyncWebHeader> headers;
    std::map<std::string, AsyncWebParameter> parameters;
    void* _tempObject = nullptr;
    AsyncWebServerResponse* response = nullptr;
    AsyncWebServerResponse* generated = nullptr;
    AsyncClient connection;
    std::function<void()> disconnected;
    const String& url() const { return path; }
    int method() const { return verb; }
    AsyncClient* client() { return &connection; }
    bool hasHeader(const char* name) const { return headers.count(name) != 0; }
    const AsyncWebHeader* getHeader(const char* name) const { return &headers.at(name); }
    bool hasParam(const char* name) const { return parameters.count(name) != 0; }
    AsyncWebParameter* getParam(const char* name) { return &parameters.at(name); }
    const String& contentType() const { return mime; }
    size_t contentLength() const { return body_length; }
    AsyncWebServerResponse* getResponse() const { return response; }
    void onDisconnect(std::function<void()> callback) { disconnected = std::move(callback); }
    void disconnect() {
        if (disconnected) disconnected();
        delete response;
        response = nullptr;
    }
    AsyncWebServerResponse* beginResponse(int code, const char*, const String& body) {
        auto* result = new AsyncWebServerResponse;
        result->code = code;
        result->body = body;
        generated = result;
        return result;
    }
    AsyncWebServerResponse* beginResponse(const char*, size_t, AsyncWebServerResponse::Filler filler) {
        auto* result = new AsyncWebServerResponse;
        result->filler = std::move(filler);
        generated = result;
        return result;
    }
    void send(AsyncWebServerResponse* value) { response = value; }
    void send(int code, const char*, const char* body) {
        send(beginResponse(code, "application/json", String(body)));
    }
};

struct AsyncURIMatcher {
    static AsyncURIMatcher prefix(const char*) { return {}; }
};
using RequestHandler = std::function<void(AsyncWebServerRequest*)>;
using BodyHandler = std::function<void(AsyncWebServerRequest*, uint8_t*, size_t, size_t, size_t)>;

struct TestFileRoute {
    int method;
    RequestHandler handler;
    BodyHandler body;
    std::function<bool(AsyncWebServerRequest*)> filter;
    TestFileRoute& setFilter(std::function<bool(AsyncWebServerRequest*)> callback) {
        filter = std::move(callback);
        return *this;
    }
};
class AsyncWebServer {
public:
    std::vector<TestFileRoute> routes;
    TestFileRoute& on(AsyncURIMatcher, int method, RequestHandler handler,
                      void* = nullptr, BodyHandler body = nullptr) {
        routes.push_back({method, std::move(handler), std::move(body), {}});
        return routes.back();
    }
    TestFileRoute& route(AsyncWebServerRequest& request) {
        for (auto& item : routes) if (item.method == request.verb && item.filter(&request)) return item;
        std::abort();
    }
};
