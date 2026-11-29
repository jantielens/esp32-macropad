#include <Arduino.h>
#include <WiFi.h>
#include <esp_attr.h>
#include <esp_hosted.h>
#include <esp_hosted_ota.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp32-hal-hosted.h>
#include <mbedtls/sha256.h>

#include "c6_firmware.h"
#include "c6_update_policy.h"
#include "c6_updater_config.h"

#if C6_UPDATER_PROFILE == 5
#include "tab5_c6_power.h"
#endif

#if !CONFIG_ESP_HOSTED_ENABLED || !defined(CONFIG_IDF_TARGET_ESP32P4)
#error "The C6 updater requires ESP-Hosted on ESP32-P4"
#endif
#if C6_UPDATER_USB_SERIAL && (!ARDUINO_USB_CDC_ON_BOOT || !ARDUINO_USB_MODE)
#error "This C6 updater profile requires hardware USB Serial/JTAG for serial logs"
#endif
#if !C6_UPDATER_USB_SERIAL && ARDUINO_USB_CDC_ON_BOOT
#error "This C6 updater profile requires UART0 for serial logs"
#endif
#if C6_UPDATER_PROFILE < 1 || C6_UPDATER_PROFILE > 5
#error "Unsupported C6 updater board profile"
#endif

static constexpr C6Version TARGET_VERSION{2, 12, 13};
static constexpr size_t IMAGE_SIZE = 1226976;
static constexpr uint8_t IMAGE_SHA256[32] = {
    0xf8, 0x50, 0x99, 0x49, 0x82, 0x6c, 0x19, 0x7a,
    0x4f, 0xa3, 0xc7, 0x95, 0x89, 0x43, 0xb4, 0xe8,
    0x98, 0x5c, 0xff, 0xdf, 0xdf, 0x42, 0x04, 0xc2,
    0x84, 0x7d, 0x89, 0x53, 0x90, 0x51, 0x21, 0xc9,
};
static constexpr uint32_t VERIFY_MARKER = 0xc61213a5;
RTC_NOINIT_ATTR static uint32_t verify_marker;

static bool read_c6_version(C6Version& version) {
    for (unsigned attempt = 1; attempt <= 3; ++attempt) {
        esp_hosted_coprocessor_fwver_t current{};
        const esp_err_t err = esp_hosted_get_coprocessor_fwversion(&current);
        if (err == ESP_OK && (current.major1 || current.minor1 || current.patch1)) {
            version = {current.major1, current.minor1, current.patch1};
            return true;
        }
        if (err == ESP_OK) {
            Serial.printf("C6 version query %u/3 returned 0.0.0 (unknown).\n", attempt);
        } else {
            Serial.printf("C6 version query %u/3 failed: %s (%d)\n",
                          attempt, esp_err_to_name(err), static_cast<int>(err));
        }
        delay(500);
    }
    return false;
}

static void report_error(const char* operation, esp_err_t err) {
    Serial.printf("ERROR: %s: %s (%d)\n", operation, esp_err_to_name(err),
                  static_cast<int>(err));
    Serial.println("Update not verified. Do not remove power during an active transfer.");
    Serial.println("Check serial logs and the C6 recovery procedure before retrying.");
}

