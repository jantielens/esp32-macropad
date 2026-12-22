#include "ha_native_proto.h"

#if HAS_HOME_ASSISTANT
#include <math.h>
#include <string.h>

namespace ha_native_proto {
namespace {
constexpr uint8_t wire_varint = 0;
constexpr uint8_t wire_fixed64 = 1;
constexpr uint8_t wire_length = 2;
constexpr uint8_t wire_fixed32 = 5;

template <typename Encode>
bool encode(uint8_t* out, size_t capacity, size_t& size, Encode body) {
    Writer writer(out, capacity);
    body(writer);
    size = writer.size();
    return writer.ok();
}
} // namespace

void Writer::raw(const void* data, size_t size) {
    if (overflow_ || size > capacity_ - size_) {
        overflow_ = true;
        return;
    }
    if (size) memcpy(buffer_ + size_, data, size);
    size_ += size;
}

void Writer::varint(uint64_t value) {
    uint8_t encoded[10];
    size_t length = 0;
    do {
        encoded[length] = static_cast<uint8_t>(value & 0x7f);
        value >>= 7;
        if (value) encoded[length] |= 0x80;
        ++length;
    } while (value);
    raw(encoded, length);
}

void Writer::tag(uint32_t field, uint8_t wire) { varint((static_cast<uint64_t>(field) << 3) | wire); }

void Writer::uint(uint32_t field, uint32_t value) {
    if (!value) return;
    tag(field, wire_varint);
    varint(value);
}

void Writer::boolean(uint32_t field, bool value) { uint(field, value ? 1 : 0); }

void Writer::string(uint32_t field, const char* value) {
    if (value && value[0]) bytes(field, reinterpret_cast<const uint8_t*>(value), strlen(value));
}

void Writer::bytes(uint32_t field, const uint8_t* data, size_t size) {
    tag(field, wire_length);
    varint(size);
    raw(data, size);
}

void Writer::fixed32(uint32_t field, uint32_t value) {
    tag(field, wire_fixed32);
    const uint8_t encoded[4] = {static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8),
                                static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 24)};
    raw(encoded, sizeof(encoded));
}

void Writer::float32(uint32_t field, float value) {
    if (value == 0.0f) return;
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    fixed32(field, bits);
}

bool Reader::varint(uint64_t& value) {
    value = 0;
    for (unsigned shift = 0; shift < 70; shift += 7) {
        if (data_ == end_) return false;
        const uint8_t byte = *data_++;
        if (shift == 63 && byte > 1) return false;
        value |= static_cast<uint64_t>(byte & 0x7f) << shift;
        if (!(byte & 0x80)) return true;
    }
    return false;
}

bool Reader::next(Field& field) {
    if (error_ || data_ == end_) return false;
    uint64_t key = 0;
    if (!varint(key) || (key >> 3) == 0 || (key >> 3) > 0x1fffffff) {
        error_ = true;
        return false;
    }
    field = {};
    field.number = static_cast<uint32_t>(key >> 3);
    field.wire = static_cast<uint8_t>(key & 7);
    switch (field.wire) {
    case wire_varint:
        if (!varint(field.value)) error_ = true;
        break;
    case wire_fixed64:
    case wire_fixed32: {
        const size_t width = field.wire == wire_fixed32 ? 4 : 8;
        if (static_cast<size_t>(end_ - data_) < width) {
            error_ = true;
            break;
        }
        for (size_t i = 0; i < width; ++i) field.value |= static_cast<uint64_t>(data_[i]) << (8 * i);
        data_ += width;
        break;
    }
    case wire_length: {
        uint64_t length = 0;
        if (!varint(length) || length > static_cast<uint64_t>(end_ - data_)) {
            error_ = true;
            break;
        }
        field.data = data_;
        field.size = static_cast<size_t>(length);
        data_ += field.size;
        break;
    }
    default:
        error_ = true;
    }
    return !error_;
}

bool decode_hello(const uint8_t* data, size_t size, Hello& out) {
    out = {};
    Reader reader(data, size);
    Field field;
    while (reader.next(field)) {
        if (field.wire != wire_varint) continue;
        if (field.number == 2) out.major = static_cast<uint32_t>(field.value);
        else if (field.number == 3) out.minor = static_cast<uint32_t>(field.value);
        else if (field.number == 4) out.outgoing_connection_target = field.value != 0;
    }
    return !reader.error();
}

