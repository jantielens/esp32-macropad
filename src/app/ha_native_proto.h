#pragma once

#include "board_config.h"

#if HAS_HOME_ASSISTANT
#include <stddef.h>
#include <stdint.h>

// Bounded encoder/decoder for the ESPHome native API messages this firmware
// implements. Message IDs and field numbers follow the MIT-licensed api.proto
// of ESPHome 2026.12.1; this is an independent implementation of that subset.
namespace ha_native_proto {

enum MessageType : uint16_t {
    HelloRequest = 1,
    HelloResponse = 2,
    DisconnectRequest = 5,
    DisconnectResponse = 6,
    PingRequest = 7,
    PingResponse = 8,
    DeviceInfoRequest = 9,
    DeviceInfoResponse = 10,
    ListEntitiesRequest = 11,
    ListEntitiesBinarySensorResponse = 12,
    ListEntitiesSensorResponse = 16,
    ListEntitiesSwitchResponse = 17,
    ListEntitiesDoneResponse = 19,
    SubscribeStatesRequest = 20,
    BinarySensorStateResponse = 21,
    SensorStateResponse = 25,
    SwitchStateResponse = 26,
    SwitchCommandRequest = 33,
    SubscribeHomeassistantServicesRequest = 34,
    HomeassistantActionRequest = 35,
    SubscribeHomeAssistantStatesRequest = 38,
    SubscribeHomeAssistantStateResponse = 39,
    HomeAssistantStateResponse = 40,
    ListEntitiesTextSensorResponse = 18,
    TextSensorStateResponse = 27,
    ListEntitiesSelectResponse = 52,
    SelectStateResponse = 53,
    SelectCommandRequest = 54,
    ListEntitiesButtonResponse = 61,
    ButtonCommandRequest = 62,
    ListEntitiesMediaPlayerResponse = 63,
    MediaPlayerStateResponse = 64,
    MediaPlayerCommandRequest = 65,
    SubscribeVoiceAssistantRequest = 89,
    VoiceAssistantRequest = 90,
    VoiceAssistantResponse = 91,
    VoiceAssistantEventResponse = 92,
    VoiceAssistantAudio = 106,
    ListEntitiesEventResponse = 107,
    EventResponse = 108,
    VoiceAssistantAnnounceRequest = 119,
    VoiceAssistantAnnounceFinished = 120,
    VoiceAssistantConfigurationRequest = 121,
    VoiceAssistantConfigurationResponse = 122,
    NoiseEncryptionSetKeyRequest = 124,
    NoiseEncryptionSetKeyResponse = 125,
};

enum VoiceEvent : uint32_t {
    EventError = 0,
    EventRunStart = 1,
    EventRunEnd = 2,
    EventSttStart = 3,
    EventSttEnd = 4,
    EventIntentStart = 5,
    EventIntentEnd = 6,
    EventTtsStart = 7,
    EventTtsEnd = 8,
    EventSttVadStart = 11,
    EventSttVadEnd = 12,
    EventIntentProgress = 100,
};

constexpr uint32_t api_version_major = 1;
// 1.14 keeps voice and media-player feature flags authoritative and does not
// require the DeviceCapabilities request introduced in 1.15.
constexpr uint32_t api_version_minor = 14;
constexpr uint32_t voice_feature_voice_assistant = 1u << 0;
constexpr uint32_t voice_feature_api_audio = 1u << 2;
constexpr uint32_t voice_feature_announce = 1u << 4;
constexpr uint32_t voice_feature_start_conversation = 1u << 5;
// api.proto defines API audio as 1; aioesphomeapi (used by Home Assistant) sends 1 << 2.
constexpr uint32_t subscribe_flag_api_audio = 1u | (1u << 2);
constexpr uint32_t media_player_state_idle = 1;
constexpr uint32_t media_player_state_playing = 2;
constexpr uint32_t media_player_command_stop = 2;
constexpr uint32_t media_player_feature_volume_set = 1u << 2;
constexpr uint32_t media_player_feature_play_media = 1u << 9;
constexpr uint32_t media_player_feature_stop = 1u << 12;
constexpr uint32_t media_player_feature_browse_media = 1u << 17;
constexpr uint32_t media_player_feature_announce = 1u << 20;
constexpr uint32_t media_format_purpose_announcement = 1;
constexpr uint32_t sensor_state_class_measurement = 1;
constexpr uint32_t entity_category_diagnostic = 2;

class Writer {
public:
    Writer(uint8_t* buffer, size_t capacity) : buffer_(buffer), capacity_(capacity) {}
    void uint(uint32_t field, uint32_t value);
    void boolean(uint32_t field, bool value);
    void string(uint32_t field, const char* value);
    void bytes(uint32_t field, const uint8_t* data, size_t size);
    void fixed32(uint32_t field, uint32_t value);
    void float32(uint32_t field, float value);
    size_t size() const { return size_; }
    bool ok() const { return !overflow_; }

private:
    void tag(uint32_t field, uint8_t wire);
    void varint(uint64_t value);
    void raw(const void* data, size_t size);
    uint8_t* buffer_;
    size_t capacity_;
    size_t size_ = 0;
    bool overflow_ = false;
};

struct Field {
    uint32_t number = 0;
    uint8_t wire = 0;
    uint64_t value = 0;           // varint or fixed32/fixed64
    const uint8_t* data = nullptr; // length-delimited payload
    size_t size = 0;
};

class Reader {
public:
    Reader(const uint8_t* data, size_t size) : data_(data), end_(data + size) {}
    // Returns false at the end of input or on malformed input; check error().
    bool next(Field& field);
    bool error() const { return error_; }

private:
    bool varint(uint64_t& value);
    const uint8_t* data_;
    const uint8_t* end_;
    bool error_ = false;
};

struct Hello {
    uint32_t major = 0;
    uint32_t minor = 0;
    bool outgoing_connection_target = false;
};

struct VoiceSubscription {
    bool subscribe = false;
    uint32_t flags = 0;
};

struct VoiceResponse {
    uint32_t port = 0;
    bool error = false;
};

struct Announcement {
    char media_id[512]{};
    char text[1025]{};
    char preannounce_media_id[512]{};
    bool start_conversation = false;
};

struct MediaPlayerCommand {
    uint32_t key = 0;
    uint32_t command = 0;
    float volume = 0;
    bool has_command = false;
    bool has_volume = false;
    bool has_media_url = false;
    bool has_announcement = false;
    bool announcement = false;
    char media_url[512]{};
};

bool decode_hello(const uint8_t* data, size_t size, Hello& out);
bool decode_voice_subscription(const uint8_t* data, size_t size, VoiceSubscription& out);
bool decode_voice_response(const uint8_t* data, size_t size, VoiceResponse& out);
bool decode_announcement(const uint8_t* data, size_t size, Announcement& out);
bool decode_media_player_command(const uint8_t* data, size_t size, MediaPlayerCommand& out);

// Switch, select, and button commands share key = 1; field 2 is the switch state or select option.
struct EntityCommand {
    uint32_t key = 0;
    bool state = false;
    char option[32]{};
};
// Rejects a missing key and select options that do not fit.
bool decode_entity_command(const uint8_t* data, size_t size, EntityCommand& out);

// Views into the received payload; strings are not NUL-terminated.
struct HomeAssistantState {
    const char* entity = nullptr;
    size_t entity_size = 0;
    const char* state = nullptr;
    size_t state_size = 0;
    const char* attribute = nullptr;
    size_t attribute_size = 0;
};
// Rejects malformed input and a missing entity ID.
bool decode_home_assistant_state(const uint8_t* data, size_t size, HomeAssistantState& out);
// Asks HA to forward an entity state, or one attribute when attribute is non-empty.
bool encode_state_subscription(uint8_t* out, size_t capacity, size_t& size, const char* entity,
                               const char* attribute);

// Calls visit(name, name_size, value, value_size) for each data pair.
using EventDataVisitor = void (*)(void* context, const char* name, size_t name_size,
                                  const char* value, size_t value_size);
bool decode_voice_event(const uint8_t* data, size_t size, uint32_t& type,
                        EventDataVisitor visit, void* context);

struct DeviceInfo {
    const char* name;
    const char* friendly_name;
    const char* mac_address;
    const char* version;
    const char* compilation_time;
    const char* model;
    const char* manufacturer;
    uint32_t webserver_port; // 0 omits Home Assistant's "Visit" link.
    bool encryption_provisionable;
};

// Encoders return false when the payload does not fit; size receives the payload length.
bool encode_hello_response(uint8_t* out, size_t capacity, size_t& size, const char* server_info,
                           const char* name, bool outgoing_connection_supported);
bool encode_device_info(uint8_t* out, size_t capacity, size_t& size, const DeviceInfo& info,
                        uint32_t voice_feature_flags);
bool decode_encryption_set_key_request(const uint8_t* data, size_t size, char (&key)[45]);
bool encode_encryption_set_key_response(uint8_t* out, size_t capacity, size_t& size, bool success);

struct SensorInfo {
    uint32_t key;
    const char* object_id;
    const char* name;
    const char* unit;
    const char* device_class;
    uint32_t state_class;
    uint32_t entity_category;
    uint32_t accuracy_decimals;
    bool disabled_by_default;
};

bool encode_sensor_info(uint8_t* out, size_t capacity, size_t& size, const SensorInfo& info);
// A missing state reports the sensor as unknown in Home Assistant.
bool encode_sensor_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, float value, bool missing);