static void restore_p4_application() {
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* boot = esp_ota_get_boot_partition();
    const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
    if (!running || !boot || !other || boot->address != running->address ||
        !c6_restore_layout_matches(running->address, running->size, other->address, other->size) ||
        !((running->address == 0x10000 &&
           running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0 &&
           other->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ||
          (running->address == 0x650000 &&
           running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1 &&
           other->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0))) {
        Serial.println("ERROR: Unexpected P4 OTA slots or boot selection; automatic restore skipped.");
        Serial.println("Restore the Macropad P4 firmware over serial.");
        return;
    }

    Serial.printf("Selecting the other P4 OTA slot (%s) for restore...\n", other->label);
    const esp_err_t err = esp_ota_set_boot_partition(other);
    if (err != ESP_OK) {
        Serial.printf("ERROR: P4 restore selection failed: %s (%d)\n",
                      esp_err_to_name(err), static_cast<int>(err));
        Serial.println("Restore the Macropad P4 firmware over serial.");
        return;
    }
    Serial.println("P4 restore selected. Rebooting into the previous application.");
    Serial.flush();
    delay(1000);
    ESP.restart();
}

void setup() {
    Serial.begin(115200);
    delay(1500);
    const bool verifying = esp_reset_reason() == ESP_RST_SW && verify_marker == VERIFY_MARKER;
    verify_marker = 0;

    Serial.println("\n=== ESP32-P4 C6 firmware updater ===");
    Serial.printf("Target board family: %s; %s\n", C6_UPDATER_TARGET, C6_UPDATER_SERIAL_NAME);
    Serial.printf("Embedded image: %u bytes, ESP-Hosted %lu.%lu.%lu\n",
                  static_cast<unsigned>(sizeof(c6_firmware_bin)),
                  static_cast<unsigned long>(TARGET_VERSION.major),
                  static_cast<unsigned long>(TARGET_VERSION.minor),
                  static_cast<unsigned long>(TARGET_VERSION.patch));
    Serial.println("Do not remove power during the update.");

    uint32_t major, minor, patch;
    hostedGetHostVersion(&major, &minor, &patch);
    Serial.printf("P4 ESP-Hosted: %lu.%lu.%lu\n", static_cast<unsigned long>(major),
                  static_cast<unsigned long>(minor), static_cast<unsigned long>(patch));
    if (c6_update_decision(true, {major, minor, patch}, TARGET_VERSION) != C6Decision::Same) {
        Serial.println("ERROR: P4 host version does not match the embedded image; stopping.");
        return;
    }

    Serial.println("Checking embedded image size and SHA-256...");
    uint8_t digest[32];
    if (sizeof(c6_firmware_bin) != IMAGE_SIZE ||
        mbedtls_sha256(c6_firmware_bin, sizeof(c6_firmware_bin), digest, 0) != 0 ||
        memcmp(digest, IMAGE_SHA256, sizeof(digest)) != 0) {
        Serial.println("ERROR: Embedded image size or SHA-256 mismatch; nothing written.");
        return;
    }
    Serial.println("Embedded image verified.");

#if C6_UPDATER_PROFILE == 4
    if (!hostedSetPins(18, 19, 17, 16, 15, 14, 32)) {
        Serial.println("ERROR: Could not configure CrowPanel C6 SDIO pins; nothing written.");
        return;
    }
#elif C6_UPDATER_PROFILE == 5
    if (!tab5_c6_power_init()) {
        Serial.println("ERROR: Tab5 C6 initialization failed; nothing written.");
        return;
    }
#endif
    Serial.println("Starting ESP-Hosted SDIO; no Wi-Fi connection is required...");
    WiFi.persistent(false);
    if (!WiFi.mode(WIFI_STA)) {
        Serial.println("ERROR: Could not start ESP-Hosted station mode; nothing written.");
        return;
    }
    Serial.println("SDIO started; querying C6 firmware...");
    C6Version current{};
    const bool known = read_c6_version(current);
    if (known) {
        Serial.printf("C6 firmware: %lu.%lu.%lu\n", static_cast<unsigned long>(current.major),
                      static_cast<unsigned long>(current.minor),
                      static_cast<unsigned long>(current.patch));
    }
    const C6Decision decision = c6_update_decision(known, current, TARGET_VERSION);
    if (decision == C6Decision::Same) {
        Serial.println(verifying ? "SUCCESS: C6 version verified after reboot."
                                 : "Already current; no update needed and nothing written.");
        restore_p4_application();
        return;
    }
    if (verifying) {
        Serial.println("ERROR: C6 target version not verified after reboot; no retry started.");
        return;
    }
    if (decision == C6Decision::Unknown) {
        Serial.println("ERROR: C6 version unknown; refusing to write.");
        return;
    }
    if (decision == C6Decision::Newer) {
        Serial.println("ERROR: C6 firmware is newer; refusing to downgrade.");
        return;
    }

    Serial.println("Starting C6 OTA...");
    esp_err_t err = esp_hosted_slave_ota_begin();
    if (err != ESP_OK) {
        report_error("OTA begin", err);
        return;
    }
    uint8_t chunk[1024];
    size_t offset = 0;
    unsigned next_percent = 10;
    const uint32_t started = millis();
    while (offset < sizeof(c6_firmware_bin)) {
        const size_t remaining = sizeof(c6_firmware_bin) - offset;
        const size_t length = remaining < sizeof(chunk) ? remaining : sizeof(chunk);
        memcpy(chunk, c6_firmware_bin + offset, length);
        err = esp_hosted_slave_ota_write(chunk, length);
        if (err != ESP_OK) {
            Serial.printf("Transfer stopped at %u/%u bytes.\n", static_cast<unsigned>(offset),
                          static_cast<unsigned>(sizeof(c6_firmware_bin)));
            report_error("OTA write", err);
            return;
        }
        offset += length;
        const unsigned percent = static_cast<unsigned>((offset * 100) / sizeof(c6_firmware_bin));
        if (percent >= next_percent || offset == sizeof(c6_firmware_bin)) {
            Serial.printf("Transfer: %u%% (%u/%u bytes, %lu ms)\n", percent,
                          static_cast<unsigned>(offset), static_cast<unsigned>(sizeof(c6_firmware_bin)),
                          static_cast<unsigned long>(millis() - started));
            next_percent = percent + 10;
        }
        delay(1);
    }

    Serial.println("Finalizing C6 image...");
    err = esp_hosted_slave_ota_end();
    if (err != ESP_OK) {
        report_error("OTA finalization", err);
        return;
    }
    Serial.println("C6 accepted the image.");
    if (c6_update_decision(true, current, {2, 6, 0}) != C6Decision::Older) {
        Serial.println("Activating C6 image; the SDIO connection will restart...");
        err = esp_hosted_slave_ota_activate();
        if (err != ESP_OK) {
            report_error("OTA activation", err);
            return;
        }
    } else {
        Serial.println("C6 firmware predates the activation command; rebooting to apply.");
    }
    Serial.println("Rebooting P4 to verify the C6 version. Keep serial connected.");
    Serial.flush();
    verify_marker = VERIFY_MARKER;
    delay(1000);
    ESP.restart();
}

void loop() {
    delay(1000);
}
