#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

#include "binding_builtin_schemes.h"
#include "binding_template.h"
#include "expr_eval.h"
#include "runtime_variables.h"
#include "var_binding.h"
#include "pad_binding.h"
#include "time_binding.h"
#include "time_service.h"
#include "alarm_manager.h"
#include "psram_json_allocator.h"
#include "wifi_manager.h"
#if HAS_HA_VOICE
#include "ha_assist.h"
extern HaAssistSnapshot binding_test_assist_state;
#endif
#if HAS_CAMERA
#include "camera_motion.h"
#endif

extern unsigned long binding_test_now_ms;
extern char binding_test_color[8];
extern WifiNetworkSnapshot binding_test_network;

#if IS_VOICE_ASSISTANT
#include "device_classes/voice_assistant/voice_binding.h"
#endif
#if IS_DARKROOM_TIMER
#include "device_classes/darkroom_timer/expose_timer.h"
#include "device_classes/darkroom_timer/meter.h"
#include "device_classes/darkroom_timer/print_log.h"
#include "device_classes/darkroom_timer/test_strip.h"
#endif
#if IS_COFFEE_SCALE
#include "device_classes/coffee_scale/brew/brew_binding.h"
#include "device_classes/coffee_scale/brew/brew_manager.h"
#include "device_classes/coffee_scale/scale_binding.h"
#endif
#if IS_SHUTTER_TESTER
#include "device_classes/shutter_tester/shutter_binding.h"
#endif

static int g_failures = 0;

static void expect(bool condition, const char* label) {
    if (!condition) {
        std::printf("  FAIL [%s]\n", label);
        ++g_failures;
    }
}

static bool all_registered_finite_keys_are_recognized() {
    bool all_recognized = true;
    char resolved[256] = {};
    for (uint8_t scheme_index = 0; scheme_index < binding_template_scheme_count(); ++scheme_index) {
        const char* scheme = binding_template_scheme_name(scheme_index);
        const BindingSchemeSpec* spec = binding_template_scheme_spec(scheme_index);
        if (!scheme || !spec || spec->free_form) continue;

        for (uint8_t key_index = 0; key_index < spec->key_count(); ++key_index) {
            const char* key = spec->key_at(key_index);
            const BindingResolverStatus status = binding_template_resolve_registered(
                scheme, std::strlen(scheme), key, resolved, sizeof(resolved));
            if (status == BINDING_RESOLVER_UNKNOWN) {
                std::printf("  UNKNOWN [%s:%s]\n", scheme, key ? key : "<null>");
                all_recognized = false;
            }
        }
    }
    return all_recognized;
}

static void expect_structural_resolvers_are_invoked() {
    char resolved[256] = {};
    expect(binding_template_resolve_registered("time", 4, "%ums", resolved, sizeof(resolved))
               != BINDING_RESOLVER_UNKNOWN,
           "time resolver accepts a free-form format");
#if HAS_DISPLAY && HAS_PSRAM
    expect(binding_template_resolve_registered("item", 4, "id", resolved, sizeof(resolved))
               != BINDING_RESOLVER_UNKNOWN,
           "item resolver accepts a structural field");
#endif
#if IS_SHUTTER_TESTER
    expect(binding_template_resolve_registered("shutter", 7, "available", resolved, sizeof(resolved))
               != BINDING_RESOLVER_UNKNOWN,
           "shutter resolver accepts a structural measurement key");
#endif
}

static bool scheme_is_registered(const char* expected) {
    for (uint8_t index = 0; index < binding_template_scheme_count(); ++index) {
        const char* scheme = binding_template_scheme_name(index);
        if (scheme && std::strcmp(scheme, expected) == 0) return true;
    }
    return false;
}

static bool has_text(const char* value) { return value && value[0]; }

static bool is_pattern(const char* key) {
    return std::strchr(key, '#') || std::strchr(key, '*');
}

static const BindingSchemeDoc* scheme_doc(const char* scheme, size_t length) {
    for (uint8_t index = 0; index < binding_template_scheme_count(); ++index) {
        const char* name = binding_template_scheme_name(index);
        if (name && std::strlen(name) == length && std::strncmp(name, scheme, length) == 0) {
            return binding_template_scheme_spec(index)->doc;
        }
    }
    return nullptr;
}

static bool pattern_documents(const BindingSchemeDoc* doc, const char* key, size_t key_length) {
    char buffer[64] = {};
    std::snprintf(buffer, sizeof(buffer), "%.*s", (int)key_length, key);
    for (uint8_t index = 0; doc && index < doc->key_doc_count; ++index) {
        if (is_pattern(doc->keys[index].key) && binding_key_doc_matches(doc->keys[index].key, buffer)) return true;
    }
    return false;
}

// Validates every [scheme:params] token in text, including nested ones.
static bool example_is_valid(const char* text, const char* context) {
    bool valid = true;
    for (const char* p = std::strchr(text, '['); p; p = std::strchr(p + 1, '[')) {
        const char* scheme = p + 1;
        const char* colon = scheme;
        while ((*colon >= 'a' && *colon <= 'z') || *colon == '_') ++colon;
        if (*colon != ':' || colon == scheme) continue;
        int depth = 1;
        const char* end = colon + 1;
        for (; *end && depth; ++end) {
            if (*end == '[') ++depth;
            else if (*end == ']') --depth;
        }
        const size_t scheme_length = (size_t)(colon - scheme);
        std::string params(colon + 1, (size_t)(end - colon - 2));
        if (depth || !binding_template_scheme_known(scheme, scheme_length)) {
            std::printf("  BAD EXAMPLE [%s]: %s\n", context, text);
            valid = false;
            continue;
        }
        const char* error = binding_template_validate_params(scheme, scheme_length, params.c_str());
        size_t key_length = 0;
        while (params[key_length] && params[key_length] != ';' && params[key_length] != '|') ++key_length;
        if (error && !(std::strcmp(error, "unknown binding key") == 0 &&
                       pattern_documents(scheme_doc(scheme, scheme_length), params.c_str(), key_length))) {
            std::printf("  BAD EXAMPLE [%s]: %s (%s)\n", context, text, error);
            valid = false;
        }
    }
    return valid;
}

static void expect_scheme_docs_complete() {
    for (uint8_t scheme_index = 0; scheme_index < binding_template_scheme_count(); ++scheme_index) {
        const char* scheme = binding_template_scheme_name(scheme_index);
        const BindingSchemeSpec* spec = binding_template_scheme_spec(scheme_index);
        const BindingSchemeDoc* doc = spec->doc;
        if (!doc) {
            std::printf("  UNDOCUMENTED [%s]\n", scheme);
            ++g_failures;
            continue;
        }
        bool ok = has_text(doc->category) && has_text(doc->summary) && doc->example_count > 0 &&
                  doc->param_count == spec->max_params;
        for (uint8_t i = 0; i < doc->param_count; ++i) {
            ok = ok && has_text(doc->params[i].name) && has_text(doc->params[i].desc);
        }
        for (uint8_t i = 0; i < doc->key_doc_count; ++i) {
            ok = ok && has_text(doc->keys[i].key) && has_text(doc->keys[i].desc);
        }
        for (uint8_t i = 0; i < doc->example_count; ++i) {
            ok = ok && has_text(doc->examples[i].desc) && example_is_valid(doc->examples[i].code, scheme);
        }
        for (uint8_t i = 0; i < doc->reference_count; ++i) {
            const BindingReferenceDoc& row = doc->reference[i];
            ok = ok && has_text(row.syntax) && has_text(row.desc) &&
                 (!row.example || example_is_valid(row.example, scheme));
        }
        ok = ok && (doc->reference_count == 0 || has_text(doc->reference_title));
        if (!ok) {
            std::printf("  INCOMPLETE DOC [%s]\n", scheme);
            ++g_failures;
        }

        if (spec->free_form) continue;
        for (uint8_t key_index = 0; key_index < spec->key_count(); ++key_index) {
            const char* key = spec->key_at(key_index);
            bool documented = false;
            for (uint8_t i = 0; i < doc->key_doc_count && !documented; ++i) {
                documented = binding_key_doc_matches(doc->keys[i].key, key);
            }
            if (!documented) {
                std::printf("  UNDOCUMENTED KEY [%s:%s]\n", scheme, key);
                ++g_failures;
            }
        }
        for (uint8_t i = 0; i < doc->key_doc_count; ++i) {
            if (is_pattern(doc->keys[i].key)) continue;
            bool exists = false;
            for (uint8_t key_index = 0; key_index < spec->key_count() && !exists; ++key_index) {
                exists = std::strcmp(doc->keys[i].key, spec->key_at(key_index)) == 0;
            }
            if (!exists) {
                std::printf("  STALE KEY DOC [%s:%s]\n", scheme, doc->keys[i].key);
                ++g_failures;
            }
        }
    }
}

