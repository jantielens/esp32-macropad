// Compile the production discovery path with transport boundary doubles. The
// display fixture itself stays network-free, as it does on non-MQTT boards.
#include "pad_config.h"
#include "../mqtt_sub_store_test_support.h"
#undef HAS_HA_LIVE
#define HAS_HA_LIVE 1
#include <set>
#include <vector>
#include "../../src/app/binding_sources.cpp"
#include "../../src/app/mqtt_sub_store.cpp"
#include "../../src/app/mqtt_binding.cpp"
#include "../../src/app/ha_binding.cpp"

MqttManager mqtt_manager;
static std::set<std::string> saved_topics;

void mqtt_sub_store_test_record_owner(const char* topic, MqttSubscriptionOwner owner, bool active) {
    if (owner != MqttSubscriptionOwner::SavedBindings) return;
    if (active) saved_topics.insert(topic);
    else saved_topics.erase(topic);
}
void template_discovery_init() {
    mqtt_sub_store_init();
    mqtt_binding_init();
    ha_binding_init();
}
bool template_reconcile_mqtt() { return mqtt_sub_store_subscribe_all(); }
bool template_mqtt_saved(const char* topic) { return saved_topics.count(topic) != 0; }
std::vector<std::string> template_discover_ha() {
    std::vector<std::string> result;
    binding_sources_visit([](const char* value, void* context) {
        ha_binding_collect_entities(value, [](const char* entity, void* context) {
            static_cast<std::vector<std::string>*>(context)->emplace_back(entity);
        }, context);
    }, &result);
    return result;
}
void ha_live_status(HaLiveStatus& status) { status = {}; }
HaLiveRead ha_live_read(const char* entity, const char*, char*, size_t) {
    return entity && strchr(entity, '.') ? HaLiveRead::Unavailable : HaLiveRead::Invalid;
}
