#include "ha_live_state.h"
#include "ha_lookup_data.h"
#include "ha_lookup.h"
#include "bounded_psram_json_allocator.h"
#include <gtest/gtest.h>
#include <string>
#include <vector>
#include "binding_template.h"
#include "expr_binding.h"
#include "ha_binding.h"
#include "ha_live.h"
#include "pad_binding.h"
#include "mqtt_sub_store.h"

void mqtt_sub_store_ensure_binding_subscribed(const char*) {}

static bool thermostat_connected = true;
static std::string thermostat_snapshot;

void ha_live_status(HaLiveStatus& status) {
    status = {true, thermostat_connected, 1, 0, 0, "test", ""};
}

HaLiveRead ha_live_read(const char* entity, const char* path, char* value, size_t size) {
    if (!ha_live_valid_entity(entity)) return HaLiveRead::Invalid;
    if (!thermostat_connected) return HaLiveRead::Unavailable;
    ArduinoJson::JsonDocument snapshot;
    if (deserializeJson(snapshot, thermostat_snapshot)) return HaLiveRead::Unavailable;
    if (!ha_live_state_available(snapshot.as<ArduinoJson::JsonVariantConst>())) return HaLiveRead::Unavailable;
    return ha_live_extract(thermostat_snapshot.c_str(), path, value, size);
}