static void expect_key_patterns() {
    expect(binding_key_doc_matches("#_state", "12_state"), "# matches digits");
    expect(!binding_key_doc_matches("#_state", "_state"), "# needs a digit");
    expect(!binding_key_doc_matches("#", "1_state"), "# does not span non-digits");
    expect(binding_key_doc_matches("*.selected", "pads.selected"), "* matches an id");
    expect(!binding_key_doc_matches("*.selected", "a.b.selected"), "* stops at a dot");
    expect(binding_key_doc_matches("*", "not_yet_created.counter"),
           "standalone dynamic names may contain periods");
    expect(binding_key_doc_matches("seg_time:#", "seg_time:11"), "pattern suffix digits");
}

static void expect_health_authoring_contract() {
#if HAS_DISPLAY
    const BindingSchemeSpec* spec = nullptr;
    for (uint8_t index = 0; index < binding_template_scheme_count(); ++index) {
        const char* name = binding_template_scheme_name(index);
        if (name && std::strcmp(name, "health") == 0) {
            spec = binding_template_scheme_spec(index);
            break;
        }
    }
    expect(spec && spec->authoring, "health scheme has explicit authoring metadata");
    if (!spec || !spec->authoring) return;

    const BindingAuthoringSpec& authoring = *spec->authoring;
    static const char* const expected_keys[] = {
        "cpu", "wifi_rssi", "uptime", "heap_free", "wifi_ssid", "wifi_connected",
    };
    static const char* const expected_kinds[] = {
        "integer", "integer", "integer", "integer", "text", "text",
    };
    static const char* const expected_units[] = {"%", "dBm", "s", "B", "", ""};
    static const char* const expected_examples[] = {
        "42", "-62", "12345", "245760", "Home WiFi", "ON",
    };
    for (size_t index = 0; index < 6 && index < authoring.key_count; ++index) {
        const BindingAuthoringKey& key = authoring.keys[index];
        const char* kind = key.kind == BINDING_AUTHORING_KIND_INTEGER ? "integer" :
                           key.kind == BINDING_AUTHORING_KIND_TEXT ? "text" : "";
        expect(std::strcmp(key.key, expected_keys[index]) == 0,
               "health authoring key preserves its existing contract");
        expect(std::strcmp(kind, expected_kinds[index]) == 0,
               "health authoring kind matches the resolver value");
        expect(key.unit != nullptr, "health unit is known");
        expect(key.unit && std::strcmp(key.unit, expected_units[index]) == 0,
               "health authoring unit matches the catalog");
        expect(key.example_value &&
                   std::strcmp(key.example_value, expected_examples[index]) == 0,
               "health authoring example matches its value kind");
        expect(key.read_only, "health authoring values are read-only");
        if (index < 4) {
            expect(key.formats == (BINDING_AUTHORING_FORMAT_RAW |
                                   BINDING_AUTHORING_FORMAT_INTEGER),
                   "numeric health keys expose only raw and integer formats");
            expect(key.integer_format && std::strcmp(key.integer_format, "%ld") == 0,
                   "health integer formatting matches the resolver's long argument");
            expect(key.capabilities == (BINDING_AUTHORING_CAP_DISPLAY |
                                        BINDING_AUTHORING_CAP_NUMERIC_WIDGET |
                                        BINDING_AUTHORING_CAP_LIVE_SAMPLING),
                   "numeric health keys advertise display and live numeric use");
        } else {
            expect(key.formats == BINDING_AUTHORING_FORMAT_RAW,
                   "text health keys expose raw formatting only");
            expect(key.integer_format == nullptr,
                   "text health keys do not expose an integer format");
            expect(key.capabilities == BINDING_AUTHORING_CAP_DISPLAY,
                   "text health keys advertise display only");
        }
    }

    char value[64] = {};
    expect(binding_template_resolve_registered("health", 6, "cpu", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "73") == 0,
           "health CPU raw output matches integer resolver data");
    expect(binding_template_resolve_registered("health", 6, "cpu;%ld", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "73") == 0,
           "health CPU integer format resolves safely");
    expect(binding_template_resolve_registered("health", 6, "wifi_rssi", value, sizeof(value)) ==
               BINDING_RESOLVER_UNAVAILABLE,
           "Wi-Fi signal supports fallback when disconnected");
    expect(binding_template_resolve_registered("health", 6, "uptime", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "10") == 0,
           "health uptime is emitted in whole seconds");
    expect(binding_template_resolve_registered("health", 6, "uptime;%ld s", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "10 s") == 0,
           "health uptime accepts the advertised integer format");
    expect(binding_template_resolve_registered("health", 6, "heap_free", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "0") == 0,
           "health free heap is emitted as an integer");
    expect(binding_template_resolve_registered("health", 6, "heap_free;%ld B", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "0 B") == 0,
           "health free heap accepts the advertised integer format");
    expect(binding_template_resolve_registered("health", 6, "wifi_ssid", value, sizeof(value)) ==
               BINDING_RESOLVER_UNAVAILABLE,
           "inactive network name supports fallback");
    expect(binding_template_resolve_registered("health", 6, "wifi_connected", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "OFF") == 0,
           "health connection state is raw text");
    expect(binding_template_resolve_registered("health", 6, "wifi_state", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "OFF") == 0,
           "inactive Wi-Fi has OFF state");
    expect(binding_template_resolve_registered("health", 6, "wifi_ap_purpose", value, sizeof(value)) ==
               BINDING_RESOLVER_UNAVAILABLE,
           "inactive AP purpose supports binding fallback");
    binding_test_network.state = WifiNetworkState::Connecting;
    binding_test_network.station_enabled = true;
    std::strcpy(binding_test_network.last_error, "Connection timed out");
    binding_test_now_ms += 2000;
    expect(binding_template_resolve_registered("health", 6, "wifi_state", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "CONNECTING") == 0,
           "station startup status resolves from the network snapshot");
    expect(binding_template_resolve_registered("health", 6, "wifi_station_enabled", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "ON") == 0,
           "station mode is enabled while not connected");
    expect(binding_template_resolve_registered("health", 6, "wifi_connected", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "OFF") == 0,
           "connecting is distinct from connected");
    expect(binding_template_resolve_registered("health", 6, "wifi_last_error", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "Connection timed out") == 0,
           "failure diagnostics resolve separately from activity");
    binding_test_network.state = WifiNetworkState::Ap;
    binding_test_network.ap_active = true;
    binding_test_network.station_enabled = false;
    std::strcpy(binding_test_network.ssid, "Remote-AP");
    std::strcpy(binding_test_network.ip, "192.168.4.1");
    binding_test_now_ms += 2000;
    expect(binding_template_resolve_registered("health", 6, "wifi_ap_active", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "ON") == 0,
           "AP active resolves independently of station");
    expect(binding_template_resolve_registered("health", 6, "wifi_ssid", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "Remote-AP") == 0,
           "active AP exposes its public network name");
    expect(binding_template_resolve_registered("health", 6, "wifi_ip", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "192.168.4.1") == 0,
           "active AP exposes its public address");
    expect(binding_template_resolve_registered("health", 6, "wifi_connected", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "OFF") == 0,
           "AP is not a network connection");
    expect(binding_template_resolve_registered("health", 6, "wifi_ap_purpose", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "INTERACTIVE") == 0,
           "full-portal AP purpose resolves");
    binding_test_network.recovery_ap = true;
    binding_test_now_ms += 2000;
    expect(binding_template_resolve_registered("health", 6, "wifi_ap_purpose", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "RECOVERY") == 0,
           "restricted AP purpose resolves");
    expect(binding_template_resolve_registered("health", 6, "wifi_rssi", value, sizeof(value)) ==
               BINDING_RESOLVER_UNAVAILABLE,
           "AP never exposes cached station signal strength");
    binding_test_network.state = WifiNetworkState::Connected;
    std::strcpy(binding_test_network.ssid, "Home network");
    std::strcpy(binding_test_network.ip, "192.0.2.10");
    std::strcpy(binding_test_network.hostname, "desk-device");
    binding_test_now_ms += 2000;
    expect(binding_template_resolve_registered("health", 6, "wifi_ssid", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "Home network") == 0,
           "station and AP share the active network name binding");
    expect(binding_template_resolve_registered("health", 6, "wifi_ip", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "192.0.2.10") == 0,
           "station and AP share the active address binding");
    expect(binding_template_resolve_registered("health", 6, "wifi_rssi;%ld dBm", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "-55 dBm") == 0,
           "connected signal retains numeric formatting");
    const char* welcome_url =
        "[expr:[health:wifi_connected]==\"ON\"?[health:wifi_hostname;http://%s.local/|Hostname unavailable]:\"Connect to Wi-Fi\"]";
    const char* welcome_intro =
        "[expr:[health:wifi_connected]==\"ON\"?\"Make this display yours.\nOpen in your browser:\":\"Make this display yours.\"]";
    const char* welcome_ip_heading =
        "[expr:[health:wifi_connected]==\"ON\"?\"Or open:\":\"Portal addresses will\"]";
    const char* welcome_ip =
        "[expr:[health:wifi_connected]==\"ON\"?[health:wifi_ip;http://%s/|Address unavailable]:\"appear once connected.\"]";
    binding_template_resolve(welcome_intro, value, sizeof(value));
    expect(std::strcmp(value, "Make this display yours.\nOpen in your browser:") == 0,
           "welcome introduces the portal addresses while connected");
    binding_template_resolve(welcome_ip_heading, value, sizeof(value));
    expect(std::strcmp(value, "Or open:") == 0,
           "welcome introduces the alternative address while connected");
    binding_template_resolve(welcome_url, value, sizeof(value));
    expect(std::strcmp(value, "http://desk-device.local/") == 0,
           "welcome friendly URL resolves through a conditional binding");
    std::strcpy(binding_test_network.hostname, "123");
    std::strcpy(binding_test_network.ip, "192.0.2.11");
    binding_test_now_ms += 2000;
    binding_template_resolve(welcome_url, value, sizeof(value));
    expect(std::strcmp(value, "http://123.local/") == 0,
           "numeric hostname is safely formatted as URL text");
    binding_template_resolve(welcome_ip, value, sizeof(value));
    expect(std::strcmp(value, "http://192.0.2.11/") == 0,
           "welcome IP URL reflects network changes");
    std::strcpy(binding_test_network.hostname, "desk-device");
    static const struct { WifiNetworkState state; const char* text; } states[] = {
        {WifiNetworkState::Off, "OFF"}, {WifiNetworkState::Starting, "STARTING"},
        {WifiNetworkState::Connecting, "CONNECTING"}, {WifiNetworkState::Connected, "CONNECTED"},
        {WifiNetworkState::Reconnecting, "RECONNECTING"}, {WifiNetworkState::Ap, "AP"},
        {WifiNetworkState::Stopping, "STOPPING"}, {WifiNetworkState::Error, "ERROR"},
    };
    for (const auto& state : states) {
        binding_test_network.state = state.state;
        binding_test_now_ms += 2000;
        expect(binding_template_resolve_registered("health", 6, "wifi_state", value, sizeof(value)) ==
                   BINDING_RESOLVER_RESOLVED && std::strcmp(value, state.text) == 0,
               "overall Wi-Fi state renders each lifecycle state");
    }
    binding_test_network.state = WifiNetworkState::Off;
    binding_test_now_ms += 2000;
    binding_template_resolve(welcome_url, value, sizeof(value));
    expect(std::strcmp(value, "Connect to Wi-Fi") == 0,
           "welcome hides the friendly URL while offline");
    binding_template_resolve(welcome_intro, value, sizeof(value));
    expect(std::strcmp(value, "Make this display yours.") == 0,
           "welcome omits browser instructions while offline");
    binding_template_resolve(welcome_ip_heading, value, sizeof(value));
    expect(std::strcmp(value, "Portal addresses will") == 0,
           "welcome explains the missing addresses while offline");
    binding_template_resolve(welcome_ip, value, sizeof(value));
    expect(std::strcmp(value, "appear once connected.") == 0,
           "welcome explains when addresses become available");
    expect(binding_template_resolve_registered("health", 6, "wifi_hostname", value, sizeof(value)) ==
               BINDING_RESOLVER_RESOLVED && std::strcmp(value, "desk-device") == 0,
           "configured hostname remains available while off");
    for (const char* old_key : {"wifi_status", "ap_active", "ap_ssid", "ap_ip", "rssi", "ip", "hostname"}) {
        expect(binding_template_validate_params("health", 6, old_key) != nullptr,
               "retired Wi-Fi keys are not retained as aliases");
    }
    binding_test_network = {};
    binding_test_now_ms += 2000;
    expect(binding_template_resolve_registered("health", 6, "wifi_ip", value, sizeof(value)) ==
               BINDING_RESOLVER_UNAVAILABLE,
           "stopped AP address becomes unavailable");
#endif
}

