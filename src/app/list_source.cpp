#include "list_source.h"

#if HAS_DISPLAY && HAS_PSRAM

#include "binding_template.h"
#include "log_manager.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <new>
#include <string.h>

void list_source_emit_metadata(JsonArray output) {
    const auto emit_fields = [](auto&& self, JsonArray fields,
                                const ListSourceField* descriptors, uint8_t count) -> void {
        for (uint8_t index = 0; index < count; ++index) {
            const ListSourceField& field = descriptors[index];
            JsonObject item = fields.add<JsonObject>();
            item["name"] = field.name;
            item["description"] = field.description;
            item["type"] = field.type == ListSourceFieldType::Number ? "number" :
                           field.type == ListSourceFieldType::Boolean ? "boolean" :
                           field.type == ListSourceFieldType::Scalar ? "scalar" :
                           field.type == ListSourceFieldType::Collection ? "collection" : "string";
            item["optional"] = field.optional;
            if (field.type == ListSourceFieldType::Collection) {
                self(self, item["items"].to<JsonArray>(), field.item_fields, field.item_field_count);
            }
        }
    };
    for (uint8_t index = 0; index < list_source_count(); ++index) {
        const ListSourceDescriptor* source = list_source_at(index);
        JsonObject entry = output.add<JsonObject>();
        entry["token"] = source->token;
        entry["title"] = source->title;
        emit_fields(emit_fields, entry["fields"].to<JsonArray>(), source->fields, source->field_count);
    }
}

namespace {

const ListSourceDescriptor* sources[LIST_SOURCE_MAX_SOURCES] = {};
uint8_t source_count = 0;

bool valid_utf8(const char* text, size_t length, bool reject_controls) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(text);
    for (size_t i = 0; i < length;) {
        const unsigned char c = bytes[i++];
        if (c < 0x80) {
            if (!c || (reject_controls && (c < 0x20 || c == 0x7f))) return false;
            continue;
        }
        unsigned remaining;
        uint32_t codepoint;
        uint32_t minimum;
        if (c >= 0xc2 && c <= 0xdf) {
            remaining = 1; codepoint = c & 0x1f; minimum = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            remaining = 2; codepoint = c & 0x0f; minimum = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            remaining = 3; codepoint = c & 0x07; minimum = 0x10000;
        } else {
            return false;
        }
        if (remaining > length - i) return false;
        while (remaining--) {
            const unsigned char next = bytes[i++];
            if ((next & 0xc0) != 0x80) return false;
            codepoint = (codepoint << 6) | (next & 0x3f);
        }
        if (codepoint < minimum || codepoint > 0x10ffff ||
            (codepoint >= 0xd800 && codepoint <= 0xdfff) ||
            (reject_controls && codepoint >= 0x80 && codepoint <= 0x9f)) return false;
    }
    return true;
}