namespace {
using namespace ArduinoJson;
const char* entity = "sensor.power";

void reference(HaLiveEntry& entry, const char* id, bool saved, uint32_t now) {
    snprintf(entry.entity, sizeof(entry.entity), "%s", id);
    ++entry.generation;
    entry.reference(saved, now);
}

TEST(HaLive, SubscriptionChurnPreservesSavedOwnershipAndSnapshot) {
    std::vector<HaLiveEntry> entries(HA_LIVE_MAX_ENTITIES);
    HaLiveSubscriptions subscriptions;
    HaLiveCommand command;
    reference(entries[0], "sensor.saved", true, 100);
    ASSERT_EQ(subscriptions.next(entries.data(), 100, command), nullptr);
    const auto saved_id = command.id;
    ASSERT_TRUE(subscriptions.awaiting(saved_id));
    subscriptions.acknowledge();
    snprintf(entries[0].snapshot, sizeof(entries[0].snapshot),
             "%s", R"({"state":"42","attributes":{}})");
    entries[0].available = true;

    reference(entries[1], "sensor.preview", false, 200);
    ASSERT_EQ(subscriptions.next(entries.data(), 200, command), nullptr);
    const auto preview_id = command.id;
    EXPECT_GT(preview_id, saved_id);
    EXPECT_EQ(command.subscription, 0u);
    EXPECT_EQ(subscriptions.event_slot(saved_id, entries.data()), 0u);
    subscriptions.acknowledge();
    EXPECT_EQ(subscriptions.event_slot(preview_id, entries.data()), 1u);

    EXPECT_FALSE(entries[1].expire(60199));
    EXPECT_TRUE(entries[1].expire(60200));
    EXPECT_EQ(subscriptions.event_slot(preview_id, entries.data()), HA_LIVE_MAX_ENTITIES);
    ASSERT_EQ(subscriptions.next(entries.data(), 60200, command), nullptr);
    EXPECT_EQ(command.subscription, preview_id);
    EXPECT_GT(command.id, preview_id);
    subscriptions.acknowledge();
    ASSERT_EQ(subscriptions.next(entries.data(), 60201, command), nullptr);
    EXPECT_EQ(command.id, 0u);
    EXPECT_EQ(subscriptions.event_slot(saved_id, entries.data()), 0u);
    EXPECT_TRUE(entries[0].available);
    EXPECT_STREQ(entries[0].snapshot, R"({"state":"42","attributes":{}})");
}

TEST(HaLive, LateAcknowledgementsAndEventsCannotReachReusedOwnership) {
    std::vector<HaLiveEntry> entries(HA_LIVE_MAX_ENTITIES);
    HaLiveSubscriptions subscriptions;
    HaLiveCommand command;
    reference(entries[0], "sensor.preview", false, 0);
    ASSERT_EQ(subscriptions.next(entries.data(), 0, command), nullptr);
    const auto old_id = command.id;
    ASSERT_EQ(subscriptions.next(entries.data(), 1, command), nullptr);
    EXPECT_EQ(command.id, 0u); // Only one outstanding command.
    EXPECT_EQ(subscriptions.event_slot(old_id, entries.data()), HA_LIVE_MAX_ENTITIES);
    ASSERT_TRUE(entries[0].expire(60000));
    reference(entries[0], "sensor.preview", false, 60001);
    ASSERT_TRUE(subscriptions.awaiting(old_id));
    subscriptions.acknowledge(); // Late subscribe success still needs an unsubscribe.
    EXPECT_EQ(subscriptions.event_slot(old_id, entries.data()), HA_LIVE_MAX_ENTITIES);
    ASSERT_EQ(subscriptions.next(entries.data(), 60002, command), nullptr);
    const auto unsubscribe_id = command.id;
    EXPECT_EQ(command.subscription, old_id);
    EXPECT_FALSE(subscriptions.awaiting(old_id)); // Duplicate result is ignored.
    ASSERT_TRUE(entries[0].expire(120001));
    reference(entries[0], "sensor.replacement", true, 120002);
    EXPECT_EQ(subscriptions.event_slot(old_id, entries.data()), HA_LIVE_MAX_ENTITIES);
    ASSERT_TRUE(subscriptions.awaiting(unsubscribe_id));
    subscriptions.acknowledge();
    ASSERT_EQ(subscriptions.next(entries.data(), 120003, command), nullptr);
    const auto new_id = command.id;
    EXPECT_GT(new_id, unsubscribe_id);
    EXPECT_EQ(command.subscription, 0u);
    EXPECT_FALSE(subscriptions.awaiting(unsubscribe_id));
    EXPECT_TRUE(subscriptions.issued(old_id));
    EXPECT_FALSE(subscriptions.issued(new_id + 1));
    subscriptions.acknowledge();
    EXPECT_EQ(subscriptions.event_slot(old_id, entries.data()), HA_LIVE_MAX_ENTITIES);
    EXPECT_EQ(subscriptions.event_slot(new_id, entries.data()), 0u);
    // Ownership can also change while an event is decoded outside the mutex.
    ASSERT_TRUE(entries[0].saved);
    entries[0].saved = false;
    ASSERT_TRUE(entries[0].expire(120004));
    reference(entries[0], "sensor.replacement", true, 120005);
    EXPECT_EQ(subscriptions.event_slot(new_id, entries.data()), HA_LIVE_MAX_ENTITIES);
}

TEST(HaLive, PreviewRenewalPromotionDemotionAndClockWrap) {
    HaLiveEntry entry;
    reference(entry, "sensor.preview", false, UINT32_MAX - 10000);
    const auto generation = entry.generation;
    EXPECT_FALSE(entry.expire(49998));
    entry.reference(false, 49998);
    EXPECT_EQ(entry.generation, generation);
    EXPECT_FALSE(entry.expire(109997));
    entry.reference(true, 109997);
    entry.reference(false, 200000);
    EXPECT_TRUE(entry.saved);
    EXPECT_EQ(entry.preview_until, 0u);
    EXPECT_FALSE(entry.expire(300000));
    entry.saved = false; // Saved-pad reconciliation no longer discovers this entity.
    EXPECT_TRUE(entry.expire(300000));
    EXPECT_EQ(entry.entity[0], '\0');
    EXPECT_FALSE(entry.available);
    reference(entry, "sensor.wrap", false, UINT32_MAX - 59999);
    EXPECT_EQ(entry.preview_until, 0u); // Zero is a valid deadline at millis() wrap.
    EXPECT_FALSE(entry.expire(UINT32_MAX));
    EXPECT_TRUE(entry.expire(0));
}

TEST(HaLive, RetiresBeforeAddingAndNeverReusesConnectionRequestIds) {
    std::vector<HaLiveEntry> entries(HA_LIVE_MAX_ENTITIES);
    HaLiveSubscriptions subscriptions;
    HaLiveCommand command;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto id = "sensor.entity_" + std::to_string(i);
        reference(entries[i], id.c_str(), true, 0);
    }
    for (size_t i = 0; i < entries.size(); ++i) {
        ASSERT_EQ(subscriptions.next(entries.data(), 0, command), nullptr);
        EXPECT_EQ(command.id, i + 1);
        subscriptions.acknowledge();
    }
    entries[0].saved = false;
    ASSERT_TRUE(entries[0].expire(1));
    entries.back().saved = false;
    ASSERT_TRUE(entries.back().expire(1));
    reference(entries[0], "sensor.new", true, 2);
    ASSERT_EQ(subscriptions.next(entries.data(), 2, command), nullptr);
    EXPECT_EQ(command.subscription, 1u);
    subscriptions.acknowledge();
    ASSERT_EQ(subscriptions.next(entries.data(), 3, command), nullptr);
    EXPECT_EQ(command.subscription, HA_LIVE_MAX_ENTITIES);
    subscriptions.acknowledge();
    ASSERT_EQ(subscriptions.next(entries.data(), 4, command), nullptr);
    EXPECT_EQ(command.subscription, 0u);
    EXPECT_EQ(command.slot, 0u);
    subscriptions.acknowledge();
    subscriptions.last_id = INT32_MAX;
    reference(entries.back(), "sensor.last", true, 5);
    EXPECT_STREQ(subscriptions.next(entries.data(), 5, command), "HA request ID space exhausted");
    EXPECT_EQ(command.id, 0u);
    subscriptions.reset(); // IDs restart only on a new socket.
    EXPECT_EQ(subscriptions.event_slot(1, entries.data()), HA_LIVE_MAX_ENTITIES);
    ASSERT_EQ(subscriptions.next(entries.data(), 6, command), nullptr);
    EXPECT_EQ(command.id, 1u);
}

