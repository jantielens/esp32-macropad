#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <cassert>
#include <cstdlib>
#include <cstring>

#include "device_classes/coffee_scale/brew/brew_log.h"
#include "device_classes/coffee_scale/brew/brew_manager.h"
#include "device_classes/coffee_scale/brew/brew_templates.h"
#include "device_classes/coffee_scale/brew/brew_template_loader.h"
#include "device_classes/coffee_scale/scale_hal.h"
#include "fs_health.h"
#include "ota_activity.h"

FakeIndexedStorage LittleFS;
extern "C" void fs_health_get(FSHealthStats* out) { *out = {}; }
extern "C" void fs_health_set_storage_usage(uint64_t, uint64_t) {}
static bool fail_allocation = false;
void* heap_caps_malloc(size_t size, uint32_t) { return fail_allocation ? nullptr : malloc(size); }
void heap_caps_free(void* ptr) { free(ptr); }

static float weight = 0;
static ScaleOperationState tare_state = ScaleOperationState::Pending;
float scale_get_weight() { return weight; }
float scale_get_weight_ema() { return weight; }
float scale_get_flow_rate() { return 1.5f; }
const char* scale_get_status() { return "idle"; }
bool scale_request_tare_no_persist(uint32_t* id) { if (id) *id = 1; return true; }
bool scale_operation_status(uint32_t id, ScaleOperationStatus& status) {
    status = {id, tare_state, tare_state == ScaleOperationState::Failed ? "sensor timeout" : nullptr};
    return id != 0;
}

static BrewStatusSnapshot brew_status() {
    BrewStatusSnapshot status;
    brew_status_snapshot(status);
    return status;
}

