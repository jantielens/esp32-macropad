#include "external_data.h"

#if HAS_EXTERNAL_DATA && HAS_DISPLAY && HAS_PSRAM

#include "binding_value.h"
#include "list_source.h"
#include "ota_activity.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

namespace {

bool valid_order_value(JsonVariantConst value, bool integer) {
    if (integer) return value.is<int64_t>();
    if (!value.is<const char*>()) return false;
    const JsonString text = value.as<JsonString>();
    return text.c_str() && !memchr(text.c_str(), '\0', text.size());
}

bool add_value(JsonObject output, const ListSourceField& field, JsonVariantConst value) {
    if (value.isNull()) return field.optional;
    if (field.external_integer) {
        if (!value.is<int64_t>()) return false;
        if (!strcmp(field.name, "id")) {
            char text[21];
            const int length = snprintf(text, sizeof(text), "%" PRId64, value.as<int64_t>());
            if (length < 0 || static_cast<size_t>(length) >= sizeof(text)) return false;
            output[field.name] = JsonString(text, static_cast<size_t>(length), JsonString::Copied);
        } else {
            output[field.name] = value;
        }
        return true;
    }
    if (value.is<const char*>()) {
        const JsonString text = value.as<JsonString>();
        output[field.name] = JsonString(text.c_str(), text.size(), JsonString::Copied);
    } else {
        output[field.name] = value;
    }
    return true;
}

JsonVariantConst mapped_value(JsonVariantConst row, JsonArrayConst arrays[],
                              const ListSourceField& field, uint8_t field_index,
                              size_t index, bool objects) {
    if (objects) {
        if (!row.is<JsonObjectConst>()) return {};
        return binding_value_select_json_value(row, field.external_path);
    }
    return arrays[field_index].isNull() ? JsonVariantConst() : arrays[field_index][index];
}

}