TEST(HaLive, AcknowledgementTimeoutAndTransitionGuardsPreserveFailureBoundaries) {
    std::vector<HaLiveEntry> entries(HA_LIVE_MAX_ENTITIES);
    HaLiveSubscriptions subscriptions;
    HaLiveCommand command;
    reference(entries[0], "sensor.saved", true, 0);
    ASSERT_EQ(subscriptions.next(entries.data(), UINT32_MAX - 10000, command), nullptr);
    EXPECT_EQ(subscriptions.next(entries.data(), 4998, command), nullptr);
    EXPECT_STREQ(subscriptions.next(entries.data(), 4999, command),
                 "HA subscription acknowledgement timeout");
    EXPECT_TRUE(ha_live_retryable_result("timeout"));
    EXPECT_TRUE(ha_live_retryable_result("home_assistant_error"));
    EXPECT_TRUE(ha_live_retryable_result("unknown_error"));
    for (const char* code : {"unauthorized", "invalid_format", "unknown_command",
                             "id_reuse", "not_found", ""})
        EXPECT_FALSE(ha_live_retryable_result(code));
    EXPECT_TRUE(ha_live_context_current(10, 10, 20, 20, false, true));
    EXPECT_FALSE(ha_live_context_current(10, 11, 20, 20, false, true));
    EXPECT_FALSE(ha_live_context_current(10, 10, 20, 20, true, true));
    EXPECT_FALSE(ha_live_context_current(10, 10, 20, 21, false, true));
    EXPECT_FALSE(ha_live_context_current(10, 10, 20, 20, false, false));
}