static const BindingAuthoringKey* authoring_for_key(const BindingSchemeSpec& spec, const char* key) {
    const BindingAuthoringKey* match = nullptr;
    for (uint8_t i = 0; spec.authoring && i < spec.authoring->key_count; ++i) {
        const auto& entry = spec.authoring->keys[i];
        if (std::strcmp(entry.key, key) == 0) return &entry;
        if (!match && binding_key_doc_matches(entry.key, key)) match = &entry;
    }
    return match;
}

static void expect_static_authoring_complete() {
    for (uint8_t i = 0; i < binding_template_scheme_count(); ++i) {
        const char* name = binding_template_scheme_name(i);
        if (!std::strcmp(name, "ha") || !std::strcmp(name, "ext") ||
            !std::strcmp(name, "expr") || !std::strcmp(name, "pad")) continue;
        const auto& spec = *binding_template_scheme_spec(i);
        if (!spec.authoring || !spec.authoring->key_count) {
            std::printf("  MISSING AUTHORING [%s]\n", name);
            ++g_failures;
            continue;
        }
        const uint8_t key_count = spec.free_form ? spec.doc->key_doc_count : spec.key_count();
        for (uint8_t j = 0; j < key_count; ++j) {
            const char* key = spec.free_form ? spec.doc->keys[j].key : spec.key_at(j);
            const auto* entry = authoring_for_key(spec, key);
            if (!entry) {
                std::printf("  MISSING AUTHORING KEY [%s:%s]\n", name, key);
                ++g_failures;
            } else if (!spec.free_form && entry->kind != BINDING_AUTHORING_KIND_TEXT) {
                char raw[256] = {};
                const auto status = binding_template_resolve_registered(
                    name, std::strlen(name), key, raw, sizeof(raw));
                if (status == BINDING_RESOLVER_RESOLVED && raw[0] &&
                    std::strcmp(raw, "?") && std::strcmp(raw, "---")) {
                    char* end = nullptr;
                    const double number = std::strtod(raw, &end);
                    if (end == raw || *end || !std::isfinite(number) ||
                        (entry->kind == BINDING_AUTHORING_KIND_INTEGER && std::trunc(number) != number)) {
                        std::printf("  NONNUMERIC RESOLVER [%s:%s]: %s\n", name, key, raw);
                        ++g_failures;
                    }
                }
            }
        }
        for (uint8_t j = 0; j < spec.authoring->key_count; ++j) {
            const auto& entry = spec.authoring->keys[j];
            if (std::strcmp(name, "var") == 0 && spec.free_form && is_pattern(entry.key)) {
                expect(!entry.example_value && entry.kind == BINDING_AUTHORING_KIND_TEXT &&
                           !(entry.capabilities & BINDING_AUTHORING_CAP_NUMERIC_WIDGET) &&
                           !(entry.capabilities & BINDING_AUTHORING_CAP_LIVE_SAMPLING),
                       "dynamic text names do not invent samples or numeric capabilities");
            } else {
                expect(has_text(entry.example_value), "every static value has a representative sample");
            }
            expect(entry.unit != nullptr, "every static value declares a unit or known unitless output");
            expect(entry.read_only && (entry.capabilities & BINDING_AUTHORING_CAP_DISPLAY),
                   "local sample metadata describes a read-only display value");
            expect(entry.formats & BINDING_AUTHORING_FORMAT_RAW, "raw output remains available");
            if (entry.kind != BINDING_AUTHORING_KIND_TEXT && entry.example_value) {
                char* end = nullptr;
                const double number = std::strtod(entry.example_value, &end);
                expect(end != entry.example_value && !*end && std::isfinite(number),
                       "numeric samples are complete finite numbers");
                expect(entry.kind != BINDING_AUTHORING_KIND_INTEGER || std::trunc(number) == number,
                       "integer samples are whole numbers");
            }
            if (entry.formats & BINDING_AUTHORING_FORMAT_INTEGER) {
                expect(entry.kind == BINDING_AUTHORING_KIND_INTEGER && entry.integer_format,
                       "whole-number mode declares an integer value and its native format");
                if (entry.integer_format && entry.integer_format[0])
                    expect(spec.format_param >= 0 && spec.format_param < spec.max_params,
                           "nonempty integer formats have a native format parameter");
            }
            if (entry.formats & BINDING_AUTHORING_FORMAT_NUMBER)
                expect(entry.kind == BINDING_AUTHORING_KIND_NUMBER &&
                           spec.format_param >= 0 && spec.format_param < spec.max_params,
                       "decimal formatting is explicitly supported by the resolver");
            if (entry.kind == BINDING_AUTHORING_KIND_TEXT)
                expect(entry.capabilities == BINDING_AUTHORING_CAP_DISPLAY,
                       "text samples never authorize numeric widgets or sampling");
        }
        for (uint8_t j = 0; spec.doc->reference_is_formats && j < spec.doc->reference_count; ++j) {
            const auto& row = spec.doc->reference[j];
            expect(has_text(row.sample) && row.unit && has_text(row.example),
                   "every offered format preset declares a sample, unit, and complete token");
        }
    }
}

