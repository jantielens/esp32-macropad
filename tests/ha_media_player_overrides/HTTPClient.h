#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <strings.h>
#include <string>

constexpr int HTTP_CODE_OK = 200;
constexpr int HTTPC_DISABLE_FOLLOW_REDIRECTS = 0;
extern std::string test_http_body;
extern int test_http_status;
extern int test_http_length;
extern bool test_http_paused;
extern bool test_http_open;
extern void (*test_http_on_read)();

class String {
public:
    String(const char* value = "") : value_(value) {}
    size_t length() const { return value_.length(); }
    const char* c_str() const { return value_.c_str(); }
    bool equalsIgnoreCase(const char* value) const { return !strcasecmp(value_.c_str(), value); }
private:
    std::string value_;
};

class WiFiClient {
public:
    virtual ~WiFiClient() = default;
    virtual uint8_t connected() { return test_http_open || position_ < test_http_body.size(); }
    virtual int available() {
        return test_http_paused ? 0 : static_cast<int>(test_http_body.size() - position_);
    }
    virtual int read() {
        uint8_t byte;
        return read(&byte, 1) == 1 ? byte : -1;
    }
    virtual int read(uint8_t* data, size_t size) {
        if (test_http_on_read) test_http_on_read();
        const size_t count = std::min(size, test_http_body.size() - position_);
        memcpy(data, test_http_body.data() + position_, count);
        position_ += count;
        return static_cast<int>(count);
    }
private:
    size_t position_ = 0;
};

class HTTPClient {
public:
    void setConnectTimeout(int) {}
    void setTimeout(int) {}
    void setFollowRedirects(int) {}
    void setReuse(bool) {}
    bool begin(WiFiClient&, const char*, uint16_t, const char*, bool) { return true; }
    void collectHeaders(const char**, size_t) {}
    int GET() { return test_http_status; }
    String header(const char* name) const {
        return String(!strcmp(name, "Content-Type") ? "audio/mpeg" : "");
    }
    int getSize() const { return test_http_length; }
    void end() {}
};