bool external_data_collection_build(const char* name, const char* path, bool objects,
                                    const char* window_path, bool window_from,
                                    size_t offset, size_t limit,
                                    const ListSourceDescriptor* schema,
                                    uint32_t expected_revision,
                                    ListSourceSnapshot** output, const char** error,
                                    const ListSourceField* order_field) {
    if (output) *output = nullptr;
    if (error) *error = nullptr;
    if (!name || !path || !schema || !schema->fields || !schema->field_count ||
        schema->field_count > LIST_SOURCE_MAX_FIELDS || !limit ||
        limit > LIST_SOURCE_MAX_ITEMS || (window_from && !window_path)) {
        if (error) *error = "invalid external collection definition";
        return false;
    }
    if (ota_activity_is_active()) {
        if (error) *error = "external collection deferred during OTA";
        return false;
    }

    uint32_t snapshot_revision = 0;
    ExternalDataSnapshot* source =
        external_data_snapshot_acquire(name, &snapshot_revision, error);
    if (!source) return false;
    if (snapshot_revision != expected_revision) {
        external_data_snapshot_release(source);
        if (error) *error = "external source changed before collection mapping";
        return false;
    }

    const JsonVariantConst root = external_data_snapshot_root(source);
    const JsonVariantConst collection = binding_value_select_json_value(root, path);
    JsonArrayConst rows;
    JsonArrayConst arrays[LIST_SOURCE_MAX_FIELDS] = {};
    size_t row_count = 0;
    bool valid = true;
    const char* failure = nullptr;

    if (objects) {
        if (!collection.is<JsonArrayConst>()) {
            valid = false;
            failure = "external object collection path is not an array";
        } else {
            rows = collection.as<JsonArrayConst>();
            row_count = rows.size();
        }
    } else if (!collection.is<JsonObjectConst>()) {
        valid = false;
        failure = "external parallel collection path is not an object";
    } else {
        const JsonObjectConst object = collection.as<JsonObjectConst>();
        bool have_length = false;
        for (uint8_t index = 0; index < schema->field_count && valid; ++index) {
            const ListSourceField& field = schema->fields[index];
            const JsonVariantConst value = binding_value_select_json_value(
                object, field.external_path ? field.external_path : "");
            if (value.isNull() && field.optional) continue;
            if (!value.is<JsonArrayConst>()) {
                valid = false;
                failure = "external parallel field is missing or is not an array";
                break;
            }
            arrays[index] = value.as<JsonArrayConst>();
            if (!have_length) {
                row_count = arrays[index].size();
                have_length = true;
            } else if (arrays[index].size() != row_count) {
                valid = false;
                failure = "external parallel arrays have unequal lengths";
            }
        }
        if (valid && !have_length) {
            valid = false;
            failure = "external parallel collection has no arrays";
        }
    }

    if (valid && window_from) {
        const JsonVariantConst anchor = binding_value_select_json_value(root, window_path);
        if (!order_field) order_field = list_source_field(schema, "id");
        size_t order_index = schema->field_count;
        for (size_t i = 0; i < schema->field_count; ++i)
            if (&schema->fields[i] == order_field) order_index = i;
        if (!order_field || order_index == schema->field_count || order_field->optional ||
            (!order_field->external_integer && order_field->type != ListSourceFieldType::String)) {
            valid = false;
            failure = "invalid external rolling window ordering field";
        } else if (!valid_order_value(anchor, order_field->external_integer)) {
            valid = false;
            failure = "external rolling window anchor is invalid";
        } else {
            size_t first = row_count;
            for (size_t index = 0; index < row_count; ++index) {
                const JsonVariantConst row = objects ? rows[index] : JsonVariantConst();
                const JsonVariantConst order =
                    mapped_value(row, arrays, *order_field, static_cast<uint8_t>(order_index),
                                 index, objects);
                if (!valid_order_value(order, order_field->external_integer)) {
                    valid = false;
                    failure = "external rolling window ordering value is invalid";
                    break;
                }
                if (order_field->external_integer
                        ? order.as<int64_t>() >= anchor.as<int64_t>()
                        : strcmp(order.as<const char*>(), anchor.as<const char*>()) >= 0) {
                    first = index;
                    break;
                }
            }
            offset = first;
        }
    }

    size_t count = 0;
    if (valid) {
        if (offset > row_count) {
            valid = false;
            failure = "external collection window starts beyond available data";
        } else {
            count = row_count - offset;
            if (count > limit) count = limit;
        }
    }

    ListSourceSnapshot* snapshot = valid ? ListSourceSnapshot::create(schema) : nullptr;
    if (valid && !snapshot) {
        valid = false;
        failure = "external collection snapshot allocation failed";
    }
    BoundedPsramJsonAllocator item_allocator(8192);
    JsonDocument item_document(&item_allocator);
    for (size_t index = offset; index < offset + count && valid; ++index) {
        item_document.clear();
        JsonObject item = item_document.to<JsonObject>();
        const JsonVariantConst row = objects ? rows[index] : JsonVariantConst();
        for (uint8_t field_index = 0; field_index < schema->field_count; ++field_index) {
            const ListSourceField& field = schema->fields[field_index];
            const JsonVariantConst value =
                mapped_value(row, arrays, field, field_index, index, objects);
            if (!add_value(item, field, value)) {
                valid = false;
                failure = value.isNull()
                    ? "external collection required field is missing or null"
                    : field.external_integer
                    ? "external collection integer field has the wrong type or range"
                    : "external collection field could not be copied";
                break;
            }
        }
        if (!valid) break;
        if (item_document.overflowed()) {
            valid = false;
            failure = "external collection item allocation failed";
            break;
        }
        if (const char* append_error = snapshot->append(item)) {
            valid = false;
            failure = append_error;
            break;
        }
    }
    if (valid) {
        if (const char* seal_error = snapshot->seal()) {
            valid = false;
            failure = seal_error;
        }
    }
    external_data_snapshot_release(source);
    if (valid && ota_activity_is_active()) {
        valid = false;
        failure = "external collection deferred during OTA";
    }

    uint32_t current_revision = 0;
    const ExternalDataCollectionState current_state =
        external_data_collection_state(name, &current_revision, nullptr);
    if (valid && (current_state != ExternalDataCollectionState::Ready ||
                  current_revision != expected_revision)) {
        valid = false;
        failure = "external source changed while mapping collection";
    }
    if (!valid) {
        if (snapshot) snapshot->release();
        if (error) *error = failure ? failure : "external collection build failed";
        return false;
    }
    if (output) *output = snapshot;
    else snapshot->release();
    return true;
}

#endif