void binding_schema_dump_json();

#if HAS_DISPLAY
static double energy_grid_kw = 0;
static double energy_peak_kw = 4;
static bool energy_available = true;

static void expect_every_scheme_composes() {
    for (uint8_t index = 0; index < binding_template_scheme_count(); ++index) {
        const char* name = binding_template_scheme_name(index);
        const auto& spec = *binding_template_scheme_spec(index);
        const uint8_t key_count = spec.free_form ? 0 : spec.key_count();
        const uint8_t count = key_count ? key_count : 1;
        for (uint8_t key = 0; key < count; ++key) {
#if IS_COFFEE_SCALE
            // These table values require an exact token and a widget-sized buffer.
            if (!std::strcmp(name, "brew") && key_count &&
                (!std::strcmp(spec.key_at(key), "stages_json") ||
                 !std::strcmp(spec.key_at(key), "summary_json"))) continue;
#endif
            PadBinding bindings[] = {{"scheme_source", ""}, {"scheme_alias", "[pad:scheme_source]"}};
            if (!key_count) {
                std::snprintf(bindings[0].value, sizeof(bindings[0].value), "%s", spec.doc->examples[0].code);
            } else {
                std::snprintf(bindings[0].value, sizeof(bindings[0].value), "[%s:%s]", name, spec.key_at(key));
            }
            PadBindingScope scope(bindings, 2);
            char direct[128], composed[128];
            const auto direct_status = binding_template_resolve_status(bindings[0].value, direct, sizeof(direct));
            // Aliases do not promise to preserve outputs beyond the token capacity.
            if (std::strlen(direct) == sizeof(direct) - 1) continue;
            const auto composed_status = binding_template_resolve_status("[pad:scheme_alias]", composed, sizeof(composed));
            const bool matches = direct_status == composed_status && !std::strcmp(direct, composed);
            if (!matches)
                std::printf("  COMPOSITION [%s]: %s -> %s (status %d -> %d)\n",
                            name, direct, composed, int(direct_status), int(composed_status));
            expect(matches, "registered scheme preserves scalar results and availability through composition");
        }
    }
#if IS_DARKROOM_TIMER
    char small_table[128];
    expect(binding_template_resolve_registered("strip", 5, "table", small_table, sizeof(small_table)) ==
               BINDING_RESOLVER_UNAVAILABLE, "strip table rejects the smaller scalar binding buffer");
    char table[1024];
    expect(binding_template_resolve_registered("strip", 5, "table", table, sizeof(table)) ==
               BINDING_RESOLVER_RESOLVED, "strip table still resolves with a widget-sized buffer");
    const size_t table_len = std::strlen(table);
    expect(table[0] == '{' && std::strstr(table, "\"rows\":[") &&
               table_len >= 2 && !std::strcmp(table + table_len - 2, "]}"),
           "strip table preserves its rows envelope with a widget-sized buffer");
#endif
}

