#!/bin/bash
# =============================================================================
# MCP storage browser parity guard
# =============================================================================
# Guard Storage registration and the MCP browser helpers. The portal uses the
# shared file manager and streams downloads; MCP Base64 reads remain bounded.

set -e
cd "$(dirname "$0")/.."

HELPER="src/app/storage_browser.cpp"
HELPER_HEADER="src/app/storage_browser.h"
PORTAL="src/app/components/storage_component.cpp"
FILE_PORTAL="src/app/web_portal_file_manager.cpp"
FILE_SERVICE="src/app/file_manager.cpp"
STREAM="src/app/web_portal_utils.cpp"
ROUTES="src/app/web_portal_routes.cpp"
MCP="src/app/mcp_tools_config.cpp"
DISPATCHER="src/app/web_mcp.cpp"

require() {
    if ! grep -Fq "$2" "$1"; then
        echo "FAIL: expected '$2' in $1" >&2
        exit 1
    fi
}

require "$HELPER_HEADER" "STORAGE_BROWSER_LIST_MAX_ENTRIES = 128"
require "$HELPER_HEADER" "STORAGE_BROWSER_PATH_MAX_LEN = 192"
require "$HELPER" "storage_browser_path_is_safe"
require "$HELPER" "storage_browser_status_to_json"
require "$HELPER" "storage_browser_list"
require "$PORTAL" "storage_browser_status_to_json"
require "$PORTAL" '{"status", HTTP_GET'
require "$ROUTES" "web_portal_file_manager_register_routes(server)"
require "$FILE_SERVICE" '"storage", "/"'
require "$FILE_PORTAL" 'kFileRoutePrefix = "/api/files/"'
require "$FILE_PORTAL" "storage_browser_file_content_type"
require "$FILE_PORTAL" "sendFileThrottled"
require "$FILE_PORTAL" "HTTP_DELETE, handle_mutation"
require "$STREAM" "HTTP_STREAM_CHUNK_SIZE"
require "$MCP" "\"get_storage_status\""
require "$MCP" "\"list_storage\""
require "$MCP" "\"read_storage_file\""
require "$MCP" "MCP_STORAGE_FILE_MAX_BYTES = 64 * 1024"
require "$MCP" "MCP_STORAGE_FILE_RESULT_CAPACITY = 96 * 1024"
require "$MCP" "storage_browser_path_is_safe"
require "$MCP" "storage_browser_list"
require "$MCP" "base64::encode"
require "$MCP" '{ "named-colors",    "/config/named_colors.json",    named_colors_save_raw,    4096 }'
require "$MCP" 'named_colors_load(document)'
require "$MCP" 'return named_colors_validate(cfg)'
require "$DISPATCHER" "tool->result_json_capacity"

echo "PASS: portal Storage registration, shared streaming, and bounded MCP storage reads."