bool decode_voice_subscription(const uint8_t* data, size_t size, VoiceSubscription& out) {
    out = {};
    Reader reader(data, size);
    Field field;
    while (reader.next(field)) {
        if (field.wire != wire_varint) continue;
        if (field.number == 1) out.subscribe = field.value != 0;
        else if (field.number == 2) out.flags = static_cast<uint32_t>(field.value);
    }
    return !reader.error();
}

bool decode_voice_response(const uint8_t* data, size_t size, VoiceResponse& out) {
    out = {};
    Reader reader(data, size);
    Field field;
    while (reader.next(field)) {
        if (field.wire != wire_varint) continue;
        if (field.number == 1) out.port = static_cast<uint32_t>(field.value);
        else if (field.number == 2) out.error = field.value != 0;
    }
    return !reader.error();
}

bool decode_media_player_command(const uint8_t* data, size_t size, MediaPlayerCommand& out) {
    MediaPlayerCommand result;
    bool has_key = false;
    bool command_field = false, volume_field = false, url_field = false, announcement_field = false;
    Reader reader(data, size);
    Field field;
    while (reader.next(field)) {
        switch (field.number) {
        case 1:
            if (field.wire != wire_fixed32) return false;
            result.key = static_cast<uint32_t>(field.value);
            has_key = true;
            break;
        case 2:
        case 4:
        case 6:
        case 8:
        case 9:
            if (field.wire != wire_varint || field.value > 1) return false;
            if (field.number == 2) result.has_command = field.value;
            else if (field.number == 4) result.has_volume = field.value;
            else if (field.number == 6) result.has_media_url = field.value;
            else if (field.number == 8) result.has_announcement = field.value;
            else {
                result.announcement = field.value;
                announcement_field = true;
            }
            break;
        case 3:
            if (field.wire != wire_varint || field.value > 13) return false;
            result.command = static_cast<uint32_t>(field.value);
            command_field = true;
            break;
        case 5: {
            if (field.wire != wire_fixed32) return false;
            const uint32_t bits = static_cast<uint32_t>(field.value);
            memcpy(&result.volume, &bits, sizeof(bits));
            if (!isfinite(result.volume) || result.volume < 0 || result.volume > 1) return false;
            volume_field = true;
            break;
        }
        case 7:
            if (field.wire != wire_length || field.size >= sizeof(result.media_url) ||
                memchr(field.data, '\0', field.size)) return false;
            memcpy(result.media_url, field.data, field.size);
            result.media_url[field.size] = '\0';
            url_field = true;
            break;
        case 10:
            if (field.wire != wire_varint || field.value != 0) return false;
            break;
        default:
            break;
        }
    }
    if (reader.error() || !has_key ||
        (!result.has_command && !result.has_volume && !result.has_media_url) ||
        (command_field && !result.has_command) || (volume_field && !result.has_volume) ||
        (url_field && !result.has_media_url) || (announcement_field && !result.has_announcement) ||
        (result.has_media_url && !result.media_url[0])) return false;
    out = result;
    return true;
}

bool decode_announcement(const uint8_t* data, size_t size, Announcement& out) {
    Reader reader(data, size);
    Field field;
    while (reader.next(field)) {
        if (field.number >= 1 && field.number <= 3) {
            if (field.wire != wire_length || memchr(field.data, '\0', field.size)) return false;
            const size_t capacity = field.number == 2 ? sizeof(out.text) : sizeof(out.media_id);
            if (field.size >= capacity) return false;
        } else if (field.number == 4 && field.wire != wire_varint) return false;
    }
    if (reader.error()) return false;
    out.media_id[0] = out.text[0] = out.preannounce_media_id[0] = '\0';
    out.start_conversation = false;
    Reader fields(data, size);
    while (fields.next(field)) {
        if (field.number >= 1 && field.number <= 3) {
            char* destination = field.number == 1 ? out.media_id :
                field.number == 2 ? out.text : out.preannounce_media_id;
            memcpy(destination, field.data, field.size);
            destination[field.size] = '\0';
        } else if (field.number == 4) {
            out.start_conversation = field.value != 0;
        }
    }
    return true;
}