static void expect_composed_pad_bindings() {
    BindingSchemeSpec source{1, 1, 1, -1, BINDING_VALIDATION_STANDARD, true};
    source.value_kind = +[](const char* params) {
        return !std::strcmp(params, "id") ? BINDING_VALUE_KIND_TEXT : BINDING_VALUE_KIND_NUMBER;
    };
    expect(binding_template_register("energy_test",
        +[](const char* params, char* out, size_t size) {
            if (!energy_available) return BINDING_RESOLVER_UNAVAILABLE;
            if (!std::strcmp(params, "id")) {
                std::snprintf(out, size, "001");
                return BINDING_RESOLVER_RESOLVED;
            }
            std::snprintf(out, size, "%g", !std::strcmp(params, "grid_kw")
                ? energy_grid_kw : energy_peak_kw);
            return BINDING_RESOLVER_RESOLVED;
        }, source), "register energy readings in kW");

    PadBinding bindings[] = {
        {"energy_state", "[expr:[pad:grid]>[pad:month_peak]?4:[pad:grid]<0?0:[pad:grid]<0.5?1:[pad:grid]<=2.5?2:3]"},
        {"grid", "[energy_test:grid_kw]"},
        {"month_peak", "[energy_test:peak_kw]"},
        {"id_alias", "[pad:source_id]"},
        {"source_id", "[energy_test:id]"},
    };
    PadBindingScope scope(bindings, sizeof(bindings) / sizeof(bindings[0]));
    const char* label = "[expr:[pad:energy_state]==4?\"Piek\":\"Normaal\"]";
    const char* color = "[expr:[pad:energy_state]==4?\"#FF0000\":\"#FFFFFF\"]";
    char value[192] = {};
    binding_template_resolve("[expr:((((((((1))))))))]", value, sizeof(value));
    expect(!std::strcmp(value, "1"), "ordinary expressions retain nesting beyond seven levels");
    expect(binding_template_resolve_checked("[expr:[pad:id_alias]==\"001\"?1:0]",
                                             value, sizeof(value)) &&
               !std::strcmp(value, "1"),
           "checked expression preserves numeric-looking text through composed aliases");
    for (const auto& boundary : {
            std::pair<double, const char*>{-0.1, "0"}, {0, "1"}, {0.5, "2"},
            {2.5, "2"}, {2.6, "3"}, {4.1, "4"}}) {
        energy_grid_kw = boundary.first;
        expect(binding_template_resolve_checked("[pad:energy_state]", value, sizeof(value)) &&
                   !std::strcmp(value, boundary.second),
               "production expressions compose at each energy threshold in kW");
    }
    energy_grid_kw = 0.2;
    energy_peak_kw = 0.1;
    binding_template_resolve("[pad:energy_state;%.0f]", value, sizeof(value));
    expect(!std::strcmp(value, "4"), "peak-exceeded decision takes priority over low consumption");
    binding_template_resolve(label, value, sizeof(value));
    expect(!std::strcmp(value, "Piek"), "Dutch label reuses the shared decision");
    binding_template_resolve(color, value, sizeof(value));
    expect(!std::strcmp(value, "#FF0000"), "color reuses the same decision");
    const char* inputs[] = {label, color};
    char preview[2 * BINDING_TEMPLATE_MAX_LEN];
    pad_resolve(inputs, 2, bindings, sizeof(bindings) / sizeof(bindings[0]),
                preview, BINDING_TEMPLATE_MAX_LEN);
    expect(!std::strcmp(preview, "Piek") && !std::strcmp(preview + BINDING_TEMPLATE_MAX_LEN, "#FF0000"),
           "batch previews agree with rendering for composed definitions");
    energy_available = false;
    binding_template_resolve("[pad:energy_state|offline]", value, sizeof(value));
    expect(!std::strcmp(value, "offline"), "unavailable sensor propagates to the outer fallback");
    energy_available = true;

    PadBinding deep[] = {
        {"a", "[expr:[pad:b]+1]"}, {"b", "[expr:[energy_test:grid_kw]*0+1]"},
        {"third", "[pad:a]"},
        {"cycle", "[expr:[pad:cycle]+1]"},
        {"defaulted", "[expr:[pad:defaulted|0]+1]"},
    };
    {
        PadBindingScope deeper(deep, sizeof(deep) / sizeof(deep[0]));
        binding_template_resolve("[pad:a]", value, sizeof(value));
        expect(!std::strcmp(value, "2"), "two expression-bearing named bindings resolve");
        binding_template_resolve("[expr:[expr:[expr:[pad:a]]]]", value, sizeof(value));
        expect(!std::strcmp(value, "2"), "two names plus five expressions still reach their leaf scheme");
        binding_template_resolve("[pad:third|limit]", value, sizeof(value));
        expect(!std::strcmp(value, "limit"), "third expression-bearing name is bounded");
        binding_template_resolve("[pad:cycle|cycle]", value, sizeof(value));
        expect(!std::strcmp(value, "cycle"), "production expression cycle stops safely");
        binding_template_resolve("[pad:defaulted]", value, sizeof(value));
        expect(!std::strcmp(value, "1"), "production cycle fallback applies at the first repeated name");
        std::string wrapped = "1";
        for (unsigned i = 0; i < 5; ++i) wrapped = "[expr:" + wrapped + "]";
        binding_template_resolve(wrapped.c_str(), value, sizeof(value));
        expect(!std::strcmp(value, "1"), "five active expression bindings still resolve");
        wrapped = "[expr:" + wrapped + "]";
        binding_template_resolve(wrapped.c_str(), value, sizeof(value));
        expect(!std::strcmp(value, "---"), "expression binding recursion is bounded independently of pad depth");
        wrapped = std::string(EXPR_MAX_NESTING, '(') + "1" + std::string(EXPR_MAX_NESTING, ')');
        std::snprintf(deep[1].value, sizeof(deep[1].value), "[expr:%s]", wrapped.c_str());
        binding_template_resolve("[pad:a]", value, sizeof(value));
        expect(!std::strcmp(value, "2"), "composed expressions retain the common parser ceiling with ample stack");
        wrapped = "(" + wrapped + ")";
        std::snprintf(deep[1].value, sizeof(deep[1].value), "[expr:%s]", wrapped.c_str());
        binding_template_resolve("[pad:a|stack]", value, sizeof(value));
        expect(!std::strcmp(value, "stack"), "composed expressions reject nesting above the common parser ceiling");
    }
    binding_template_resolve(label, value, sizeof(value));
    expect(!std::strcmp(value, "Piek"), "nested pad scope restores effective bindings after failures");
#if IS_COFFEE_SCALE
    extern const char* binding_test_brew_instruction;
    const char* previous = binding_test_brew_instruction;
    PadBinding instructions[] = {{"instruction", "[brew:instruction]"}, {"step", "Pour slowly"}};
    {
        PadBindingScope instruction_scope(instructions, 2);
        binding_test_brew_instruction = "[pad:step]";
        binding_template_resolve("[pad:instruction]", value, sizeof(value));
        expect(!std::strcmp(value, "Pour slowly"), "brew instructions can reuse the effective pad context");
        binding_test_brew_instruction = "[brew:instruction]";
        binding_template_resolve("[pad:instruction|cycle]", value, sizeof(value));
        expect(!std::strcmp(value, "cycle"), "scheme-level recursion is bounded even without a pad cycle");
        binding_test_brew_instruction = "[pad:instruction]";
        binding_template_resolve("[pad:instruction|cycle]", value, sizeof(value));
        expect(!std::strcmp(value, "cycle"), "mixed brew and pad cycles propagate unavailability");
        binding_test_brew_instruction = "";
        binding_template_resolve("[brew:instruction|]", value, sizeof(value));
        expect(!value[0], "absent brew guidance supports an explicitly blank label");
        binding_template_resolve("[brew:instruction|Custom guidance]", value, sizeof(value));
        expect(!std::strcmp(value, "Custom guidance"), "absent brew guidance supports a custom fallback");
    }
    binding_test_brew_instruction = previous;
#endif
}
#endif