struct TextSensorInfo {
    uint32_t key;
    const char* object_id;
    const char* name;
    const char* icon;
    bool disabled_by_default;
    uint32_t entity_category;
    const char* device_class;
};
bool encode_text_sensor_info(uint8_t* out, size_t capacity, size_t& size, const TextSensorInfo& info);
bool encode_text_sensor_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key,
                              const char* state, bool missing);

// Switch, button, and binary sensor entities share these list fields.
struct EntityInfo {
    uint32_t key;
    const char* object_id;
    const char* name;
    const char* icon;
    const char* device_class;
    uint32_t entity_category;
};
bool encode_binary_sensor_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info);
// A missing state reports the binary sensor as unknown in Home Assistant.
bool encode_binary_sensor_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, bool state,
                                bool missing);
bool encode_switch_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info);
bool encode_switch_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, bool state);
bool encode_button_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info);
bool encode_select_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info,
                        const char* const* options, size_t option_count);
// A null or missing option reports the select as unknown in Home Assistant.
bool encode_select_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, const char* option);
bool encode_event_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info,
                       const char* const* types, size_t count);
bool encode_event_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, const char* type);

// Device entities. Keys are stable; changing one creates a new entity in Home Assistant.
constexpr SensorInfo wifi_signal_sensor{
    0x52535349, // "RSSI"
    "wifi_signal", "Wi-Fi signal", "dBm", "signal_strength",
    sensor_state_class_measurement, entity_category_diagnostic, 0, false};
