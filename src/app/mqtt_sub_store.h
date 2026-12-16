#pragma once

#include "board_config.h"

#if HAS_MQTT

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// ============================================================================
// MQTT Subscription Store
// ============================================================================
// Thread-safe store for MQTT subscription payloads. The MQTT callback (network
// thread) writes payloads via store_set(). The LVGL task reads via store_get().
// A per-entry dirty flag lets the reader detect changes.
//
// Lifecycle:
//   1. mqtt_sub_store_init()          — allocate store (call once at boot)
//   2. mqtt_sub_store_subscribe_all() — scan all pad configs, subscribe unique topics
//   3. mqtt_sub_store_set()           — called from MQTT message callback
//   4. mqtt_sub_store_get()           — called from PadScreen::update()
//   5. mqtt_sub_store_resubscribe()   — called on MQTT reconnect

#define MQTT_SUB_STORE_MAX_ENTRIES   64
#define MQTT_SUB_STORE_MAX_VALUE_LEN 2048

#ifdef __cplusplus
extern "C" {
#endif

// Initialize the store (allocates memory). Call once during boot.
void mqtt_sub_store_init();

// True once the store is allocated, i.e. a broker is configured.
bool mqtt_sub_store_active();

// Add a topic to the collector context passed to binding_template_collect_topics()
// by mqtt_sub_store. Used by the "mqtt" binding scheme's collector.
void mqtt_sub_store_collect_topic(void* user_data, const char* topic);

// Scan all pad page configs and subscribe to every unique MQTT topic found
// in label bindings. Call after MQTT connects and after config saves.
// Returns false if the scan could not be completed.
bool mqtt_sub_store_subscribe_all();

// Re-subscribe all tracked topics (call on MQTT reconnect).
void mqtt_sub_store_resubscribe();

// Lazily ensure ONE topic is tracked + subscribed, for live preview of a
// not-yet-saved binding. No-op if already tracked or the store is full. The
// next mqtt_sub_store_subscribe_all() reconciles/reclaims any topic that no
// saved config references, so preview subscriptions do not accumulate. Returns
// true if a new subscription was issued. Thread-safe.
bool mqtt_sub_store_ensure_subscribed(const char* topic);

// Add or release a short-lived inspection interest. Multiple handles for the
// same topic share the store entry and manager subscription.
bool mqtt_sub_store_inspection_acquire(const char* topic, bool* cached_sample);
bool mqtt_sub_store_inspection_release(const char* topic);

// Copy the latest inspection sample. `received` distinguishes no payload from
// a received zero-length value. The return value indicates a tracked topic.
bool mqtt_sub_store_inspection_snapshot(const char* topic, uint8_t* payload,
                                        size_t payload_capacity, size_t* payload_len,
                                        bool* received, bool* truncated);

// Collect the MQTT topics a binding template references (recursing through
// [pad:]/[expr:]) and ensure each is subscribed (see above). Call with the pad
// binding context set if the template uses [pad:name]. Used by the live-preview
// resolve path so a freshly typed [mqtt:...] can resolve on a later refresh.
void mqtt_sub_store_ensure_binding_subscribed(const char* binding_template);

// Store an incoming MQTT payload for a topic. Thread-safe.
// Called from the PubSubClient message callback.
void mqtt_sub_store_set(const char* topic, const uint8_t* payload, unsigned int len);

// Retrieve the latest payload for a topic. Thread-safe.
// Returns true if the topic exists in the store. Sets *changed to true if the
// value was updated since the last get() call for this topic.
// Does NOT clear the dirty flag — call mqtt_sub_store_clear_dirty() after
// all consumers have polled to reset flags for the next cycle.
// buf is filled with the null-terminated payload (truncated to buf_len-1).
// If truncated is non-null, it is set to true when the stored value was
// truncated on ingestion (payload exceeded MQTT_SUB_STORE_MAX_VALUE_LEN).
bool mqtt_sub_store_get(const char* topic, char* buf, size_t buf_len, bool* changed, bool* truncated = nullptr);

// Clear all dirty flags. Call once per poll cycle after all consumers have
// read their topics. Thread-safe.
void mqtt_sub_store_clear_dirty();

#ifdef __cplusplus
}
#endif

#endif // HAS_MQTT