bool decode_voice_event(const uint8_t* data, size_t size, uint32_t& type, EventDataVisitor visit,
                        void* context) {
    type = EventError;
    // Event data may precede the type on the wire, so validate everything first.
    Reader reader(data, size);
    Field field;
    while (reader.next(field)) {
        if (field.number == 1 && field.wire == wire_varint) type = static_cast<uint32_t>(field.value);
        else if (field.number == 2 && field.wire == wire_length) {
            Reader pair(field.data, field.size);
            Field item;
            while (pair.next(item)) {}
            if (pair.error()) return false;
        }
    }
    if (reader.error()) return false;
    Reader pairs(data, size);
    while (pairs.next(field)) {
        if (field.number != 2 || field.wire != wire_length) continue;
        Reader pair(field.data, field.size);
        Field item;
        const char* name = "";
        const char* value = "";
        size_t name_size = 0, value_size = 0;
        while (pair.next(item)) {
            if (item.wire != wire_length) continue;
            if (item.number == 1) {
                name = reinterpret_cast<const char*>(item.data);
                name_size = item.size;
            } else if (item.number == 2) {
                value = reinterpret_cast<const char*>(item.data);
                value_size = item.size;
            }
        }
        if (visit) visit(context, name, name_size, value, value_size);
    }
    return true;
}

bool encode_hello_response(uint8_t* out, size_t capacity, size_t& size, const char* server_info,
                           const char* name, bool outgoing_connection_supported) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.uint(1, api_version_major);
        w.uint(2, api_version_minor);
        w.string(3, server_info);
        w.string(4, name);
        w.boolean(27, outgoing_connection_supported);
    });
}

bool encode_device_info(uint8_t* out, size_t capacity, size_t& size, const DeviceInfo& info,
                        uint32_t voice_feature_flags) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.string(2, info.name);
        w.string(3, info.mac_address);
        w.string(4, info.version);
        w.string(5, info.compilation_time);
        w.string(6, info.model);
        w.uint(10, info.webserver_port);
        w.string(12, info.manufacturer);
        w.string(13, info.friendly_name);
        w.uint(17, voice_feature_flags);
        w.boolean(19, true);
        w.boolean(26, info.encryption_provisionable);
    });
}

bool decode_encryption_set_key_request(const uint8_t* data, size_t size, char (&key)[45]) {
    memset(key, 0, sizeof(key));
    Reader reader(data, size);
    Field field;
    bool key_seen = false;
    while (reader.next(field)) {
        if (field.number != 1) continue;
        if (key_seen || field.wire != wire_length || field.size >= sizeof(key) ||
            (field.size && memchr(field.data, '\0', field.size)))
            return false;
        if (field.size) memcpy(key, field.data, field.size);
        key_seen = true;
    }
    return !reader.error();
}

bool encode_encryption_set_key_response(uint8_t* out, size_t capacity, size_t& size, bool success) {
    return encode(out, capacity, size, [&](Writer& w) { w.boolean(1, success); });
}

bool encode_sensor_info(uint8_t* out, size_t capacity, size_t& size, const SensorInfo& info) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.string(1, info.object_id);
        w.fixed32(2, info.key);
        w.string(3, info.name);
        w.string(6, info.unit);
        w.uint(7, info.accuracy_decimals);
        w.string(9, info.device_class);
        w.uint(10, info.state_class);
        w.boolean(12, info.disabled_by_default);
        w.uint(13, info.entity_category);
    });
}

bool encode_sensor_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, float value, bool missing) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.fixed32(1, key);
        if (!missing) w.float32(2, value);
        w.boolean(3, missing);
    });
}

bool encode_text_sensor_info(uint8_t* out, size_t capacity, size_t& size, const TextSensorInfo& info) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.string(1, info.object_id);
        w.fixed32(2, info.key);
        w.string(3, info.name);
        w.string(5, info.icon);
        w.boolean(6, info.disabled_by_default);
        w.uint(7, info.entity_category);
        w.string(8, info.device_class);
    });
}

