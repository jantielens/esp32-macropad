// Compile the production entity-discovery path with a local display fixture.
#include "pad_config.h"
#undef HAS_HOME_ASSISTANT
#define HAS_HOME_ASSISTANT 1
#include <vector>
#include "../../src/app/binding_sources.cpp"
#include "../../src/app/ha_binding.cpp"

void template_discovery_init() {
    ha_binding_init();
}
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