bool valid_field(JsonString name) {
    if (!name.c_str() || !name.size() || name.size() > LIST_SOURCE_MAX_FIELD_BYTES) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name.c_str()[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

const ListSourceField* find_field(const ListSourceField* fields, uint8_t count, const char* name) {
    if (!fields || !name) return nullptr;
    for (uint8_t i = 0; i < count; ++i)
        if (!strcmp(fields[i].name, name)) return &fields[i];
    return nullptr;
}

bool valid_descriptors(const ListSourceField* fields, uint8_t count, size_t depth) {
    if (!fields || !count || count > LIST_SOURCE_MAX_FIELDS || depth > LIST_SOURCE_MAX_NESTING) return false;
    bool has_id = false;
    for (uint8_t i = 0; i < count; ++i) {
        const ListSourceField& field = fields[i];
        if (!field.name || !valid_field(JsonString(field.name)) ||
            !field.description || !field.description[0]) return false;
        for (uint8_t j = 0; j < i; ++j)
            if (!strcmp(fields[j].name, field.name)) return false;
        if (!strcmp(field.name, "id")) {
            if (field.type != ListSourceFieldType::String || field.optional) return false;
            has_id = true;
        }
        if (field.type == ListSourceFieldType::Collection) {
            if (!valid_descriptors(field.item_fields, field.item_field_count, depth + 1)) return false;
        } else if (field.item_fields || field.item_field_count) {
            return false;
        }
    }
    return has_id;
}

const char* validate_item(JsonObjectConst item, const ListSourceField* fields,
                          uint8_t field_count, size_t depth, size_t& aggregate_items) {
    if (item.isNull() || item.size() > LIST_SOURCE_MAX_FIELDS) return "invalid item field count";
    JsonVariantConst id_value = item["id"];
    if (!id_value.is<const char*>()) return "item id must be a string";
    JsonString id = id_value.as<JsonString>();
    if (!id.size() || id.size() > LIST_SOURCE_MAX_ID_BYTES ||
        !valid_utf8(id.c_str(), id.size(), true)) return "invalid item id";

    if (depth > LIST_SOURCE_MAX_NESTING) return "collection nesting limit exceeded";
    if (++aggregate_items > LIST_SOURCE_MAX_AGGREGATE_ITEMS) return "too many aggregate items";
    for (JsonPairConst pair : item) {
        if (!valid_field(pair.key())) return "invalid item field name";
        const ListSourceField* descriptor = find_field(fields, field_count, pair.key().c_str());
        if (fields && !descriptor) return "unknown item field";
        JsonVariantConst value = pair.value();
        if (value.isNull()) return "item fields cannot be null";
        if (!descriptor) {
            if (value.is<bool>()) continue;
            if (value.is<const char*>()) {
                JsonString text = value.as<JsonString>();
                if (text.size() > LIST_SOURCE_MAX_TEXT_BYTES ||
                    !valid_utf8(text.c_str(), text.size(), false)) return "invalid item text";
            } else if (!value.is<double>() || !isfinite(value.as<double>())) {
                return "item fields must be finite scalars";
            }
            continue;
        }
        switch (descriptor->type) {
            case ListSourceFieldType::String: {
                if (!value.is<const char*>()) return "item field has the wrong type";
                JsonString text = value.as<JsonString>();
                if (text.size() > LIST_SOURCE_MAX_TEXT_BYTES ||
                    !valid_utf8(text.c_str(), text.size(), false)) return "invalid item text";
                break;
            }
            case ListSourceFieldType::Number:
                if (!value.is<double>() || !isfinite(value.as<double>()))
                    return "item field has the wrong type";
                break;
            case ListSourceFieldType::Boolean:
                if (!value.is<bool>()) return "item field has the wrong type";
                break;
            case ListSourceFieldType::Scalar:
                if (value.is<const char*>()) {
                    JsonString text = value.as<JsonString>();
                    if (text.size() > LIST_SOURCE_MAX_TEXT_BYTES ||
                        !valid_utf8(text.c_str(), text.size(), false)) return "invalid item text";
                } else if (!value.is<bool>() &&
                           (!value.is<double>() || !isfinite(value.as<double>()))) {
                    return "item fields must be finite scalars";
                }
                break;
            case ListSourceFieldType::Collection: {
                if (!value.is<JsonArrayConst>()) return "item field has the wrong type";
                JsonArrayConst children = value.as<JsonArrayConst>();
                if (children.size() > LIST_SOURCE_MAX_ITEMS) return "too many nested items";
                for (size_t child_index = 0; child_index < children.size(); ++child_index) {
                    JsonVariantConst child = children[child_index];
                    if (!child.is<JsonObjectConst>()) return "nested items must be objects";
                    JsonObjectConst child_object = child.as<JsonObjectConst>();
                    if (const char* error = validate_item(child_object,
                            descriptor->item_fields, descriptor->item_field_count,
                            depth + 1, aggregate_items)) return error;
                    const JsonString child_id = child_object["id"].as<JsonString>();
                    for (size_t previous_index = 0; previous_index < child_index; ++previous_index) {
                        const JsonString previous_id =
                            children[previous_index]["id"].as<JsonString>();
                        if (previous_id.size() == child_id.size() &&
                            !memcmp(previous_id.c_str(), child_id.c_str(), child_id.size()))
                            return "duplicate nested item id";
                    }
                }
                break;
            }
        }
    }
    if (fields) {
        for (uint8_t i = 0; i < field_count; ++i) {
            const ListSourceField& field = fields[i];
            if (!field.optional && !item.containsKey(field.name)) return "required item field is missing";
        }
    }
    return nullptr;
}

bool copy_object(JsonObject output, JsonObjectConst input);

bool copy_array(JsonArray output, JsonArrayConst input) {
    for (JsonVariantConst value : input) {
        if (value.is<JsonObjectConst>()) {
            if (!copy_object(output.add<JsonObject>(), value.as<JsonObjectConst>())) return false;
        } else if (value.is<JsonArrayConst>()) {
            if (!copy_array(output.add<JsonArray>(), value.as<JsonArrayConst>())) return false;
        } else if (value.is<const char*>()) {
            JsonString text = value.as<JsonString>();
            output.add(JsonString(text.c_str(), text.size(), JsonString::Copied));
        } else {
            output.add(value);
        }
    }
    return true;
}

bool copy_object(JsonObject output, JsonObjectConst input) {
    for (JsonPairConst pair : input) {
        JsonString key(pair.key().c_str(), pair.key().size(), JsonString::Copied);
        JsonVariantConst value = pair.value();
        if (value.is<JsonObjectConst>()) {
            if (!copy_object(output[key].to<JsonObject>(), value.as<JsonObjectConst>())) return false;
        } else if (value.is<JsonArrayConst>()) {
            if (!copy_array(output[key].to<JsonArray>(), value.as<JsonArrayConst>())) return false;
        } else if (value.is<const char*>()) {
            JsonString text = value.as<JsonString>();
            output[key] = JsonString(text.c_str(), text.size(), JsonString::Copied);
        } else {
            output[key] = value;
        }
    }
    return true;
}

} // namespace

bool list_source_register(const ListSourceDescriptor* source) {
    BindingTokenView token;
    if (!source || !source->token || strlen(source->token) >= BINDING_TEMPLATE_MAX_LEN ||
        !source->title || !source->title[0] ||
        !source->fields || !source->field_count || source->field_count > LIST_SOURCE_MAX_FIELDS ||
        !binding_template_single_token(source->token, &token) ||
        !token.params_len || token.params_len > LIST_SOURCE_MAX_FIELD_BYTES ||
        !valid_field(JsonString(token.params, token.params_len)) ||
        source_count >= LIST_SOURCE_MAX_SOURCES || list_source_find(source->token)) {
        LOGE("ListSource", "Invalid, duplicate, or excess source descriptor");
        return false;
    }
    if (!valid_descriptors(source->fields, source->field_count, 0)) {
        LOGE("ListSource", "Invalid source field descriptors");
        return false;
    }
    sources[source_count++] = source;
    return true;
}

const ListSourceDescriptor* list_source_find(const char* token) {
    if (!token) return nullptr;
    for (uint8_t i = 0; i < source_count; ++i) {
        if (!strcmp(sources[i]->token, token)) return sources[i];
    }
    return nullptr;
}

const ListSourceField* list_source_field(const ListSourceDescriptor* source, const char* name) {
    if (!source || !name) return nullptr;
    return find_field(source->fields, source->field_count, name);
}

const ListSourceField* list_source_find_field(const ListSourceField* fields, uint8_t field_count,
                                              const char* name) {
    return find_field(fields, field_count, name);
}

uint8_t list_source_count() { return source_count; }

const ListSourceDescriptor* list_source_at(uint8_t index) {
    return index < source_count ? sources[index] : nullptr;
}

bool list_source_preview_length(const char* text, size_t length, size_t max_bytes,
                                size_t* preview_length) {
    if (!text || !preview_length || !valid_utf8(text, length, false)) return false;
    size_t result = length < max_bytes ? length : max_bytes;
    if (result < length) {
        while (result && (static_cast<unsigned char>(text[result]) & 0xc0) == 0x80) --result;
    }
    *preview_length = result;
    return true;
}

ListSourceSnapshot::ListSourceSnapshot(const ListSourceDescriptor* source)
    : references_(1), allocator_(LIST_SOURCE_DOCUMENT_BYTES), document_(&allocator_),
      source_(source), error_(nullptr), aggregate_items_(0), sealed_(false) {
    document_.to<JsonArray>();
}

ListSourceSnapshot* ListSourceSnapshot::create(const ListSourceDescriptor* source) {
    void* memory = heap_caps_malloc(sizeof(ListSourceSnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) {
        LOGE("ListSource", "Cannot allocate snapshot in PSRAM");
        return nullptr;
    }
    return new (memory) ListSourceSnapshot(source);
}

void ListSourceSnapshot::retain() {
    references_.fetch_add(1, std::memory_order_relaxed);
}

void ListSourceSnapshot::release() {
    if (references_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        this->~ListSourceSnapshot();
        heap_caps_free(this);
    }
}

const char* ListSourceSnapshot::append(JsonObjectConst item) {
    if (sealed_) return "snapshot is sealed";
    if (error_) return error_;
    if (document_.overflowed()) return error_ = "snapshot allocation failed";
    JsonArray array = document_.as<JsonArray>();
    if (array.size() >= LIST_SOURCE_MAX_ITEMS) return error_ = "too many items";
    size_t aggregate_items = aggregate_items_;
    const char* validation_error = source_ ?
        validate_item(item, source_->fields, source_->field_count, 0, aggregate_items) :
        validate_item(item, nullptr, 0, 0, aggregate_items);
    if (validation_error) return error_ = validation_error;
    const JsonString id = item["id"].as<JsonString>();
    for (JsonObjectConst existing : array) {
        const JsonString existing_id = existing["id"].as<JsonString>();
        if (existing_id.size() == id.size() && !memcmp(existing_id.c_str(), id.c_str(), id.size()))
            return error_ = "duplicate item id";
    }

    JsonObject output = array.add<JsonObject>();
    if (!copy_object(output, item)) return error_ = "snapshot allocation failed";
    if (document_.overflowed()) return error_ = "snapshot allocation failed";
    aggregate_items_ = aggregate_items;
    return nullptr;
}

const char* ListSourceSnapshot::seal() {
    if (error_) return error_;
    if (document_.overflowed()) return error_ = "snapshot allocation failed";
    sealed_ = true;
    return nullptr;
}

JsonArrayConst ListSourceSnapshot::items() const {
    return sealed_ ? document_.as<JsonArrayConst>() : JsonArrayConst();
}

size_t ListSourceSnapshot::peakBytes() const {
    return allocator_.peak;
}

uint32_t ListSourceSnapshot::references() const {
    return references_.load(std::memory_order_acquire);
}

#endif