int main(int argc, char** argv) {
    binding_builtin_schemes_init();
#if IS_VOICE_ASSISTANT
    voice_binding_init();
#endif
#if IS_DARKROOM_TIMER
    print_log_init();
    meter_init();
    expose_timer_init();
    test_strip_init();
#endif
#if IS_COFFEE_SCALE
    scale_binding_init();
    brew_binding_init();
#endif
#if IS_SHUTTER_TESTER
    shutter_binding_init();
#endif

    if (argc > 1 && std::strcmp(argv[1], "--emit-json") == 0) {
        binding_schema_dump_json();
        return 0;
    }

#if IS_COFFEE_SCALE
    {
        extern BrewStage binding_test_brew_stage;
        extern BrewCapture binding_test_brew_capture;
        extern bool binding_test_brew_capture_enabled;
        extern bool binding_test_brew_table_json(const char*, bool, const char*);
        char value[128];
        binding_template_resolve("[scale:flow_rate]", value, sizeof(value));
        expect(!std::strcmp(value, "2.5"), "scale default precision is preserved");
        binding_template_resolve("[scale:flow_rate;%d]", value, sizeof(value));
        expect(!std::strcmp(value, "2"), "scale float supports integer formatting");
        binding_template_resolve("[scale:status;%s]", value, sizeof(value));
        expect(!std::strcmp(value, "idle"), "scale text supports string formatting");
        extern float binding_test_scale_flow;
        binding_test_scale_flow = 2.5625f;
        binding_template_resolve("[scale:flow_rate;%.4f]", value, sizeof(value));
        expect(!std::strcmp(value, "2.5625"), "scale custom precision uses the unrounded reading");
        binding_template_resolve("[brew:stage_flow_pct;%.1f]", value, sizeof(value));
        expect(!std::strcmp(value, "102.5"), "brew progress uses the live scale reading");
        binding_template_resolve("[scale:positive_flow_rate;%.4f]", value, sizeof(value));
        expect(!std::strcmp(value, "2.5625"), "positive flow retains source precision");
        binding_test_scale_flow = -3.0f;
        binding_template_resolve("[scale:positive_flow_rate]", value, sizeof(value));
        expect(!std::strcmp(value, "0.0"), "pouring flow clamps negative samples");
        binding_template_resolve("[scale:flow_rate]", value, sizeof(value));
        expect(!std::strcmp(value, "-3.0"), "raw signed flow remains available");
        extern bool binding_test_scale_available;
        binding_test_scale_available = false;
        expect(binding_template_resolve_registered("scale", 5, "positive_flow_rate", value, sizeof(value)) ==
                   BINDING_RESOLVER_UNAVAILABLE, "missing scale does not look like zero flow");
        binding_test_scale_available = true;
        binding_test_scale_flow = NAN;
        expect(binding_template_resolve_registered("scale", 5, "positive_flow_rate", value, sizeof(value)) ==
                   BINDING_RESOLVER_UNAVAILABLE, "invalid flow remains unavailable");
        binding_test_scale_flow = 2.5f;
        binding_template_resolve("[scale:flow_rate;%n]", value, sizeof(value));
        expect(!std::strcmp(value, "2.5"), "scale rejects unsafe formatting");
        binding_template_resolve("[brew:stage_weight_target;%d]", value, sizeof(value));
        expect(!std::strcmp(value, "36"), "brew float supports integer formatting");
        binding_template_resolve("[brew:timer_ms;%.1f]", value, sizeof(value));
        expect(!std::strcmp(value, "12000.0"), "brew timer supports float formatting in milliseconds");
        binding_template_resolve("[brew:stage_time_current;%s]", value, sizeof(value));
        expect(!std::strcmp(value, "12"), "brew stage time retains seconds");
        binding_template_resolve("[brew:stage;%.3s]", value, sizeof(value));
        expect(!std::strcmp(value, "Pou"), "brew text supports string formatting");
        binding_template_resolve("[brew:stage_flow_target;%n]", value, sizeof(value));
        expect(!std::strcmp(value, "2.5"), "brew rejects unsafe formatting");
        binding_template_resolve("[brew:stage_weight_start]", value, sizeof(value));
        expect(!std::strcmp(value, "10.0"), "planned interval start is exposed");
        binding_template_resolve("[brew:stage_weight_added]", value, sizeof(value));
        expect(!std::strcmp(value, "8.0"), "stage-relative added weight is exposed");
        binding_template_resolve("[brew:stage_weight_amount]", value, sizeof(value));
        expect(!std::strcmp(value, "26.0"), "stage-relative target amount is exposed");
        binding_template_resolve("[brew:stage_flow_guidance_active]", value, sizeof(value));
        expect(!std::strcmp(value, "1"), "flow target guidance is separate from target availability");
        for (const auto& transition : {std::make_pair(STAGE_MANUAL, "manual"),
                                      std::make_pair(STAGE_AUTO_WEIGHT, "weight"),
                                      std::make_pair(STAGE_AUTO_TIME, "time")}) {
            binding_test_brew_stage.type = transition.first;
            binding_template_resolve("[brew:stage_transition]", value, sizeof(value));
            expect(!std::strcmp(value, transition.second), "stage transition describes actual advance behavior");
        }
        binding_test_brew_stage.type = STAGE_MANUAL;

        extern float binding_test_brew_dose;
        binding_template_resolve("[brew:ratio;%.1f|No dose]", value, sizeof(value));
        expect(!std::strcmp(value, "2.0"), "brew ratio resolves when dose is known");
        binding_test_brew_dose = 0;
        expect(binding_template_resolve_registered("brew", 4, "ratio", value, sizeof(value)) ==
                   BINDING_RESOLVER_UNAVAILABLE,
               "brew ratio is unavailable without a dose");
        binding_template_resolve("[brew:ratio|No dose]", value, sizeof(value));
        expect(!std::strcmp(value, "No dose"), "unknown brew dose uses the ratio fallback");
        binding_test_brew_dose = 18.0f;

        extern const char* binding_test_brew_error;
        binding_template_resolve("[brew:error|No error]", value, sizeof(value));
        expect(!value[0], "brew error is empty when no error is reported");
        binding_test_brew_error = "Tare request rejected";
        binding_template_resolve("[brew:error;%s]", value, sizeof(value));
        expect(!std::strcmp(value, binding_test_brew_error), "brew error exposes the current failure");
        binding_test_brew_error = "";

        for (const char* key : {"tpl_0_name", "template_count", "weight", "flow_rate",
                                "stage_weight_current", "stage_flow_current"}) {
            expect(binding_template_resolve_registered("brew", 4, key, value, sizeof(value)) ==
                       BINDING_RESOLVER_UNAVAILABLE,
                   "brew does not resolve removed template indices or sensor aliases");
        }

        char table[1024];
        strlcpy(binding_test_brew_stage.name, "Q\"\\\n\xc3\xa9", sizeof(binding_test_brew_stage.name));
        expect(binding_template_resolve_registered("brew", 4, "stages_json", table, sizeof(table)) ==
                   BINDING_RESOLVER_RESOLVED &&
                   binding_test_brew_table_json(table, false, "> Q\"\\\n\xc3\xa9"),
               "stage table escapes user text and remains parseable");
        size_t required = std::strlen(table) + 1;
        expect(binding_template_resolve_registered("brew", 4, "stages_json", table, required) ==
                   BINDING_RESOLVER_RESOLVED,
               "stage table fits exactly");
        expect(binding_template_resolve_registered("brew", 4, "stages_json", table, required - 1) ==
                   BINDING_RESOLVER_UNAVAILABLE,
               "stage table rejects truncated output");
        strlcpy(binding_test_brew_stage.name, "Pour", sizeof(binding_test_brew_stage.name));

        strlcpy(binding_test_brew_capture.label, "A\"\\\n\xc3\xa9", sizeof(binding_test_brew_capture.label));
        strlcpy(binding_test_brew_capture.unit, "\"g", sizeof(binding_test_brew_capture.unit));
        binding_test_brew_capture.value = 12.0f;
        binding_test_brew_capture_enabled = true;
        expect(binding_template_resolve_registered("brew", 4, "summary_json", table, sizeof(table)) ==
                   BINDING_RESOLVER_RESOLVED &&
                   binding_test_brew_table_json(table, true, "A\"\\\n\xc3\xa9"),
               "summary table escapes captures and remains parseable");
        required = std::strlen(table) + 1;
        expect(binding_template_resolve_registered("brew", 4, "summary_json", table, required - 1) ==
                   BINDING_RESOLVER_UNAVAILABLE,
               "summary table rejects truncated output");
        binding_test_brew_capture_enabled = false;
    }
#endif

    {
        char value[128];
        expect(time_service_set_timezone("UTC"), "set device timezone");
        binding_template_resolve("[expr:datetime(0)]", value, sizeof(value));
        expect(!std::strcmp(value, "1970-01-01 00:00"), "epoch zero uses device timezone");
        binding_template_resolve("[expr:datetime(1719835200,\"%H:%M\",\"Europe/Amsterdam\")]", value, sizeof(value));
        expect(!std::strcmp(value, "14:00"), "datetime applies daylight saving");
        binding_template_resolve("[expr:datetime(1704110400,\"%H:%M\",\"Europe/Amsterdam\")]", value, sizeof(value));
        expect(!std::strcmp(value, "13:00"), "datetime applies winter timezone");
        binding_template_resolve("[expr:datetime(0,\"%H:%M:%S.%ms\",\"UTC\")]", value, sizeof(value));
        expect(!std::strcmp(value, "00:00:00.000"), "timestamp subsecond formats");
        binding_template_resolve("[expr:datetime(1.5)|invalid]", value, sizeof(value));
        expect(!std::strcmp(value, "invalid"), "fractional epoch uses fallback");
        binding_template_resolve("[expr:datetime(0,\"%H:%M\",\"Not/AZone\")|invalid]", value, sizeof(value));
        expect(!std::strcmp(value, "invalid"), "invalid timezone uses fallback");
        binding_template_resolve("[expr:datetime(\"2026-12-03T13:45\",\"%H:%M\")]", value, sizeof(value));
        expect(!std::strcmp(value, "13:45"), "offset-free ISO time retains wall time");
        binding_template_resolve("[expr:datetime(\"2024-02-29T23:30:00-02:00\",\"%F %R\",\"UTC\")]", value, sizeof(value));
        expect(!std::strcmp(value, "2024-03-01 01:30"), "ISO offset crosses day boundary");
        binding_template_resolve("[expr:datetime(\"2024-07-01T12:00Z\",\"%H:%M\",\"Europe/Amsterdam\")]", value, sizeof(value));
        expect(!std::strcmp(value, "14:00"), "ISO instant applies daylight saving");
        binding_template_resolve("[expr:datetime(\"2024-10-27T02:30:00+02:00\",\"%H:%M\",\"UTC\")]", value, sizeof(value));
        expect(!std::strcmp(value, "00:30"), "first repeated local hour keeps its offset");
        binding_template_resolve("[expr:datetime(\"2024-10-27T02:30:00+01:00\",\"%H:%M\",\"UTC\")]", value, sizeof(value));
        expect(!std::strcmp(value, "01:30"), "second repeated local hour keeps its offset");
        for (const char* input : {
                 "[expr:datetime(\"2023-02-29T12:00\")|invalid]",
                 "[expr:datetime(\"2026-12-03T24:00\")|invalid]",
                 "[expr:datetime(\"2026-12-03T12:00+24:00\")|invalid]",
                 "[expr:datetime(\"2026-12-03T12:00\",\"%H:%M\",\"UTC\")|invalid]",
                 "[expr:datetime(\"2026-12-03T12:00\",\"%z\")|invalid]",
                 "[expr:datetime(\"2026-12-03T12:00:00.1Z\")|invalid]"}) {
            binding_template_resolve(input, value, sizeof(value));
            expect(!std::strcmp(value, "invalid"), "invalid or ambiguous ISO time uses fallback");
        }
#if HAS_PSRAM
        binding_template_resolve("[expr:datetime([item:created_at])|missing]", value, sizeof(value));
        expect(!std::strcmp(value, "missing"), "unavailable nested timestamp uses fallback");
#endif
        binding_template_resolve("[expr:duration(65000,\"ms\")]", value, sizeof(value));
        expect(!std::strcmp(value, "1:05"), "duration expression resolves");
        binding_template_resolve("[expr:1 ? 12 : \"\";%.0f s]", value, sizeof(value));
        expect(!std::strcmp(value, "12 s"), "conditional number includes formatted unit");
        binding_template_resolve("[expr:1 ? 0 : \"\";%.0f s]", value, sizeof(value));
        expect(!std::strcmp(value, "0 s"), "conditional zero retains formatted unit");
        binding_template_resolve("[expr:0 ? 12 : \"\";%.0f s]", value, sizeof(value));
        expect(!std::strcmp(value, ""), "empty conditional result hides number and unit");
    }

    expect(binding_template_scheme_count() > 0, "production profile registered binding schemes");
#if HAS_CAMERA
    {
        extern CameraMotionStatus binding_test_camera;
        char value[64] = {};
        binding_test_camera = {};
        binding_template_resolve("[camera:last_motion_at|missing]", value, sizeof(value));
        expect(!std::strcmp(value, "missing"), "missing camera timestamp uses fallback");
        binding_test_camera.has_last_motion = true;
        binding_test_camera.last_motion_epoch = 1704110400;
        binding_template_resolve("[camera:last_motion_at]", value, sizeof(value));
        expect(!std::strcmp(value, "1704110400"), "camera timestamp resolves as Unix seconds");
        binding_test_camera = {};
    }
#endif
    expect(binding_template_validate_params("health", 6, "table") != nullptr,
           "removed health Table binding is rejected");
    expect(binding_template_validate_params("health", 6, "extended_table") != nullptr,
           "removed extended health Table binding is rejected");
    expect(scheme_is_registered("ha") == bool((HAS_HOME_ASSISTANT && HAS_DISPLAY)), "HA registration matches gate");
    expect(scheme_is_registered("battery") == bool(HAS_BATTERY_INFO), "battery registration matches gate");
#if !HAS_BATTERY_INFO
    {
        char value[64] = {};
        binding_template_resolve("[battery:percentage|N/A]", value, sizeof(value));
        expect(std::strcmp(value, "ERR:unknown") == 0, "excluded battery scheme does not register a fallback stub");
    }
#endif
    expect(scheme_is_registered("ext") == bool(HAS_EXTERNAL_DATA), "external data registration matches gate");
    expect(scheme_is_registered("voice_note") == bool(HAS_VOICE_NOTES),
           "voice recorder registration matches gate");
    expect(scheme_is_registered("pad") == bool(HAS_DISPLAY),
           "named bindings are registered whenever display is enabled");
    expect(scheme_is_registered("ha") == bool((HAS_HOME_ASSISTANT && HAS_DISPLAY)), "HA registration matches gate");
#if HAS_EXTERNAL_DATA
    {
        char value[192] = {};
        binding_template_resolve("[ext:weather;current.temperature_2m;%.1f C|No data]", value, sizeof(value));
        expect(std::strcmp(value, "12.5 C") == 0, "external data binding formats a cached value");
        binding_template_resolve("[ext:weather;scientific;%d|No data]", value, sizeof(value));
        expect(std::strcmp(value, "123456789") == 0, "external binding formats scientific numbers as integers");
        binding_template_resolve("[ext:weather;missing|No data]", value, sizeof(value));
        expect(std::strcmp(value, "No data") == 0, "external data binding uses fallback for missing data");
        binding_template_resolve("[ext:weather;current.temperature_2m;%200s|No data]", value, sizeof(value));
        expect(std::strcmp(value, "No data") == 0, "external data binding rejects oversized formatted values");
        binding_template_resolve("[ext:weather;duration]", value, sizeof(value));
        expect(std::strcmp(value, "99") == 0, "external JSON duration remains accessible");
        binding_template_resolve("[ext:weather;@duration]", value, sizeof(value));
        expect(std::strcmp(value, "100") == 0, "external JSON at-prefixed key remains accessible");
        binding_template_resolve("[ext:weather;.@duration;%.0f ms|Unknown]", value, sizeof(value));
        expect(std::strcmp(value, "420 ms") == 0, "external statistic uses the normal format");
        binding_template_resolve("[ext:weather;.@age|Unknown]", value, sizeof(value));
        expect(std::strcmp(value, "Unknown") == 0, "unavailable external statistic uses fallback");
        binding_template_resolve("[ext:missing;.@duration|Unknown]", value, sizeof(value));
        expect(std::strcmp(value, "Unknown") == 0, "unknown source statistic uses fallback");
    }
#endif
#if HAS_DISPLAY || HAS_BUTTON
    {
        char value[192] = {};
        binding_template_resolve("[color:media-bg]", value, sizeof(value));
        expect(std::strcmp(value, "#263238") == 0, "named color resolves without expanding saved references");
        std::strcpy(binding_test_color, "#123456");
        binding_template_resolve("[color:media-bg]", value, sizeof(value));
        expect(std::strcmp(value, "#123456") == 0, "named color references see palette updates");
        binding_template_resolve("[color:missing]", value, sizeof(value));
        expect(std::strcmp(value, "#FF00FF") == 0, "missing named colors are magenta");
        binding_template_resolve("[expr:1 ? [color:media-bg] : \"#FFFFFF\"]", value, sizeof(value));
        expect(std::strcmp(value, "#123456") == 0, "named colors compose inside expressions");
        std::strcpy(binding_test_color, "#263238");
    }
    expect(scheme_is_registered("var"),
           "runtime variables are registered independently of network bindings");
#else
    expect(!scheme_is_registered("var"), "runtime variables follow the action/display boundary");
#endif
    if (scheme_is_registered("var")) {
        char value[192] = {};
        const BindingSchemeSpec* var_spec = nullptr;
        for (uint8_t index = 0; index < binding_template_scheme_count(); ++index) {
            if (std::strcmp(binding_template_scheme_name(index), "var") == 0)
                var_spec = binding_template_scheme_spec(index);
        }
        expect(var_spec && var_spec->free_form && var_spec->doc && var_spec->doc->param_count &&
                   var_spec->doc->params[0].validation_pattern &&
                   std::strcmp(var_spec->doc->params[0].validation_pattern,
                               "^[A-Za-z0-9_.-]{1,32}$") == 0,
               "var uses a dynamic-name validation contract");
        expect(var_spec && var_spec->authoring && var_spec->authoring->key_count == 1 &&
                   var_spec->authoring->keys[0].kind == BINDING_AUTHORING_KIND_TEXT &&
                   !var_spec->authoring->keys[0].example_value &&
                   !(var_spec->authoring->keys[0].capabilities & BINDING_AUTHORING_CAP_NUMERIC_WIDGET),
               "var authoring has no invented sample or numeric capability");
        expect(binding_template_validate_params("var", 3, "counter") == nullptr,
               "free-form variable name validates before assignment");
        expect(binding_template_validate_params("var", 3, "bad/name") != nullptr,
               "variable name rejects invalid characters");
        expect(binding_template_validate_params("var", 3, "[health:cpu]") != nullptr,
               "variable name rejects nested bindings");
        expect(runtime_variable_set("counter", "5") == RUNTIME_VARIABLE_STORED,
               "runtime variable can be assigned in production profile");
        expect(binding_template_resolve("[var:counter]", value, sizeof(value)) &&
                   std::strcmp(value, "5") == 0,
               "var binding returns the stored string");
        expect(binding_template_resolve_checked("[var:unset|0]", value, sizeof(value)) &&
                   std::strcmp(value, "0") == 0,
               "explicit fallback resolves an unset variable successfully");
        expect(runtime_variable_set("template", "[health:cpu]") == RUNTIME_VARIABLE_STORED,
               "binding-looking text can be stored literally");
        expect(binding_template_resolve("[var:template]", value, sizeof(value)) &&
                   std::strcmp(value, "[health:cpu]") == 0,
               "stored templates are not evaluated recursively");
    }
#if (HAS_HOME_ASSISTANT && HAS_DISPLAY)
    {
        char value[64] = {};
        binding_template_resolve("[ha:sensor.power]", value, sizeof(value));
        expect(std::strcmp(value, "12.5") == 0, "HA state resolves through production scheme");
        binding_template_resolve("[ha:light.kitchen;attributes.brightness]", value, sizeof(value));
        expect(std::strcmp(value, "42") == 0, "HA attribute path resolves through production scheme");
        binding_template_resolve("[ha:sensor.power;.;%.1f W]", value, sizeof(value));
        expect(std::strcmp(value, "12.5 W") == 0, "HA formatting uses shared value formatting");
        binding_template_resolve("[ha:sensor.power;attributes.missing|Offline]", value, sizeof(value));
        expect(std::strcmp(value, "Offline") == 0, "missing HA attributes use outer fallback");
        binding_template_resolve("[expr:[ha:sensor.power]*2;%.0f]", value, sizeof(value));
        expect(std::strcmp(value, "25") == 0, "HA bindings compose with expressions");
        PadBinding named{};
        std::snprintf(named.name, sizeof(named.name), "power");
        std::snprintf(named.value, sizeof(named.value), "[ha:sensor.power]");
        pad_binding_set_bindings(&named, 1);
        binding_template_resolve("[pad:power;%.1f W]", value, sizeof(value));
        expect(std::strcmp(value, "12.5 W") == 0, "HA bindings compose with named pad values");
        pad_binding_set_bindings(nullptr, 0);
    }
#endif
    expect_key_patterns();
    expect_health_authoring_contract();
    expect_static_authoring_complete();
#if defined(BINDING_SCHEMA_PROFILE_FULL)
    {
        const BindingSchemeSpec* sensor = nullptr;
        for (uint8_t index = 0; index < binding_template_scheme_count(); ++index) {
            if (std::strcmp(binding_template_scheme_name(index), "sensor") == 0)
                sensor = binding_template_scheme_spec(index);
        }
        expect(sensor && sensor->authoring && sensor->authoring->key_count == 3,
               "local sensors declare authoring metadata for each registered field");
        if (sensor && sensor->authoring) {
            const BindingAuthoringKey& temperature = sensor->authoring->keys[0];
            expect(temperature.kind == BINDING_AUTHORING_KIND_NUMBER &&
                       temperature.formats == (BINDING_AUTHORING_FORMAT_RAW |
                                                BINDING_AUTHORING_FORMAT_NUMBER),
                   "sensor formatting matches the floating-point resolver");
            expect(temperature.example_value &&
                       std::strcmp(temperature.example_value, "21.37") == 0 &&
                       temperature.unit && std::strcmp(temperature.unit, "\xC2\xB0" "C") == 0,
                   "sensor definition supplies a representative sample and unit");
            expect(temperature.read_only &&
                       (temperature.capabilities & BINDING_AUTHORING_CAP_NUMERIC_WIDGET),
                   "sensor numeric support is explicit rather than inferred from its sample");
        }
        char value[64] = {};
        binding_template_resolve("[sensor:temperature|Offline]", value, sizeof(value));
        expect(std::strcmp(value, "Offline") == 0,
               "authoring examples never replace unavailable runtime readings");
    }
#endif
    {
        const BindingSchemeSpec* spec = nullptr;
        for (uint8_t index = 0; index < binding_template_scheme_count(); ++index) {
            const char* name = binding_template_scheme_name(index);
            if (name && std::strcmp(name, "time") == 0) {
                spec = binding_template_scheme_spec(index);
                break;
            }
        }
        expect(spec && spec->doc && spec->doc->param_count &&
                   spec->doc->params[0].default_value &&
                   std::strcmp(spec->doc->params[0].default_value, "%H:%M") == 0,
               "time binding provides a usable default format");
    }
#if HAS_DISPLAY
    {
        char value[64] = {};
        PadBinding named{};
        std::snprintf(named.name, sizeof(named.name), "local");
        std::snprintf(named.value, sizeof(named.value), "[health:cpu]");
        pad_binding_set_bindings(&named, 1);
        binding_template_resolve("[pad:local]", value, sizeof(value));
        expect(std::strcmp(value, "73") == 0,
               "display-only named bindings resolve local health values");
        pad_binding_set_bindings(nullptr, 0);
    }
#endif
    expect_scheme_docs_complete();
    expect(all_registered_finite_keys_are_recognized(),
           "every production finite key is not unknown to its real resolver");
    expect_structural_resolvers_are_invoked();
#if HAS_HA_VOICE
    {
        char value[64] = {};
        binding_test_assist_state.source = HaAssistSource::None;
        binding_template_resolve("[assist:source|none]", value, sizeof(value));
        expect(!std::strcmp(value, "none"), "assist source fallback when unavailable");
        binding_test_assist_state.source = HaAssistSource::Announcement;
        binding_template_resolve("[assist:source]", value, sizeof(value));
        expect(!std::strcmp(value, "announcement"), "assist announcement source");
        binding_test_assist_state.source = HaAssistSource::Conversation;
        binding_template_resolve("[assist:source]", value, sizeof(value));
        expect(!std::strcmp(value, "conversation"), "assist conversation source");
        binding_test_assist_state = {};
    }
#endif
#if ALARM_ENABLED
    expect(scheme_is_registered("alarm"), "alarm registered when enabled");
    extern AlarmSnapshot binding_test_alarm;
    auto alarm_expect = [](const char* key, const char* expected) {
        char value[32] = {};
        expect(binding_template_resolve_registered("alarm", 5, key, value, sizeof(value)) == BINDING_RESOLVER_RESOLVED,
               key);
        expect(!strcmp(value, expected), expected);
    };
    alarm_expect("1_time", "07:30");
    alarm_expect("1_enabled", "ON");
    alarm_expect("1_ready", "ON");
    alarm_expect("1_state", "ringing");
    alarm_expect("active_id", "1");
    binding_test_alarm.weekdays = 62;
    binding_test_alarm.next_epoch = 1704094200;
    binding_test_alarm.next_seconds = 60;
    binding_test_alarm.next_ring_seconds = 0;
    binding_test_alarm.pending_commands = 2;
    alarm_expect("1_day_0", "OFF");
    alarm_expect("1_day_1", "ON");
    alarm_expect("1_minutes", "450");
    alarm_expect("1_next_at", "1704094200");
    alarm_expect("1_next_seconds", "60");
    alarm_expect("1_next_available", "ON");
    alarm_expect("1_next_ring_seconds", "0");
    alarm_expect("1_save_state", "pending");
    binding_test_alarm.pending_commands = 0;
    binding_test_alarm.completed_commands = 3;
    binding_test_alarm.save_pending = true;
    alarm_expect("1_save_state", "pending");
    binding_test_alarm.save_failed = true;
    alarm_expect("1_save_state", "failed");
    binding_test_alarm.save_pending = binding_test_alarm.save_failed = false;
    alarm_expect("1_save_state", "saved");
    alarm_expect("1_snooze_seconds", "");
    binding_test_alarm = {false, 0, 5, ALARM_SNOOZED, false, false, false, false, 0};
    {
        char missing[32] = {};
        binding_template_resolve("[alarm:1_next_at|missing]", missing, sizeof(missing));
        expect(!std::strcmp(missing, "missing"), "missing alarm timestamp uses fallback");
    }
    binding_test_alarm.snooze_remaining = 539;
    binding_test_alarm.next_ring_seconds = 539;
    alarm_expect("1_snooze_seconds", "539");
    alarm_expect("1_next_ring_seconds", "539");
    alarm_expect("1_next_seconds", "");
    alarm_expect("1_next_available", "OFF");
    alarm_expect("1_time", "00:05");
    alarm_expect("1_enabled", "OFF");
    alarm_expect("1_ready", "OFF");
    alarm_expect("1_state", "snoozed");
    alarm_expect("active_id", "1");
    binding_test_alarm.state = ALARM_IDLE;
    alarm_expect("1_state", "idle");
    alarm_expect("active_id", "0");
    char value[32] = {};
    expect(binding_template_resolve_registered("alarm", 5, "2_time", value, sizeof(value)) == BINDING_RESOLVER_UNKNOWN,
           "unknown alarm key rejected");
#else
    expect(!scheme_is_registered("alarm"), "alarm absent when disabled");
#endif
#if !HAS_PSRAM
    expect(!psramFound(), "no PSRAM present in the no-PSRAM profile");
    PsramJsonAllocator allocator;
    void* memory = allocator.allocate(128);
    expect(memory != nullptr, "JSON allocation falls back to internal heap");
    allocator.deallocate(memory);
#endif
#if HAS_CAMERA && HAS_DISPLAY
    expect(scheme_is_registered("camera"), "camera scheme registered on camera display profile");
#endif

#if HAS_DISPLAY
    expect_every_scheme_composes();
    expect_composed_pad_bindings();
#endif
    std::printf("=== Results: %d failure(s) ===\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}