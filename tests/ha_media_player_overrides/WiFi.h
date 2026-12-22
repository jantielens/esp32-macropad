#pragma once

constexpr int WL_CONNECTED = 3;
extern int test_wifi_status;
struct TestWiFi {
    int status() const { return test_wifi_status; }
};
extern TestWiFi WiFi;