int main() {
    brew_templates_init();
    brew_log_init();
    brew_manager_init();

    assert(brew_start("free_pour"));
    assert(!brew_reset());
    brew_tick();
    assert(brew_status().phase == BREW_ACTIVE);
    assert(brew_next());
    brew_tick();
    weight = 10;
    brew_tick();
    assert(brew_status().stage_index == 1);
    tare_state = ScaleOperationState::Failed;
    brew_tick();
    assert(brew_status().stage_index == 1);
    BrewStatusSnapshot waiting;
    brew_status_snapshot(waiting);
    assert(!strcmp(waiting.error, "sensor timeout"));
    tare_state = ScaleOperationState::Succeeded;
    fail_allocation = true;
    brew_tick();
    assert(brew_status().stage_index == 1);
    brew_status_snapshot(waiting);
    assert(!strcmp(waiting.error, "Brew series allocation failed"));
    fail_allocation = false;
    brew_tick();
    assert(brew_status().stage_index == 2);

    const char replacement[] =
        R"({"v":1,"name":"free_pour","display_name":"Replacement","stages":[{"name":"Ready","type":"manual"}]})";
    char name[24], error[80];
    assert(brew_template_store_save(replacement, strlen(replacement), name, sizeof(name), error, sizeof(error))
           == BrewTemplateStoreResult::Ok);
    assert(brew_status().phase == BREW_ACTIVE);
    assert(brew_status().stage_index == 2);

    assert(ota_activity_try_begin());
    assert(brew_stop());
    brew_tick();
    assert(!strcmp(brew_save_status(), "pending"));
    assert(!LittleFS.exists("/brews/0001.json"));
    ota_activity_finish();
    LittleFS.short_write = true;
    brew_tick();
    assert(!strcmp(brew_save_status(), "failed"));
    assert(!brew_reset());
    assert(!brew_start());
    assert(!LittleFS.exists("/brews/0001.json"));

    LittleFS.short_write = false;
    Preferences::write_ok = false;
    LittleFS.fail_remove_path = "/brews/0001.json.tmp";
    assert(brew_retry_save());
    brew_tick();
    assert(!strcmp(brew_save_status(), "failed"));
    assert(!LittleFS.exists("/brews/0001.json"));
    Preferences::write_ok = true;
    LittleFS.fail_remove_path.clear();
    assert(brew_retry_save());
    brew_tick();
    assert(!strcmp(brew_save_status(), "none"));
    assert(LittleFS.exists("/brews/0001.json"));
    JsonDocument doc;
    const auto& data = LittleFS.files["/brews/0001.json"];
    assert(!deserializeJson(doc, data.data(), data.size()));
    assert(strcmp(doc["template_info"]["display_name"] | "", "Replacement"));
    assert(doc["series"]["weight"].is<JsonArray>());

    assert(brew_reset());
    brew_tick();
    assert(brew_start());
    brew_tick();
    assert(brew_status().phase == BREW_ACTIVE);
    assert(!strcmp(brew_status().display_name, "Replacement"));

    const char first[] =
        R"({"v":1,"name":"free_pour","display_name":"Stored","stages":[{"name":"Ready","type":"manual"}]})";
    const char second[] =
        R"({"v":1,"name":"free_pour","display_name":"Rejected","stages":[{"name":"Ready","type":"manual"}]})";
    assert(brew_template_store_save(first, strlen(first), name, sizeof(name), error, sizeof(error))
           == BrewTemplateStoreResult::Ok);
    assert(brew_status().phase == BREW_ACTIVE);
    assert(!strcmp(brew_status().display_name, "Replacement"));
    assert(brew_reset());
    assert(brew_template_store_save(second, strlen(second), name, sizeof(name), error, sizeof(error))
           == BrewTemplateStoreResult::Ok);
    BrewTemplateSummary stored;
    assert(brew_template_summary_find("free_pour", stored));
    assert(!strcmp(stored.display_name, "Rejected"));
    brew_tick();
    assert(brew_status().phase == BREW_IDLE);
    assert(brew_start("free_pour"));
    brew_tick();
    assert(!strcmp(brew_status().display_name, "Rejected"));
    bool reset_to_default;
    assert(brew_template_store_delete("free_pour", reset_to_default) == BrewTemplateStoreResult::Ok);
    brew_tick();
    assert(brew_status().phase == BREW_ACTIVE);
    assert(!strcmp(brew_status().display_name, "Rejected"));
    assert(brew_reset());
    brew_tick();

    weight = 0;
    assert(brew_hint_template("rao_v60"));
    brew_tick();
    assert(!strcmp(brew_status().next_label, "Start"));
    assert(!brew_status().instruction[0]);
    assert(!brew_status().stage_status[0]);
    assert(!brew_status().automatic);
    assert(brew_advance());
    brew_tick();
    assert(!strcmp(brew_status().next_label, "Tare"));
    assert(brew_status().instruction[0]);
    for (unsigned i = 0; i < 3; ++i) {
        assert(brew_advance());
        brew_tick();
    }
    assert(!strcmp(brew_status().next_label, "Waiting"));
    assert(brew_status().automatic);
    weight = 10;
    brew_tick();
    assert(!strcmp(brew_status().stage_name, "Bloom"));
    assert(!strcmp(brew_status().next_label, "Stop"));
    assert(!brew_status().automatic);
    assert(brew_status().stage_flow_guidance_active);
    assert(brew_status().stage_transition == STAGE_AUTO_TIME);
    weight = 50;
    brew_tick();
    assert(!brew_status().stage_flow_guidance_active);
    assert(brew_status().stage_flow_target == 3);
    assert(brew_status().phase == BREW_ACTIVE);
    assert(brew_advance());
    brew_tick();
    assert(brew_status().phase == BREW_DONE);
    assert(!strcmp(brew_status().next_label, "Start"));
    assert(!strcmp(brew_status().instruction, "Brew complete."));
    assert(!brew_status().stage_status[0]);
    assert(brew_reset());
    brew_tick();

    const char visual_contract[] = R"({
        "v":1,"name":"visual_contract","stages":[
            {"name":"Second pour","type":"manual","target_weight":150,"weight_progress_start":50,
             "target_flow_rate":4,"target_time_s":75,"flow_guidance":"until_weight_target"},
            {"name":"Continuous","type":"manual","target_weight":100,"target_flow_rate":3}
        ]})";
    assert(brew_template_store_save(visual_contract, strlen(visual_contract), name, sizeof(name), error, sizeof(error))
           == BrewTemplateStoreResult::Ok);
    weight = 70;
    assert(brew_start("visual_contract"));
    brew_tick();
    assert(brew_status().stage_weight_start == 50);
    assert(brew_status().stage_weight_added == 20);
    assert(brew_status().stage_weight_amount == 100);
    assert(brew_status().stage_flow_guidance_active);
    assert(brew_status().stage_transition == STAGE_MANUAL);
    weight = 40;
    brew_tick();
    assert(brew_status().stage_weight_added == 0);
    weight = 160;
    brew_tick();
    assert(brew_status().stage_weight_added == 110);
    assert(!brew_status().stage_flow_guidance_active);
    assert(brew_status().stage_time_target_ms == 75000);
    assert(brew_next());
    brew_tick();
    assert(brew_status().stage_flow_guidance_active);
    assert(brew_status().stage_weight_start == 0);
    assert(brew_reset());
    brew_tick();
    assert(brew_status().stage_weight_amount == 0);
    assert(!brew_status().stage_flow_guidance_active);

    BrewTemplateRegistry effects_registry;
    brew_template_registry_init(effects_registry);
    auto* effects_template = new BrewTemplate{};
    auto* effects_stages = new BrewStage[2]{};
    strlcpy(effects_template->name, "effects", sizeof(effects_template->name));
    strlcpy(effects_template->idle_instruction, "Set out your brewer.", sizeof(effects_template->idle_instruction));
    strlcpy(effects_template->done_instruction, "Remove the vessel.", sizeof(effects_template->done_instruction));
    effects_template->stages = effects_stages;
    effects_template->stage_count = 2;
    effects_template->is_dynamic = true;
    effects_stages[0].type = STAGE_AUTO_WEIGHT;
    effects_stages[0].auto_threshold = 1;
    effects_stages[1].type = STAGE_MANUAL;
    effects_stages[1].on_exit = EFFECT_CAPTURE_DOSE;
    assert(brew_template_registry_register(effects_registry, effects_template));
    brew_template_registry_publish(effects_registry);
    assert(brew_hint_template("effects"));
    brew_tick();
    assert(!strcmp(brew_status().instruction, "Set out your brewer."));
    assert(!brew_status().stage_status[0]);
    assert(brew_start("effects"));
    brew_tick();
    assert(brew_status().stage_index == 1);
    fail_allocation = true;
    assert(brew_next());
    brew_tick();
    assert(brew_status().phase == BREW_ACTIVE);
    assert(brew_status().dose_weight == 0);
    fail_allocation = false;
    assert(brew_next());
    brew_tick();
    assert(brew_status().phase == BREW_DONE);
    assert(brew_status().dose_weight == weight);
    assert(!strcmp(brew_status().instruction, "Remove the vessel."));
    assert(!brew_status().stage_status[0]);

    const char imported[] = "{\"v\":2,\"fields\":[],\"series\":{}}";
    Preferences::ushorts["next_id"] = 60000;
    assert(ota_activity_try_begin());
    assert(brew_log_import_raw(imported, strlen(imported)) == 0);
    assert(!LittleFS.exists("/brews/60000.json"));
    ota_activity_finish();
    assert(brew_log_import_raw(imported, strlen(imported)) == 60000);
}