bool encode_text_sensor_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key,
                              const char* state, bool missing) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.fixed32(1, key);
        if (!missing) w.string(2, state);
        w.boolean(3, missing);
    });
}

namespace {
void entity_header(Writer& w, const EntityInfo& info) {
    w.string(1, info.object_id);
    w.fixed32(2, info.key);
    w.string(3, info.name);
    w.string(5, info.icon);
}
} // namespace

bool encode_binary_sensor_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.string(1, info.object_id);
        w.fixed32(2, info.key);
        w.string(3, info.name);
        w.string(5, info.device_class);
        w.string(8, info.icon);
        w.uint(9, info.entity_category);
    });
}

bool encode_binary_sensor_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, bool state,
                                bool missing) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.fixed32(1, key);
        if (!missing) w.boolean(2, state);
        w.boolean(3, missing);
    });
}

bool encode_switch_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info) {
    return encode(out, capacity, size, [&](Writer& w) {
        entity_header(w, info);
        w.uint(8, info.entity_category);
        w.string(9, info.device_class);
    });
}

bool encode_switch_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, bool state) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.fixed32(1, key);
        w.boolean(2, state);
    });
}

bool encode_button_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info) {
    return encode(out, capacity, size, [&](Writer& w) {
        entity_header(w, info);
        w.uint(7, info.entity_category);
        w.string(8, info.device_class);
    });
}

bool encode_select_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info,
                        const char* const* options, size_t option_count) {
    return encode(out, capacity, size, [&](Writer& w) {
        entity_header(w, info);
        for (size_t i = 0; i < option_count; ++i)
            w.bytes(6, reinterpret_cast<const uint8_t*>(options[i]), strlen(options[i]));
        w.uint(8, info.entity_category);
    });
}

bool encode_select_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, const char* option) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.fixed32(1, key);
        w.string(2, option);
        w.boolean(3, !option || !option[0]);
    });
}

bool decode_entity_command(const uint8_t* data, size_t size, EntityCommand& out) {
    out = {};
    bool has_key = false;
    Reader reader(data, size);
    Field field;
    while (reader.next(field)) {
        if (field.number == 1 && field.wire == wire_fixed32) {
            out.key = static_cast<uint32_t>(field.value);
            has_key = true;
        } else if (field.number == 2 && field.wire == wire_varint) {
            out.state = field.value != 0;
        } else if (field.number == 2 && field.wire == wire_length) {
            if (field.size >= sizeof(out.option)) return false;
            memcpy(out.option, field.data, field.size);
            out.option[field.size] = '\0';
        }
    }
    return !reader.error() && has_key;
}

bool decode_home_assistant_state(const uint8_t* data, size_t size, HomeAssistantState& out) {
    out = {};
    Reader reader(data, size);
    Field field;
    while (reader.next(field)) {
        if (field.wire != wire_length) continue;
        const char* text = reinterpret_cast<const char*>(field.data);
        if (field.number == 1) { out.entity = text; out.entity_size = field.size; }
        else if (field.number == 2) { out.state = text; out.state_size = field.size; }
        else if (field.number == 3) { out.attribute = text; out.attribute_size = field.size; }
    }
    return !reader.error() && out.entity_size;
}

bool encode_state_subscription(uint8_t* out, size_t capacity, size_t& size, const char* entity,
                               const char* attribute) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.string(1, entity);
        w.string(2, attribute);
    });
}

bool encode_media_player_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info) {
    uint8_t default_format[16];
    size_t default_size = 0;
    if (!encode(default_format, sizeof(default_format), default_size, [](Writer& w) {
            w.string(1, "mp3");
        }))
        return false;
    uint8_t format[16];
    size_t format_size = 0;
    if (!encode(format, sizeof(format), format_size, [](Writer& w) {
            w.string(1, "mp3");
            w.uint(4, media_format_purpose_announcement);
        }))
        return false;
    return encode(out, capacity, size, [&](Writer& w) {
        w.string(1, info.object_id);
        w.fixed32(2, info.key);
        w.string(3, info.name);
        w.bytes(9, default_format, default_size);
        w.bytes(9, format, format_size);
        w.uint(11, media_player_feature_volume_set | media_player_feature_play_media |
                       media_player_feature_stop | media_player_feature_browse_media |
                       media_player_feature_announce);
    });
}