constexpr SensorInfo internal_heap_sensor{
    0x48454150, // "HEAP"
    "internal_heap_free", "Internal heap free", "B", "data_size",
    sensor_state_class_measurement, entity_category_diagnostic, 0, true};
constexpr EntityInfo screen_on_switch{0x5343524e, "screen_on", "Screen", "mdi:monitor", nullptr, 0}; // "SCRN"
constexpr EntityInfo active_screen_select{0x50414745, "active_screen", "Active screen", "mdi:view-grid", nullptr,
                                          0}; // "PAGE"
constexpr EntityInfo restart_button{0x52535452, "restart", "Restart", nullptr, "restart",
                                    entity_category_diagnostic}; // "RSTR"
constexpr EntityInfo automation_event{0x41555445, "automation_event", "Automation event", nullptr, nullptr, 0};
constexpr EntityInfo speaker_media_player{0x4d505331, "speaker", "Speaker", nullptr, nullptr, 0}; // "MPS1"
bool encode_media_player_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info);
bool encode_media_player_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, uint32_t state,
                               float volume);
// One action data entry. Parsed values go in data_template, which HA renders
// to native numbers and booleans; other values stay plain strings in data.
struct ActionField {
    const char* key;
    const char* value;
    bool parsed;
};
// `action` is "domain.service".
bool encode_action_request(uint8_t* out, size_t capacity, size_t& size, const char* action,
                           const ActionField* fields, size_t count, bool is_event = false);
bool encode_voice_start(uint8_t* out, size_t capacity, size_t& size, const char* conversation_id);
bool encode_voice_stop(uint8_t* out, size_t capacity, size_t& size);
bool encode_voice_audio(uint8_t* out, size_t capacity, size_t& size, const uint8_t* pcm, size_t pcm_size,
                        bool end);
bool encode_announce_finished(uint8_t* out, size_t capacity, size_t& size, bool success);

// Decodes ESPHome's padded standard-base64 API key; rejects any other length or syntax.
bool decode_key(const char* text, uint8_t (&key)[32]);

} // namespace ha_native_proto
#endif