TEST(HaLive, SubscriptionResultsDistinguishCleanupTransientAndTerminalErrors) {
    std::vector<HaLiveEntry> entries(HA_LIVE_MAX_ENTITIES);
    HaLiveSubscriptions subscriptions;
    HaLiveCommand command;
    JsonDocument result;
    bool terminal;
    reference(entries[0], "sensor.preview", false, 0);
    ASSERT_EQ(subscriptions.next(entries.data(), 0, command), nullptr);
    const auto subscription_id = command.id;
    result["id"] = subscription_id;
    result["success"] = false;
    result["error"]["code"] = "not_found";
    EXPECT_NE(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
    EXPECT_TRUE(terminal); // not_found is not successful subscription creation.
    EXPECT_TRUE(subscriptions.awaiting(subscription_id));
    result["error"]["code"] = "timeout";
    EXPECT_NE(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
    EXPECT_FALSE(terminal);
    EXPECT_TRUE(subscriptions.awaiting(subscription_id));
    result["success"] = true;
    ASSERT_EQ(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
    EXPECT_EQ(subscriptions.event_slot(subscription_id, entries.data()), 0u);
    ASSERT_TRUE(entries[0].expire(60000));
    ASSERT_EQ(subscriptions.next(entries.data(), 60000, command), nullptr);
    const auto unsubscribe_id = command.id;
    // A duplicate subscribe acknowledgement must not acknowledge the unsubscribe.
    EXPECT_EQ(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
    EXPECT_TRUE(subscriptions.awaiting(unsubscribe_id));
    result["id"] = unsubscribe_id;
    result["success"] = false;
    result["error"]["code"] = "unauthorized";
    EXPECT_NE(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
    EXPECT_TRUE(terminal);
    EXPECT_TRUE(subscriptions.awaiting(unsubscribe_id));
    result["error"]["code"] = "not_found";
    ASSERT_EQ(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
    EXPECT_EQ(subscriptions.pending.id, 0u);
    EXPECT_EQ(subscriptions.slots[0].id, 0u);
    result["id"] = unsubscribe_id + 1;
    EXPECT_NE(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
    EXPECT_TRUE(terminal);
    result["id"] = -1;
    EXPECT_NE(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
    result["id"] = unsubscribe_id;
    result.remove("success");
    EXPECT_NE(subscriptions.result(result.as<JsonObjectConst>(), terminal), nullptr);
}

void init_bindings() {
    static const bool initialized = [] {
        ha_binding_init();
        expr_binding_init();
        pad_binding_init();
        return binding_template_register("mqtt",
            [](const char*, char*, size_t) { return BINDING_RESOLVER_UNAVAILABLE; },
            [](const char* params, void* context) {
                if (context)
                    static_cast<std::vector<std::string>*>(context)->emplace_back(params, strcspn(params, ";"));
            }, {1, 3, 2, 2, BINDING_VALIDATION_STANDARD, true});
    }();
    ASSERT_TRUE(initialized);
}

std::vector<std::string> collected_entities(const char* input) {
    std::vector<std::string> entities;
    ha_binding_collect_entities(input, [](const char* id, void* context) {
        static_cast<std::vector<std::string>*>(context)->emplace_back(id);
    }, &entities);
    return entities;
}

TEST(HaLive, DisplayDistinguishesUnavailableAndOversizedValues) {
    init_bindings();
    thermostat_connected = true;
    char resolved[BINDING_TEMPLATE_MAX_LEN];
    thermostat_snapshot = "{\"state\":\"heat\",\"attributes\":{}}";
    EXPECT_TRUE(binding_template_resolve_display(
        "[ha:climate.bureau_boven_thermostaat;attributes.label|missing]", resolved, sizeof(resolved)));
    EXPECT_STREQ(resolved, "missing");
    thermostat_snapshot = "{\"state\":\"heat\",\"attributes\":{\"label\":\"" +
                          std::string(BINDING_TEMPLATE_MAX_LEN, 'a') + "\"}}";
    EXPECT_FALSE(binding_template_resolve_display(
        "[ha:climate.bureau_boven_thermostaat;attributes.label|missing]", resolved, sizeof(resolved)));
    EXPECT_TRUE(binding_template_resolve_checked(
        "[ha:climate.bureau_boven_thermostaat;attributes.label|missing]", resolved, sizeof(resolved)));
    EXPECT_STREQ(resolved, "missing");
    thermostat_snapshot = "{\"state\":\"heat\",\"attributes\":{\"label\":\"" +
                          std::string(160, 'a') + "\"}}";
    const std::string expression =
        "[expr:[ha:climate.bureau_boven_thermostaat;attributes.label]==\"" +
        std::string(40, 'b') + "\"|missing]";
    EXPECT_FALSE(binding_template_resolve_display(expression.c_str(), resolved, sizeof(resolved)));
    EXPECT_TRUE(binding_template_resolve_checked(expression.c_str(), resolved, sizeof(resolved)));
    EXPECT_STREQ(resolved, "missing");
}

TEST(HaLive, BureauProductionExpressionAndNestedDiscovery) {
    init_bindings();
    const char* source = "[expr:[ha:climate.bureau_boven_thermostaat;attributes.temperature]>20?\"on\":\"off\"]";
    char resolved[BINDING_TEMPLATE_MAX_LEN];
    for (int temperature : {10, 19, 20, 21, 22}) {
        thermostat_snapshot = "{\"state\":\"heat\",\"attributes\":{\"temperature\":" + std::to_string(temperature) + "}}";
        EXPECT_EQ(binding_template_resolve_status(source, resolved, sizeof(resolved)), BINDING_RESOLVER_RESOLVED);
        EXPECT_STREQ(resolved, temperature > 20 ? "on" : "off");
    }
    for (const char* invalid : {"null", "\"\"", "\"unknown\"", "\"unavailable\"", "\"nonnumeric\""}) {
        thermostat_snapshot = std::string("{\"state\":\"heat\",\"attributes\":{\"temperature\":") + invalid + "}}";
        EXPECT_NE(binding_template_resolve_status(source, resolved, sizeof(resolved)), BINDING_RESOLVER_RESOLVED);
        EXPECT_STRNE(resolved, "off");
    }
    for (const char* snapshot : {"{\"state\":\"heat\",\"attributes\":{}}", "{\"state\":\"unknown\"}", "{\"state\":\"unavailable\"}"}) {
        thermostat_snapshot = snapshot;
        EXPECT_NE(binding_template_resolve_status(source, resolved, sizeof(resolved)), BINDING_RESOLVER_RESOLVED);
    }
    thermostat_connected = false;
    EXPECT_NE(binding_template_resolve_status(source, resolved, sizeof(resolved)), BINDING_RESOLVER_RESOLVED);
    thermostat_connected = true;
    thermostat_snapshot = "{\"state\":\"heat\",\"attributes\":{\"temperature\":22}}";
    EXPECT_EQ(binding_template_resolve_status(source, resolved, sizeof(resolved)), BINDING_RESOLVER_RESOLVED);
    EXPECT_STREQ(resolved, "on");
    unsigned count = 0;
    binding_template_visit_tokens(source, [](const char* scheme, size_t length, const char* params, void* context) {
        if (length == 2 && strncmp(scheme, "ha", length) == 0) {
            EXPECT_STREQ(params, "climate.bureau_boven_thermostaat;attributes.temperature");
            ++*static_cast<unsigned*>(context);
        }
    }, &count);
    EXPECT_EQ(count, 1u);
}

TEST(HaLive, ComposedAliasesDiscoverEntitiesAndResolveWithTheEffectiveContext) {
    init_bindings();
    PadBinding bindings[] = {
        {"source", "[ha:climate.bureau_boven_thermostaat;attributes.temperature]"},
        {"alias", "[expr:[pad:source]>20?1:0]"},
    };
    PadBindingScope scope(bindings, 2);
    EXPECT_EQ(collected_entities("[pad:alias;%.0f|Offline]"),
              (std::vector<std::string>{"climate.bureau_boven_thermostaat"}));
    thermostat_connected = true;
    thermostat_snapshot = "{\"state\":\"heat\",\"attributes\":{\"temperature\":22}}";
    char resolved[BINDING_TEMPLATE_MAX_LEN];
    binding_template_resolve("[pad:alias]", resolved, sizeof(resolved));
    EXPECT_STREQ(resolved, "1");
    thermostat_connected = false;
    binding_template_resolve("[pad:alias|Offline]", resolved, sizeof(resolved));
    EXPECT_STREQ(resolved, "Offline");
    thermostat_connected = true;
    {
        PadBinding local[] = {{"source", "[ha:sensor.local]"}, {"alias", "[pad:source]"}};
        PadBindingScope override(local, 2);
        EXPECT_EQ(collected_entities("[pad:alias]"), (std::vector<std::string>{"sensor.local"}));
    }
    EXPECT_EQ(collected_entities("[pad:alias]"),
              (std::vector<std::string>{"climate.bureau_boven_thermostaat"}));
}

TEST(HaLive, DiscoveryBoundsCyclesDepthAndFanoutLikeMqtt) {
    init_bindings();
    PadBinding bindings[] = {
        {"a", "[pad:b]"}, {"b", "[expr:[ha:climate.bureau_boven_thermostaat]+[mqtt:energy]]"},
        {"third", "[pad:a]"}, {"cycle", "[pad:cycle]"},
    };
    PadBindingScope scope(bindings, 4);
    EXPECT_EQ(collected_entities("[pad:a]").size(), 1u);
    EXPECT_TRUE(collected_entities("[pad:third]").empty());
    EXPECT_TRUE(collected_entities("[pad:cycle]").empty());
    EXPECT_TRUE(collected_entities("[pad:missing]").empty());
    std::string nested = "[ha:climate.bureau_boven_thermostaat]";
    for (unsigned i = 0; i < 5; ++i) nested = "[expr:" + nested + "]";
    EXPECT_EQ(collected_entities(nested.c_str()).size(), 1u);
    nested = "[expr:" + nested + "]";
    EXPECT_TRUE(collected_entities(nested.c_str()).empty());
    snprintf(bindings[0].value, sizeof(bindings[0].value), "[pad:b][pad:b][pad:b][pad:b][pad:b]");
    const auto ha = collected_entities("[pad:a]");
    EXPECT_GT(ha.size(), 0u);
    EXPECT_LE(ha.size(), PAD_BINDING_MAX_EVALUATIONS);
    std::vector<std::string> mqtt;
    binding_template_collect_topics("[pad:a]", &mqtt);
    EXPECT_EQ(ha.size(), mqtt.size());
    for (const auto& topic : mqtt) EXPECT_EQ(topic, "energy");
    EXPECT_EQ(collected_entities("[pad:b]").size(), 1u);
}

const char* apply(JsonDocument& state, const std::string& payload) {
    JsonDocument event;
    const auto error = deserializeJson(event, payload);
    if (error) return "test input invalid";
    return ha_live_apply_state(state, event.as<JsonObjectConst>(), entity);
}

TEST(HaLive, SnapshotThenStateAndAttributeDeltas) {
    JsonDocument state;
    ASSERT_EQ(apply(state, R"({"a":{"sensor.power":{"s":"12.5","a":{"unit":"W","nested":{"value":1},"keep":true},"lc":10,"lu":11}}})"), nullptr);
    EXPECT_TRUE(ha_live_state_available(state.as<JsonVariantConst>()));
    EXPECT_STREQ(state["entity_id"], entity);
    ASSERT_EQ(apply(state, R"({"c":{"sensor.power":{"+":{"s":"14","a":{"nested":{"value":2},"new":42},"lu":12}}}})"), nullptr);
    EXPECT_STREQ(state["state"], "14");
    EXPECT_STREQ(state["attributes"]["unit"], "W");
    EXPECT_TRUE(state["attributes"]["keep"].as<bool>());
    EXPECT_EQ(state["attributes"]["nested"]["value"], 2);
    EXPECT_EQ(state["attributes"]["new"], 42);
    EXPECT_EQ(state["last_changed"], 10);
    EXPECT_EQ(state["last_updated"], 12);
    ASSERT_EQ(apply(state, R"({"c":{"sensor.power":{"-":{"a":["unit","missing"]}}}})"), nullptr);
    EXPECT_TRUE(state["attributes"]["unit"].isUnbound());
    EXPECT_EQ(state["attributes"]["new"], 42);
}

TEST(HaLive, AttributeOnlyUpdatesAndUnavailableStates) {
    JsonDocument state;
    ASSERT_EQ(apply(state, R"({"a":{"sensor.power":{"s":"1","a":{"brightness":10}}}})"), nullptr);
    ASSERT_EQ(apply(state, R"({"c":{"sensor.power":{"+":{"a":{"brightness":20}}}}})"), nullptr);
    EXPECT_STREQ(state["state"], "1");
    EXPECT_EQ(state["attributes"]["brightness"], 20);
    ASSERT_EQ(apply(state, R"({"c":{"sensor.power":{"+":{"s":"unavailable"}}}})"), nullptr);
    EXPECT_FALSE(ha_live_state_available(state.as<JsonVariantConst>()));
    ASSERT_EQ(apply(state, R"({"c":{"sensor.power":{"+":{"s":"unknown"}}}})"), nullptr);
    EXPECT_FALSE(ha_live_state_available(state.as<JsonVariantConst>()));
    ASSERT_EQ(apply(state, R"({"c":{"sensor.power":{"+":{"s":"0"}}}})"), nullptr);
    EXPECT_TRUE(ha_live_state_available(state.as<JsonVariantConst>()));
}

TEST(HaLive, RemovalAndNewSnapshotDoNotRetainOldAttributes) {
    JsonDocument state;
    ASSERT_EQ(apply(state, R"({"a":{"sensor.power":{"s":"1","a":{"old":10}}}})"), nullptr);
    ASSERT_EQ(apply(state, R"({"r":["sensor.other"]})"), nullptr);
    EXPECT_TRUE(ha_live_state_available(state.as<JsonVariantConst>()));
    ASSERT_EQ(apply(state, R"({"r":["sensor.power"]})"), nullptr);
    EXPECT_FALSE(ha_live_state_available(state.as<JsonVariantConst>()));
    EXPECT_NE(apply(state, R"({"c":{"sensor.power":{"+":{"s":"2"}}}})"), nullptr);
    ASSERT_EQ(apply(state, R"({"a":{"sensor.power":{"s":"3","a":{}}}})"), nullptr);
    EXPECT_TRUE(state["attributes"]["old"].isUnbound());
}

TEST(HaLive, RejectMalformedStateAndAttributeChanges) {
    JsonDocument state;
    EXPECT_NE(apply(state, R"({"a":{"sensor.power":{"s":1,"a":{}}}})"), nullptr);
    EXPECT_NE(apply(state, R"({"a":{"sensor.power":{"s":"1","a":[]}}})"), nullptr);
    ASSERT_EQ(apply(state, R"({"a":{"sensor.power":{"s":"1","a":{}}}})"), nullptr);
    EXPECT_NE(apply(state, R"({"c":{"sensor.power":{"+":{"a":123}}}})"), nullptr);
    EXPECT_NE(apply(state, R"({"c":{"sensor.power":{"-":{"a":[123]}}}})"), nullptr);
    EXPECT_NE(apply(state, R"({"c":{"sensor.power":{"+":{"s":"a\u0000b"}}}})"), nullptr);
}

TEST(HaLive, FragmentedMessagesAreBoundedAndResetBetweenMessages) {
    std::string storage(15 * 1024 + 1, '\0');
    HaLiveMessage frame{storage.data(), storage.size() - 1};
    const std::string body(15 * 1024, 'x');
    ASSERT_EQ(frame.append(body.data(), 10, true, true), nullptr);
    EXPECT_TRUE(frame.fragmented);
    ASSERT_EQ(frame.append(body.data() + 10, body.size() - 10, false, false), nullptr);
    EXPECT_FALSE(frame.fragmented);
    EXPECT_EQ(frame.size, body.size());
    EXPECT_EQ(storage[frame.size], '\0');
    EXPECT_NE(frame.append("x", 1, false, false), nullptr);
    ASSERT_EQ(frame.append("ok", 2, true, false), nullptr);
    EXPECT_STREQ(frame.data, "ok");
    EXPECT_NE(frame.append(body.data(), body.size() + 1, true, false), nullptr);
    ASSERT_EQ(frame.append("first", 5, true, true), nullptr);
    EXPECT_NE(frame.append("overlap", 7, true, false), nullptr);
    EXPECT_NE(frame.append(body.data(), body.size(), false, false), nullptr);
}

TEST(HaLookup, AttributePathsMatchResolverAndExcludeUnsupportedKeys) {
    JsonDocument state, detail;
    ASSERT_FALSE(deserializeJson(state, R"({"entity_id":"light.kitchen","state":"on","attributes":{"brightness":128,"nested":{"number":2.5,"enabled":true},"bad.key":1,"bad|key":2,"list":[1,2],"empty":null}})"));
    ASSERT_EQ(ha_lookup_describe_entity(state.as<JsonObjectConst>(), "light.kitchen", detail), nullptr);
    EXPECT_STREQ(detail["state"], "on");
    const auto paths = detail["paths"].as<JsonArrayConst>();
    ASSERT_EQ(paths.size(), 3U);
    EXPECT_STREQ(paths[0]["path"], "attributes.brightness");
    EXPECT_STREQ(paths[0]["value"], "128");
    EXPECT_STREQ(paths[1]["path"], "attributes.nested.number");
    EXPECT_STREQ(paths[2]["value"], "true");
    EXPECT_TRUE(detail["more"].as<bool>());
    EXPECT_NE(ha_lookup_describe_entity(state.as<JsonObjectConst>(), "sensor.other", detail), nullptr);
    state.clear();
    EXPECT_STREQ(paths[1]["path"], "attributes.nested.number");
    EXPECT_STREQ(paths[1]["value"], "2.5");
}

TEST(HaLookup, BoundsAttributeCountAndSamples) {
    JsonDocument state, detail;
    state["entity_id"] = "sensor.power";
    state["state"] = std::string(300, 'x');
    for (unsigned i = 0; i < 40; ++i)
        state["attributes"][std::string("value_") + std::to_string(i)] = std::string(300, 'y');
    ASSERT_EQ(ha_lookup_describe_entity(state.as<JsonObjectConst>(), "sensor.power", detail), nullptr);
    EXPECT_EQ(strlen(detail["state"].as<const char*>()), 192U);
    EXPECT_TRUE(detail["state_truncated"].as<bool>());
    ASSERT_EQ(detail["paths"].size(), 32U);
    EXPECT_EQ(strlen(detail["paths"][0]["value"].as<const char*>()), 192U);
    EXPECT_TRUE(detail["paths"][0]["truncated"].as<bool>());
    EXPECT_TRUE(detail["more"].as<bool>());
    EXPECT_LE(measureJson(detail), 12U * 1024U);
}

TEST(HaLookup, TruncationPreservesUtf8AndOmitsUnaddressablePaths) {
    JsonDocument state, detail;
    state["entity_id"] = "sensor.power";
    state["state"] = std::string(191, 'x') + "\xc2\xb0";
    state["attributes"][std::string(120, 'a')] = 1;
    state["attributes"]["a"]["b"]["c"]["d"]["e"] = 2;
    ASSERT_EQ(ha_lookup_describe_entity(state.as<JsonObjectConst>(), "sensor.power", detail), nullptr);
    EXPECT_EQ(strlen(detail["state"].as<const char*>()), 191U);
    EXPECT_TRUE(detail["paths"].as<JsonArrayConst>().size() == 0);
    EXPECT_TRUE(detail["more"].as<bool>());
}

TEST(HaLookup, PsramJsonBudgetSurvivesFailedGrowthAndReleasesMemory) {
    BoundedPsramJsonAllocator allocator(256);
    void* first = allocator.allocate(64);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(allocator.allocate(256), nullptr);
    EXPECT_EQ(allocator.reallocate(first, 256), nullptr);
    first = allocator.reallocate(first, 32);
    ASSERT_NE(first, nullptr);
    allocator.deallocate(first);
    void* reused = allocator.allocate(192);
    ASSERT_NE(reused, nullptr);
    allocator.deallocate(reused);
    EXPECT_LE(allocator.peak, 256U);
}

TEST(HaLookup, ConfigurationAndOtaInvalidateRunningAndCompletedLookups) {
    HaLookupContext context{10, 20};
    EXPECT_TRUE(context.current(10, 20, false));
    EXPECT_FALSE(context.current(10, 20, true));
    EXPECT_FALSE(context.current(10, 21, false)); // OTA finished before the next checkpoint.
    EXPECT_FALSE(context.current(11, 20, false));
    context = {11, 21};
    EXPECT_TRUE(context.current(11, 21, false));
}
}