bool encode_action_request(uint8_t* out, size_t capacity, size_t& size, const char* action,
                           const ActionField* fields, size_t count, bool is_event) {
    bool entries_fit = true;
    const bool fits = encode(out, capacity, size, [&](Writer& w) {
        w.string(1, action);
        for (size_t i = 0; i < count && entries_fit; ++i) {
            uint8_t entry[160];
            size_t entry_size = 0;
            entries_fit = encode(entry, sizeof(entry), entry_size, [&](Writer& e) {
                e.string(1, fields[i].key);
                e.string(2, fields[i].value);
            });
            w.bytes(fields[i].parsed ? 3 : 2, entry, entry_size);
        }
        w.boolean(5, is_event);
    });
    return fits && entries_fit;
}

bool encode_event_info(uint8_t* out, size_t capacity, size_t& size, const EntityInfo& info,
                       const char* const* types, size_t count) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.string(1, info.object_id);
        w.fixed32(2, info.key);
        w.string(3, info.name);
        w.string(5, info.icon);
        w.uint(7, info.entity_category);
        w.string(8, info.device_class);
        for (size_t i = 0; i < count; ++i) w.string(9, types[i]);
    });
}

bool encode_event_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, const char* type) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.fixed32(1, key);
        w.string(2, type);
    });
}

bool encode_media_player_state(uint8_t* out, size_t capacity, size_t& size, uint32_t key, uint32_t state,
                               float volume) {
    return encode(out, capacity, size, [&](Writer& w) {
        w.fixed32(1, key);
        w.uint(2, state);
        w.float32(3, volume);
    });
}

bool encode_voice_start(uint8_t* out, size_t capacity, size_t& size, const char* conversation_id) {
    uint8_t settings[8];
    size_t settings_size = 0;
    if (!encode(settings, sizeof(settings), settings_size, [](Writer& w) { w.float32(3, 1.0f); }))
        return false;
    return encode(out, capacity, size, [&](Writer& w) {
        w.boolean(1, true);
        w.string(2, conversation_id);
        // flags (3) stay 0: local detection already happened, so HA starts at speech-to-text.
        w.bytes(4, settings, settings_size);
    });
}

bool encode_voice_stop(uint8_t* out, size_t capacity, size_t& size) {
    (void)out;
    (void)capacity;
    size = 0; // start=false is the proto3 default.
    return true;
}

bool encode_voice_audio(uint8_t* out, size_t capacity, size_t& size, const uint8_t* pcm, size_t pcm_size,
                        bool end) {
    return encode(out, capacity, size, [&](Writer& w) {
        if (pcm_size) w.bytes(1, pcm, pcm_size);
        w.boolean(2, end);
    });
}

bool encode_announce_finished(uint8_t* out, size_t capacity, size_t& size, bool success) {
    return encode(out, capacity, size, [&](Writer& w) { w.boolean(1, success); });
}

bool decode_key(const char* text, uint8_t (&key)[32]) {
    // 32 bytes encode to 43 symbols plus one '=' pad; the final symbol carries 2 zero bits.
    if (!text || strlen(text) != 44 || text[43] != '=') return false;
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        return c == '+' ? 62 : c == '/' ? 63 : -1;
    };
    uint8_t out[32]{};
    uint32_t bits = 0;
    int count = 0;
    size_t size = 0;
    bool valid = true;
    for (int i = 0; i < 43; ++i) {
        const int v = value(text[i]);
        if (v < 0) {
            valid = false;
            break;
        }
        bits = (bits << 6) | uint32_t(v);
        count += 6;
        if (count >= 8) {
            count -= 8;
            out[size++] = uint8_t(bits >> count);
        }
    }
    valid = valid && size == sizeof(out) && (bits & ((1u << count) - 1)) == 0;
    if (valid) memcpy(key, out, sizeof(out));
    volatile uint8_t* clear = out;
    for (size_t i = 0; i < sizeof(out); ++i) clear[i] = 0;
    return valid;
}

} // namespace ha_native_proto
#endif
