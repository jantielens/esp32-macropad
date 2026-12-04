#pragma once

#include "external_data_config.h"

#if HAS_EXTERNAL_DATA
#include <ArduinoJson.h>
#include <stddef.h>
struct ExternalDataSnapshot;
struct ListSourceDescriptor;
struct ListSourceField;
class ListSourceSnapshot;
enum class ExternalDataCollectionState : uint8_t { Loading, Ready, Error };

bool external_data_parse_config(JsonVariantConst input, ExternalDataConfig& candidate);
bool external_data_config_valid(const ExternalDataConfig& config);
#if HAS_MCP
bool external_data_parse_update(JsonObjectConst input, ExternalDataSourceUpdate& update);
bool external_data_apply_update(ExternalDataConfig& config, const ExternalDataSourceUpdate& update);
enum ExternalDataInspectResult {
    EXTERNAL_DATA_INSPECT_OK,
    EXTERNAL_DATA_INSPECT_BUSY,
    EXTERNAL_DATA_INSPECT_UNAVAILABLE,
    EXTERNAL_DATA_INSPECT_NOT_FOUND,
    EXTERNAL_DATA_INSPECT_BAD_PATH,
};
ExternalDataInspectResult external_data_inspect(const char* name, const char* path,
                                               size_t offset, JsonObject result);
#endif
void external_data_init(const ExternalDataConfig& config);
void external_data_configure(const ExternalDataConfig& config);
bool external_data_get_value(const char* name, const char* path, char* out, size_t out_len);
bool external_data_get_stat(const char* name, const char* key, char* out, size_t out_len);
#if HAS_DISPLAY && HAS_PSRAM
ExternalDataCollectionState external_data_collection_state(const char* name,
                                                            uint32_t* revision,
                                                            const char** error);
ExternalDataSnapshot* external_data_snapshot_acquire(const char* name, uint32_t* revision,
                                                     const char** error);
JsonVariantConst external_data_snapshot_root(const ExternalDataSnapshot* snapshot);
void external_data_snapshot_release(ExternalDataSnapshot* snapshot);
bool external_data_collection_build(const char* name, const char* path, bool objects,
                                    const char* window_path, bool window_from,
                                    size_t offset, size_t limit,
                                    const ListSourceDescriptor* schema,
                                    uint32_t expected_revision,
                                    ListSourceSnapshot** output, const char** error,
                                    const ListSourceField* order_field = nullptr);
#endif
void external_data_write_status(JsonArray output, const ExternalDataConfig& config,
                                bool include_url = true);
#endif
