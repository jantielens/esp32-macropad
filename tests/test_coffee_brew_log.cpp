#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <cassert>
#include <cstring>
#include <limits>
#include <thread>

#include "bounded_psram_json_allocator.h"
#include "device_classes/coffee_scale/brew/brew_history.h"
#include "device_classes/coffee_scale/brew/brew_log.h"

FakeIndexedStorage LittleFS;
void storage_publish_usage(bool) {}

static uint16_t log_count() {
    uint16_t ids[BREW_LOG_MAX_BREWS + 2], count;
    bool truncated;
    assert(brew_log_list_ids(ids, BREW_LOG_MAX_BREWS + 2, &count, &truncated));
    assert(!truncated);
    return count;
}

int main() {
    BrewStage stage = {};
    strlcpy(stage.name, "Stage\"\\\n", sizeof(stage.name));
    strlcpy(stage.capture_key, "cap\"\\", sizeof(stage.capture_key));
    stage.target_weight = 100;
    stage.on_exit = EFFECT_CAPTURE_WEIGHT;

    BrewTemplate brew = {};
    strlcpy(brew.name, "brew\"\\\n", sizeof(brew.name));
    strlcpy(brew.display_name, "Caf\xc3\xa9\n", sizeof(brew.display_name));
    strlcpy(brew.description, "Quote\" slash\\\x01", sizeof(brew.description));
    brew.stages = &stage;
    brew.stage_count = 1;

    BrewCapture capture = {};
    strlcpy(capture.key, "cap\"\\", sizeof(capture.key));
    strlcpy(capture.label, "L\"\\\n\xc3\xa9", sizeof(capture.label));
    strlcpy(capture.unit, "g\n", sizeof(capture.unit));
    capture.value = 12.5f;
    BrewMarker marker = {};
    strlcpy(marker.label, "M\"\\\x01", sizeof(marker.label));

    brew_log_init();
    const float nonfinite = std::numeric_limits<float>::quiet_NaN();
    BrewSample invalid_sample = {nonfinite, 1};
    assert(brew_log_save(1000, 100, &brew, 10, &invalid_sample, 1, &marker, 1, &capture, 1) == 0);
    capture.value = nonfinite;
    assert(brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 0);
    capture.value = 12.5f;
    assert(brew_log_save(1000, nonfinite, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 0);
    assert(!LittleFS.exists("/brews/0001.json"));
    assert(brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 1);
    auto it = LittleFS.files.find("/brews/0001.json");
    assert(it != LittleFS.files.end());
    JsonDocument doc;
    assert(!deserializeJson(doc, it->second.data(), it->second.size()));
    assert(!std::strcmp(doc["fields"][0]["value"].as<const char*>(), brew.name));
    assert(!std::strcmp(doc["fields"][6]["key"].as<const char*>(), capture.key));
    assert(!std::strcmp(doc["fields"][6]["label"].as<const char*>(), capture.label));
    assert(!std::strcmp(doc["fields"][6]["unit"].as<const char*>(), capture.unit));
    assert(!std::strcmp(doc["markers"][0]["label"].as<const char*>(), marker.label));
    assert(!std::strcmp(doc["template_info"]["display_name"].as<const char*>(), brew.display_name));
    assert(!std::strcmp(doc["template_info"]["description"].as<const char*>(), brew.description));
    assert(doc["template_info"]["targets"][stage.name]["weight"] == 100);
    assert(doc["template_info"]["field_targets"][stage.capture_key] == 100);

    uint16_t id = 0;
    assert(brew_history_parse_id("0001.json", &id) && id == 1);
    assert(!brew_history_parse_id("0001.json.bak", &id));
    assert(!brew_history_parse_id("0001.txt", &id));
    assert(!brew_history_parse_id("65536.json", &id));
    assert(!brew_history_parse_id("0.json", &id));

    BrewSample samples[BREW_SERIES_MAX_SAMPLES];
    for (auto& sample : samples) {
        sample.weight = 1234567.8f;
        sample.flow = 12345.67f;
    }
    assert(brew_log_save(600000, 100, &brew, 10, samples, BREW_SERIES_MAX_SAMPLES,
                         &marker, 1, &capture, 1) == 2);
    assert(LittleFS.files["/brews/0002.json"].size() > 8192);
    File file = LittleFS.open("/brews/0002.json");
    BoundedPsramJsonAllocator allocator(BREW_HISTORY_SUMMARY_BYTES);
    JsonDocument summary(&allocator);
    assert(brew_history_read_summary(file, summary, true) == BrewHistoryReadResult::Ok);
    assert(summary["fields"].is<JsonArray>());
    assert(!std::strcmp(summary["template_info"]["display_name"], brew.display_name));
    assert(!std::strcmp(summary["markers"][0]["label"], marker.label));
    assert(!summary.containsKey("series"));
    file.close();

    file = LittleFS.open("/brews/0002.json");
    BoundedPsramJsonAllocator too_small(1);
    JsonDocument exhausted(&too_small);
    assert(brew_history_read_summary(file, exhausted) == BrewHistoryReadResult::NoMemory);
    file.close();
    const char invalid[] = "{\"fields\":[";
    LittleFS.files["/brews/invalid.json"] = std::vector<uint8_t>(invalid, invalid + sizeof(invalid) - 1);
    file = LittleFS.open("/brews/invalid.json");
    assert(brew_history_read_summary(file, summary) == BrewHistoryReadResult::Invalid);
    file.close();

    const char import[] = "{\"v\":2,\"fields\":[],\"series\":{}}";
    LittleFS.short_write = true;
    assert(brew_log_import_raw(import, sizeof(import) - 1) == 0);
    assert(!LittleFS.exists("/brews/0003.json"));
    LittleFS.short_write = false;
    LittleFS.short_read_path = "/brews/0003.json.tmp";
    assert(brew_log_import_raw(import, sizeof(import) - 1) == 0);
    assert(!LittleFS.exists("/brews/0003.json"));
    LittleFS.short_read_path.clear();
    LittleFS.fail_rename = true;
    assert(brew_log_import_raw(import, sizeof(import) - 1) == 0);
    assert(!LittleFS.exists("/brews/0003.json"));
    LittleFS.fail_rename = false;
    Preferences::ushorts["next_id"] = 3;
    Preferences::write_ok = false;
    assert(brew_log_import_raw(import, sizeof(import) - 1) == 0);
    assert(!LittleFS.exists("/brews/0003.json"));
    Preferences::write_ok = true;
    Preferences::fail_ushort_key = "next_id";
    LittleFS.fail_remove_path = "/brews/0003.json.tmp";
    assert(brew_log_import_raw(import, sizeof(import) - 1) == 0);
    assert(!LittleFS.exists("/brews/0003.json"));
    assert(LittleFS.exists("/brews/0003.json.tmp"));
    Preferences::fail_ushort_key.clear();
    LittleFS.fail_remove_path.clear();
    brew_log_init();
    uint16_t first = 0, second = 0;
    std::thread a([&] { first = brew_log_import_raw(import, sizeof(import) - 1); });
    std::thread b([&] { second = brew_log_import_raw(import, sizeof(import) - 1); });
    a.join();
    b.join();
    assert(first && second && first != second);
    assert((first == 3 && second == 4) || (first == 4 && second == 3));
    assert(LittleFS.files["/brews/0003.json"].size() == sizeof(import) - 1);
    assert(LittleFS.files["/brews/0004.json"].size() == sizeof(import) - 1);

    LittleFS.files.clear();
    Preferences::ushorts["next_id"] = 201;
    for (unsigned i = 1; i <= BREW_LOG_MAX_BREWS; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "/brews/%04u.json", i);
        LittleFS.files[path] = std::vector<uint8_t>(import, import + sizeof(import) - 1);
    }
    LittleFS.short_write = true;
    assert(brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 0);
    assert(LittleFS.exists("/brews/0001.json"));
    assert(log_count() == BREW_LOG_MAX_BREWS);
    LittleFS.short_write = false;
    LittleFS.fail_rename = true;
    assert(brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 0);
    assert(LittleFS.exists("/brews/0001.json"));
    assert(!LittleFS.exists("/brews/0201.json"));
    LittleFS.fail_rename = false;
    Preferences::ushorts["next_id"] = 201;
    Preferences::write_ok = false;
    assert(brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 0);
    assert(LittleFS.exists("/brews/0001.json"));
    assert(!LittleFS.exists("/brews/0201.json"));
    Preferences::write_ok = true;
    LittleFS.fail_remove_path = "/brews/0001.json";
    assert(brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 201);
    assert(LittleFS.exists("/brews/0001.json"));
    assert(LittleFS.exists("/brews/0201.json"));
    assert(Preferences::ushorts["next_id"] == 202);
    assert(log_count() == BREW_LOG_MAX_BREWS + 1);
    brew_log_init();
    assert(LittleFS.exists("/brews/0201.json"));
    LittleFS.fail_remove_path.clear();
    assert(brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 202);
    assert(!LittleFS.exists("/brews/0001.json"));
    assert(!LittleFS.exists("/brews/0002.json"));
    assert(LittleFS.exists("/brews/0201.json"));
    assert(log_count() == BREW_LOG_MAX_BREWS);

    LittleFS.fail_remove_path = "/brews/0003.json";
    assert(brew_log_delete(3) == BrewLogDeleteResult::Failed);
    uint16_t removed = 0;
    assert(brew_log_clear(&removed) == BrewLogDeleteResult::Failed);
    assert(LittleFS.exists("/brews/0003.json"));
    LittleFS.fail_remove_path.clear();
    assert(brew_log_delete(3) == BrewLogDeleteResult::Ok);
    assert(brew_log_delete(3) == BrewLogDeleteResult::NotFound);
    assert(brew_log_clear(&removed) == BrewLogDeleteResult::Ok);
    assert(log_count() == 0);

    Preferences::ushorts["next_id"] = UINT16_MAX;
    assert(brew_log_import_raw(import, sizeof(import) - 1) == UINT16_MAX);
    assert(brew_log_import_raw(import, sizeof(import) - 1) == 1);
    assert(log_count() == 2);

    uint16_t saved = 0, imported = 0;
    std::thread c([&] {
        saved = brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1);
    });
    std::thread d([&] { imported = brew_log_import_raw(import, sizeof(import) - 1); });
    c.join();
    d.join();
    assert(saved && imported && saved != imported);
    assert(log_count() == 4);

    LittleFS.files.clear();
    Preferences::ushorts["next_id"] = 15;
    for (unsigned i = 0; i < BREW_LOG_MAX_BREWS; ++i) {
        unsigned wrapped_id = (65349 + i) % UINT16_MAX + 1;
        char path[32];
        snprintf(path, sizeof(path), "/brews/%04u.json", wrapped_id);
        LittleFS.files[path] = std::vector<uint8_t>(import, import + sizeof(import) - 1);
    }
    assert(brew_log_save(1000, 100, &brew, 10, nullptr, 0, &marker, 1, &capture, 1) == 15);
    assert(!LittleFS.exists("/brews/65350.json"));
    assert(LittleFS.exists("/brews/0001.json"));
    assert(log_count() == BREW_LOG_MAX_BREWS);
    uint16_t ids[20];
    uint16_t count = 0;
    bool truncated = false;
    assert(brew_log_list_ids(ids, 20, &count, &truncated));
    assert(count == 20 && truncated);
    assert(ids[0] == 15 && ids[14] == 1 && ids[15] == UINT16_MAX && ids[19] == 65531);
}
