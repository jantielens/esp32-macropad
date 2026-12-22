include(FetchContent)
include(GoogleTest)
include(CMakeParseArguments)

add_custom_target(widget_manifest ALL
    COMMAND python3 ${PROJECT_SOURCE_DIR}/tools/widget_manifest.py
        --firmware ${CMAKE_CURRENT_BINARY_DIR}/widget_modules.h
    BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/widget_modules.h
    VERBATIM)

add_test(NAME test_log_manager COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_log_manager.py)
add_test(NAME test_portal_preflight COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_portal_preflight.py)
add_test(NAME test_stopwatch_hal COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_stopwatch_hal.py)
add_test(NAME test_log_manager_serial COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_log_manager_serial.py)
add_test(NAME test_image_fetch_client COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_image_fetch_client.py)
add_test(NAME test_board_feature_overrides COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_board_feature_overrides.py)
add_test(NAME test_remote_log_runtime COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_remote_log_runtime.py)
add_test(NAME test_firmware_size_report COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_firmware_size_report.py)
add_test(NAME test_firmware_history COMMAND python3 ${PROJECT_SOURCE_DIR}/tests/test_firmware_history.py)
add_test(NAME test_config_identifier_guards COMMAND python3
    ${PROJECT_SOURCE_DIR}/tests/test_config_identifier_guards.py --compiler ${CMAKE_CXX_COMPILER})

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.16.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(googletest)

function(add_host_gtest target)
    add_executable(${target} ${ARGN})
    set(sources ${ARGN})
    list(FIND sources "${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp" action_parse_index)
    if(NOT action_parse_index EQUAL -1)
        target_sources(${target} PRIVATE
            ${PROJECT_SOURCE_DIR}/src/app/action_storage.cpp
            ${PROJECT_SOURCE_DIR}/src/app/action_validate.cpp)
    endif()
    list(FIND sources "${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp" expr_index)
    list(FIND sources "${PROJECT_SOURCE_DIR}/src/app/time_service.cpp" time_index)
    if(NOT expr_index EQUAL -1 AND time_index EQUAL -1)
        target_sources(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp)
    endif()
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    target_include_directories(${target} PRIVATE
        ${PROJECT_SOURCE_DIR}/tests
        ${PROJECT_SOURCE_DIR}/src/app
    )
    target_link_libraries(${target} PRIVATE GTest::gtest_main)
    gtest_discover_tests(${target})
endfunction()

set(TEMPLATE_CATALOG_TEST_SOURCES stubs.cpp
    ${PROJECT_SOURCE_DIR}/src/app/template_catalog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/font_store.cpp
    ${PROJECT_SOURCE_DIR}/src/app/list_source.cpp
    ${PROJECT_SOURCE_DIR}/src/app/item_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/item_binding_scheme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ha_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
    ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp)
add_host_gtest(test_template_catalog test_template_catalog.cpp ${TEMPLATE_CATALOG_TEST_SOURCES})
target_include_directories(test_template_catalog BEFORE PRIVATE ${PROJECT_SOURCE_DIR}/tests/list_source_overrides
    "$ENV{HOME}/Arduino/libraries/ArduinoJson/src")
target_compile_definitions(test_template_catalog PRIVATE HAS_FILESYSTEM=1 HAS_EXTERNAL_DATA=1
    HAS_HOME_ASSISTANT=1 TEST_HEAP_CAPS_ALLOCATOR=1
    TEMPLATE_CATALOG_SAMPLE="${PROJECT_SOURCE_DIR}/docs/samples/template-catalog.json"
    TEMPLATE_CALENDAR_STRESS="${PROJECT_SOURCE_DIR}/docs/samples/week-calendar-stress.json")
target_compile_options(test_template_catalog PRIVATE
    -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h")

add_host_gtest(test_template_catalog_service test_template_catalog_service.cpp
    ${PROJECT_SOURCE_DIR}/src/app/web_portal_templates.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widgets/template_config.cpp
    ${TEMPLATE_CATALOG_TEST_SOURCES}
    ${PROJECT_SOURCE_DIR}/src/app/template_catalog_service.cpp
    ${PROJECT_SOURCE_DIR}/src/app/storage.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp)
target_include_directories(test_template_catalog_service BEFORE PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
    ${PROJECT_SOURCE_DIR}/tests/list_source_overrides
    ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides
    "$ENV{HOME}/Arduino/libraries/ArduinoJson/src")
target_compile_definitions(test_template_catalog_service PRIVATE HAS_FILESYSTEM=1 USE_SD_STORAGE=0
    TEST_HEAP_CAPS_ALLOCATOR=1 TEMPLATE_CATALOG_HOST_TEST=1 OTA_ACTIVITY_HOST_TEST=1)
target_compile_options(test_template_catalog_service PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")

add_host_gtest(test_calculator ${PROJECT_SOURCE_DIR}/tests/test_calculator.cpp)
add_host_gtest(test_c6_update_policy ${PROJECT_SOURCE_DIR}/tests/test_c6_update_policy.cpp)

function(add_host_legacy_test target)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEFINITIONS;INCLUDES;LIBRARIES;OPTIONS;PREINCLUDE" ${ARGN})
    add_executable(${target} ${ARG_SOURCES})
    list(FIND ARG_SOURCES "${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp" action_parse_index)
    list(FIND ARG_SOURCES "${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp" action_continuation_index)
    if(NOT action_parse_index EQUAL -1 OR NOT action_continuation_index EQUAL -1)
        target_sources(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src/app/action_storage.cpp)
    endif()
    if(NOT action_parse_index EQUAL -1)
        list(FIND ARG_SOURCES "${PROJECT_SOURCE_DIR}/src/app/action_validate.cpp" action_validate_index)
        if(action_validate_index EQUAL -1)
            target_sources(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src/app/action_validate.cpp)
        endif()
    endif()
    list(FIND ARG_SOURCES "${PROJECT_SOURCE_DIR}/src/app/action_list.cpp" action_list_index)
    list(FIND ARG_SOURCES "${PROJECT_SOURCE_DIR}/src/app/action_dispatch.cpp" action_dispatch_index)
    if(NOT action_list_index EQUAL -1)
        if(action_dispatch_index EQUAL -1)
            target_compile_definitions(${target} PRIVATE ACTION_LIST_HOST_ISOLATED=1)
        else()
            target_sources(${target} PRIVATE
                ${PROJECT_SOURCE_DIR}/src/app/action_run_context.cpp
                ${PROJECT_SOURCE_DIR}/src/app/event_binding.cpp)
        endif()
    endif()
    list(FIND ARG_SOURCES "${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp" expr_index)
    list(FIND ARG_SOURCES "${PROJECT_SOURCE_DIR}/src/app/time_service.cpp" time_index)
    if(NOT expr_index EQUAL -1 AND time_index EQUAL -1)
        target_sources(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp)
    endif()
    list(FIND ARG_SOURCES "${PROJECT_SOURCE_DIR}/src/app/key_sequence.cpp" key_sequence_index)
    if(NOT key_sequence_index EQUAL -1)
        target_sources(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src/app/keyboard_layout.cpp)
    endif()
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror ${ARG_OPTIONS})
    target_include_directories(${target} PRIVATE
        ${ARG_INCLUDES}
        ${PROJECT_SOURCE_DIR}/tests
        ${PROJECT_SOURCE_DIR}/src/app
    )
    target_compile_definitions(${target} PRIVATE ${ARG_DEFINITIONS})
    target_link_libraries(${target} PRIVATE ${ARG_LIBRARIES})
    foreach(header IN LISTS ARG_PREINCLUDE)
        target_compile_options(${target} PRIVATE "SHELL:-include ${header}")
    endforeach()
    add_test(NAME ${target} COMMAND ${target})
    set_tests_properties(${target} PROPERTIES WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endfunction()

function(add_host_command_test name)
    add_test(NAME ${name} COMMAND ${ARGN})
    set_tests_properties(${name} PROPERTIES WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endfunction()

foreach(idle_sdk_stack_size IN ITEMS 1084 8192)
    set(idle_stack_target test_rtos_idle_stack_${idle_sdk_stack_size})
    add_host_legacy_test(${idle_stack_target}
        SOURCES test_rtos_idle_stack.cpp ${PROJECT_SOURCE_DIR}/src/app/rtos_idle_stack.cpp
        DEFINITIONS TEST_HEAP_CAPS_ALLOCATOR=1 configSUPPORT_STATIC_ALLOCATION=1
            configMINIMAL_STACK_SIZE=${idle_sdk_stack_size}
        LIBRARIES GTest::gtest_main
    )
    target_link_options(${idle_stack_target} PRIVATE -Wl,--wrap=vApplicationGetIdleTaskMemory)
endforeach()

add_host_legacy_test(test_wifi_lifecycle
    SOURCES test_wifi_lifecycle.cpp ${PROJECT_SOURCE_DIR}/src/app/wifi_manager.cpp
        ${PROJECT_SOURCE_DIR}/src/app/wifi_reconnect.cpp
        ${PROJECT_SOURCE_DIR}/src/app/web_portal_ap.cpp
        ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/wifi_lifecycle_overrides ${PROJECT_SOURCE_DIR}/src
    DEFINITIONS OTA_ACTIVITY_HOST_TEST=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/wifi_lifecycle_overrides/host.h
    LIBRARIES GTest::gtest_main
)

add_host_legacy_test(test_audio_input
    SOURCES test_audio_input.cpp ${PROJECT_SOURCE_DIR}/src/app/audio_input.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/audio_input_overrides
    DEFINITIONS HAS_AUDIO_INPUT=1 TEST_HEAP_CAPS_ALLOCATOR=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_test(NAME test_audio_input_no_psram COMMAND test_audio_input --no-psram)

add_host_legacy_test(test_live_microphone
    SOURCES test_live_microphone.cpp ${PROJECT_SOURCE_DIR}/src/app/web_portal_live_microphone.cpp
        ${PROJECT_SOURCE_DIR}/src/app/components/microphone_component.cpp
        ${PROJECT_SOURCE_DIR}/src/app/component_registry.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/live_microphone_overrides ${PROJECT_SOURCE_DIR}/tests/audio_input_overrides
        "$ENV{HOME}/Arduino/libraries/ArduinoJson/src"
    DEFINITIONS HAS_AUDIO_INPUT=1 HAS_MICROPHONE_STREAMING=1 TEST_HEAP_CAPS_ALLOCATOR=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_sticky_pdm
    SOURCES test_sticky_pdm.cpp ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive/drivers/sticky_pdm.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/audio_input_overrides ${PROJECT_SOURCE_DIR}/src
    DEFINITIONS HAS_AUDIO_INPUT=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_tab5_hardware
    SOURCES test_tab5_hardware.cpp ${PROJECT_SOURCE_DIR}/src/boards/m5stack-tab5/tab5_hardware.cpp
        ${PROJECT_SOURCE_DIR}/src/app/battery_info.cpp
        ${PROJECT_SOURCE_DIR}/src/boards/m5stack-tab5/drivers/st7123_touch_driver.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/tab5_overrides ${PROJECT_SOURCE_DIR}/src/boards/m5stack-tab5 ${PROJECT_SOURCE_DIR}/src
        "$ENV{HOME}/Arduino/libraries/ArduinoJson/src"
    DEFINITIONS BOARD_HAS_OVERRIDE BOARD_HAS_PSRAM CONFIG_IDF_TARGET_ESP32P4=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)

add_host_legacy_test(test_image_fetch
    SOURCES test_image_fetch.cpp ${PROJECT_SOURCE_DIR}/src/app/image_fetch.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/image_fetch_overrides
    DEFINITIONS HAS_IMAGE_FETCH=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/image_fetch_overrides/HTTPClient.h
)

set(HOST_ARDUINOJSON_DIR "$ENV{HOME}/Arduino/libraries/ArduinoJson/src")
set(HOST_LVGL_DIR "$ENV{HOME}/Arduino/libraries/lvgl/src")

foreach(diagnostics 0 1)
  set(sticky_target test_sticky_epaper_driver)
  if(diagnostics)
    set(sticky_target test_sticky_epaper_driver_diagnostics)
  endif()
  add_host_legacy_test(${sticky_target}
    SOURCES test_sticky_epaper_driver.cpp ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive/drivers/display/sticky_epaper_driver.cpp
        ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive/drivers/display/sticky_epaper/panel.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/sticky_driver_test_overrides
        ${PROJECT_SOURCE_DIR}/tests/audio_worker_overrides ${HOST_LVGL_DIR} ${HOST_ARDUINOJSON_DIR}
        ${PROJECT_SOURCE_DIR}/src
        ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive
    DEFINITIONS HAS_DISPLAY_DIAGNOSTICS=${diagnostics}
        BOARD_HAS_OVERRIDE=1 BOARD_HAS_PSRAM=1 CONFIG_IDF_TARGET_ESP32S3=1 TEST_HEAP_CAPS_ALLOCATOR=1
        LV_CONF_SKIP=1 LV_USE_OS=0 LV_USE_LOG=0 TEST_FREERTOS_MUTEX_LIFECYCLE=1
    OPTIONS -Wno-unused-parameter
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
  )
endforeach()
add_host_legacy_test(test_sticky_epaper_driver_sd
    SOURCES test_sticky_epaper_driver.cpp ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive/drivers/display/sticky_epaper_driver.cpp
        ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive/drivers/display/sticky_epaper/panel.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/sticky_driver_test_overrides
        ${PROJECT_SOURCE_DIR}/tests/audio_worker_overrides ${HOST_LVGL_DIR} ${HOST_ARDUINOJSON_DIR}
        ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive-sd
    DEFINITIONS BOARD_HAS_OVERRIDE=1 BOARD_HAS_PSRAM=1 CONFIG_IDF_TARGET_ESP32S3=1 TEST_HEAP_CAPS_ALLOCATOR=1
        LV_CONF_SKIP=1 LV_USE_OS=0 LV_USE_LOG=0 TEST_FREERTOS_MUTEX_LIFECYCLE=1
    OPTIONS -Wno-unused-parameter
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES host_lvgl)
foreach(voice_notes 0 1)
  set(sticky_hardware_target test_sticky_hardware)
  set(sticky_hardware_board reterminal-sticky-interactive)
  if(voice_notes)
    set(sticky_hardware_target test_sticky_hardware_voice_notes)
    set(sticky_hardware_board reterminal-sticky-interactive-sd)
  endif()
  add_host_legacy_test(${sticky_hardware_target}
    SOURCES test_sticky_hardware.cpp
        ${PROJECT_SOURCE_DIR}/src/app/auto_shutdown.cpp
        ${PROJECT_SOURCE_DIR}/src/app/battery_info.cpp
        ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp
        ${PROJECT_SOURCE_DIR}/src/app/drivers/gt911_touch_driver.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/sticky_driver_test_overrides ${HOST_ARDUINOJSON_DIR}
        ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/src/boards/${sticky_hardware_board}
    DEFINITIONS BOARD_HAS_OVERRIDE=1 BOARD_HAS_PSRAM=1 CONFIG_IDF_TARGET_ESP32S3=1 HAS_VOICE_NOTES=${voice_notes}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/sticky_driver_test_overrides/SPI.h
)
endforeach()
add_host_legacy_test(test_sticky_hardware_sd
    SOURCES test_sticky_hardware.cpp
        ${PROJECT_SOURCE_DIR}/src/app/auto_shutdown.cpp ${PROJECT_SOURCE_DIR}/src/app/battery_info.cpp
        ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp
        ${PROJECT_SOURCE_DIR}/src/app/drivers/gt911_touch_driver.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/sticky_driver_test_overrides ${HOST_ARDUINOJSON_DIR}
        ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive-sd
    DEFINITIONS BOARD_HAS_OVERRIDE=1 BOARD_HAS_PSRAM=1 CONFIG_IDF_TARGET_ESP32S3=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/sticky_driver_test_overrides/SPI.h)

foreach(diagnostics 0 1)
  set(crowpanel_target test_crowpanel_epaper_driver)
  if(diagnostics)
    set(crowpanel_target test_crowpanel_epaper_driver_diagnostics)
  endif()
  add_host_legacy_test(${crowpanel_target}
    SOURCES test_crowpanel_epaper_driver.cpp ${PROJECT_SOURCE_DIR}/src/boards/crowpanel-4.2-interactive/drivers/display/crowpanel42_epaper_driver.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/crowpanel_driver_test_overrides
        ${PROJECT_SOURCE_DIR}/tests/audio_worker_overrides ${HOST_LVGL_DIR} ${HOST_ARDUINOJSON_DIR}
        ${PROJECT_SOURCE_DIR}/src/boards/crowpanel-4.2-interactive ${PROJECT_SOURCE_DIR}/src
    DEFINITIONS HAS_DISPLAY_DIAGNOSTICS=${diagnostics}
        BOARD_HAS_OVERRIDE=1 BOARD_HAS_PSRAM=1 CONFIG_IDF_TARGET_ESP32S3=1 TEST_HEAP_CAPS_ALLOCATOR=1
        LV_CONF_SKIP=1 LV_USE_OS=0 LV_USE_LOG=0 TEST_FREERTOS_MUTEX_LIFECYCLE=1
    OPTIONS -Wno-unused-parameter
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
  )
endforeach()

foreach(board waveshare-7.8-interactive reterminal-e1003-interactive)
  foreach(diagnostics 0 1)
    set(diagnostic_suffix "")
    if(diagnostics)
        set(diagnostic_suffix "_diagnostics")
    endif()
    add_host_legacy_test(test_it8951_${board}${diagnostic_suffix}
        SOURCES test_it8951_epaper_driver.cpp ${PROJECT_SOURCE_DIR}/src/app/drivers/it8951_epaper_driver.cpp
        INCLUDES ${PROJECT_SOURCE_DIR}/tests/it8951_driver_test_overrides
            ${PROJECT_SOURCE_DIR}/tests/audio_worker_overrides ${HOST_LVGL_DIR} ${HOST_ARDUINOJSON_DIR}
            ${PROJECT_SOURCE_DIR}/src/boards/${board}
        DEFINITIONS HAS_DISPLAY_DIAGNOSTICS=${diagnostics} BOARD_HAS_OVERRIDE=1 BOARD_HAS_PSRAM=1 CONFIG_IDF_TARGET_ESP32S3=1
            TEST_HEAP_CAPS_ALLOCATOR=1 TEST_FREERTOS_MUTEX_LIFECYCLE=1 LV_CONF_SKIP=1 LV_USE_OS=0 LV_USE_LOG=0
        OPTIONS -Wno-unused-parameter
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/freertos/portmacro.h
    )
  endforeach()
endforeach()

add_host_legacy_test(test_inkplate_epaper_driver
    SOURCES test_inkplate_epaper_driver.cpp
        ${PROJECT_SOURCE_DIR}/src/boards/inkplate6flick-interactive/drivers/inkplate6flick_epaper_driver.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/inkplate_driver_test_overrides
        ${HOST_LVGL_DIR} ${HOST_ARDUINOJSON_DIR}
        ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/src/boards/inkplate6flick-interactive
    DEFINITIONS BOARD_HAS_OVERRIDE=1 BOARD_HAS_PSRAM=1 TEST_HEAP_CAPS_ALLOCATOR=1
        TEST_FREERTOS_MUTEX_LIFECYCLE=1 LV_CONF_SKIP=1 LV_USE_OS=0 LV_USE_LOG=0
    OPTIONS -Wno-unused-parameter
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/freertos/portmacro.h
)

add_host_legacy_test(test_sensor_manager
    SOURCES test_sensor_manager.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
        ${PROJECT_SOURCE_DIR}/src/app/battery_info.cpp ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_BATTERY_INFO=1
    OPTIONS -Wno-deprecated-declarations
)
add_host_legacy_test(test_sensor_manager_no_battery
    SOURCES test_sensor_manager.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
        ${PROJECT_SOURCE_DIR}/src/app/battery_info.cpp ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_BATTERY_INFO=0
    OPTIONS -Wno-deprecated-declarations
)
add_host_command_test(test_sensor_manager_duty_cycle $<TARGET_FILE:test_sensor_manager> --duty-cycle)
add_host_command_test(test_sensor_manager_battery $<TARGET_FILE:test_sensor_manager> --battery)
add_host_command_test(test_sensor_manager_battery_adc $<TARGET_FILE:test_sensor_manager> --battery-adc)
add_host_command_test(test_sensor_manager_battery_frame $<TARGET_FILE:test_sensor_manager> --battery-frame)
add_host_command_test(test_sensor_manager_concurrent_init $<TARGET_FILE:test_sensor_manager> --concurrent-init)
add_host_command_test(test_sensor_manager_duplicate_unnamed $<TARGET_FILE:test_sensor_manager> --duplicate-unnamed)

add_host_legacy_test(test_ha_sensor_entities
    SOURCES test_ha_sensor_entities.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_native_proto.cpp
        ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_HOME_ASSISTANT=1 HAS_BATTERY_INFO=1 HAS_DISPLAY=0 HAS_BUTTON=1
        HAS_CAMERA=0 HAS_HA_MEDIA_PLAYER=0 IS_EPAPER_FRAME=0 HAS_PSRAM=0
    OPTIONS -Wno-deprecated-declarations -ffunction-sections -fdata-sections
    LIBRARIES -Wl,--gc-sections
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/ha_sensor_entities_config.h
        ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)

file(READ "${PROJECT_SOURCE_DIR}/src/app/web_portal_component_api.cpp" PORTAL_ROUTE_SOURCE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/app/web_portal_component_api.cpp")
string(FIND "${PORTAL_ROUTE_SOURCE}" "static void handleComponentGetConfig(" PORTAL_ROUTE_START)
string(SUBSTRING "${PORTAL_ROUTE_SOURCE}" ${PORTAL_ROUTE_START} -1 PORTAL_ROUTE_HANDLERS)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/portal_route_handlers.inc" "${PORTAL_ROUTE_HANDLERS}")
string(FIND "${PORTAL_ROUTE_SOURCE}" "struct NavCategory" PORTAL_NAV_START)
string(FIND "${PORTAL_ROUTE_SOURCE}" "static const ComponentAction* find_action(" PORTAL_NAV_END)
math(EXPR PORTAL_NAV_LENGTH "${PORTAL_NAV_END} - ${PORTAL_NAV_START}")
string(SUBSTRING "${PORTAL_ROUTE_SOURCE}" ${PORTAL_NAV_START} ${PORTAL_NAV_LENGTH} PORTAL_NAV_CATEGORIES)
string(FIND "${PORTAL_ROUTE_SOURCE}" "static bool is_hardcoded_category(" PORTAL_NAV_START)
math(EXPR PORTAL_NAV_LENGTH "${PORTAL_ROUTE_START} - ${PORTAL_NAV_START}")
string(SUBSTRING "${PORTAL_ROUTE_SOURCE}" ${PORTAL_NAV_START} ${PORTAL_NAV_LENGTH} PORTAL_NAV_HANDLER)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/portal_nav_handler.inc" "${PORTAL_NAV_CATEGORIES}${PORTAL_NAV_HANDLER}")
file(READ "${PROJECT_SOURCE_DIR}/src/app/web_portal_auth.cpp" PORTAL_AUTH_SOURCE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/app/web_portal_auth.cpp")
string(FIND "${PORTAL_AUTH_SOURCE}" "static bool portal_auth_required(" PORTAL_AUTH_START)
string(SUBSTRING "${PORTAL_AUTH_SOURCE}" ${PORTAL_AUTH_START} -1 PORTAL_AUTH_HANDLER)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/portal_auth_handler.inc" "${PORTAL_AUTH_HANDLER}")
file(READ "${PROJECT_SOURCE_DIR}/src/app/web_mcp.cpp" PORTAL_MCP_SOURCE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/app/web_mcp.cpp")
string(FIND "${PORTAL_MCP_SOURCE}" "static bool mcp_token_equal_fixed(" PORTAL_MCP_START)
string(FIND "${PORTAL_MCP_SOURCE}" "static bool mcp_control_enabled(" PORTAL_MCP_END)
math(EXPR PORTAL_MCP_LENGTH "${PORTAL_MCP_END} - ${PORTAL_MCP_START}")
string(SUBSTRING "${PORTAL_MCP_SOURCE}" ${PORTAL_MCP_START} ${PORTAL_MCP_LENGTH} PORTAL_MCP_GATE)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/portal_mcp_gate.inc" "${PORTAL_MCP_GATE}")
file(READ "${PROJECT_SOURCE_DIR}/src/app/web_portal_config.cpp" PORTAL_CONFIG_SOURCE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/app/web_portal_config.cpp")
string(FIND "${PORTAL_CONFIG_SOURCE}" "\t\t#if IS_EPAPER_FRAME" PORTAL_FRAME_START)
string(FIND "${PORTAL_CONFIG_SOURCE}" "\t\tconst bool bthome_update =" PORTAL_FRAME_END)
math(EXPR PORTAL_FRAME_LENGTH "${PORTAL_FRAME_END} - ${PORTAL_FRAME_START}")
string(SUBSTRING "${PORTAL_CONFIG_SOURCE}" ${PORTAL_FRAME_START} ${PORTAL_FRAME_LENGTH} PORTAL_FRAME_GUARD)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/portal_frame_mode_guard.inc" "${PORTAL_FRAME_GUARD}")
file(READ "${PROJECT_SOURCE_DIR}/src/app/web_portal_fs_store.cpp" PORTAL_STORE_SOURCE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/app/web_portal_fs_store.cpp")
string(FIND "${PORTAL_STORE_SOURCE}" "void fs_indexed_store_register_routes(" PORTAL_STORE_START)
string(FIND "${PORTAL_STORE_SOURCE}" "#endif // HAS_DISPLAY" PORTAL_STORE_END)
math(EXPR PORTAL_STORE_LENGTH "${PORTAL_STORE_END} - ${PORTAL_STORE_START}")
string(SUBSTRING "${PORTAL_STORE_SOURCE}" ${PORTAL_STORE_START} ${PORTAL_STORE_LENGTH} PORTAL_STORE_HANDLERS)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/portal_store_handlers.inc" "${PORTAL_STORE_HANDLERS}")
add_host_legacy_test(test_web_portal_path SOURCES test_web_portal_path.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR} OPTIONS -Wno-deprecated-declarations)
target_include_directories(test_web_portal_path PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
add_host_legacy_test(test_alarm_clock_core SOURCES test_alarm_clock_core.cpp)
add_host_legacy_test(test_navigation_wake
    SOURCES test_navigation_wake.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_cycle.cpp
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)
set(NAVIGATION_LOCK_SOURCE "${PROJECT_SOURCE_DIR}/src/app/display_manager.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${NAVIGATION_LOCK_SOURCE}")
file(READ "${NAVIGATION_LOCK_SOURCE}" NAVIGATION_LOCK_SOURCE_TEXT)
string(FIND "${NAVIGATION_LOCK_SOURCE_TEXT}" "void DisplayManager::lockIfNeeded(" NAVIGATION_LOCK_START)
string(FIND "${NAVIGATION_LOCK_SOURCE_TEXT}" "void DisplayManager::lock()" NAVIGATION_LOCK_END)
if(NAVIGATION_LOCK_START LESS 0 OR NAVIGATION_LOCK_END LESS NAVIGATION_LOCK_START)
    message(FATAL_ERROR "Navigation test could not locate display lock helpers")
endif()
math(EXPR NAVIGATION_LOCK_LENGTH "${NAVIGATION_LOCK_END} - ${NAVIGATION_LOCK_START}")
string(SUBSTRING "${NAVIGATION_LOCK_SOURCE_TEXT}" ${NAVIGATION_LOCK_START}
    ${NAVIGATION_LOCK_LENGTH} NAVIGATION_LOCK_HELPERS)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/navigation_lock_helpers.inc" "${NAVIGATION_LOCK_HELPERS}")
target_include_directories(test_navigation_wake PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
add_host_legacy_test(test_alarm_calendar SOURCES test_alarm_calendar.cpp
    ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp stubs.cpp
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    OPTIONS -pthread)

foreach(rtc_enabled 0 1)
    set(rtc_target test_rtc_time_service_${rtc_enabled})
    add_host_legacy_test(${rtc_target}
        SOURCES test_rtc_time_service.cpp ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp
            ${PROJECT_SOURCE_DIR}/src/app/rtc_drivers.cpp
        INCLUDES ${PROJECT_SOURCE_DIR}/tests/rtc_test_overrides
            ${PROJECT_SOURCE_DIR}/tests/sticky_driver_test_overrides
            ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles
        DEFINITIONS ARDUINO=1 HAS_RTC=${rtc_enabled} RTC_DRIVER=${rtc_enabled}
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    )
endforeach()
foreach(rtc_case invalid old io set-failure)
    add_test(NAME test_rtc_time_service_${rtc_case} COMMAND test_rtc_time_service_1 ${rtc_case})
endforeach()

add_host_gtest(test_mousepad test_mousepad.cpp)
add_host_legacy_test(test_remote_log SOURCES test_remote_log.cpp)
add_host_gtest(test_gamepad test_gamepad.cpp)
add_host_gtest(test_web_portal_timing test_web_portal_timing.cpp)

enable_language(C)
file(GLOB_RECURSE HOST_LVGL_SOURCES CONFIGURE_DEPENDS
    "${HOST_LVGL_DIR}/*.c" "${HOST_LVGL_DIR}/*.cpp")
add_library(host_lvgl STATIC EXCLUDE_FROM_ALL ${HOST_LVGL_SOURCES})
target_include_directories(host_lvgl PUBLIC ${HOST_LVGL_DIR})
target_compile_definitions(host_lvgl PUBLIC LV_CONF_SKIP=1 LV_USE_OS=0 LV_USE_LOG=0
    LV_MEM_SIZE=1048576
    LV_USE_BAR=1 LV_USE_SLIDER=1
    LV_USE_TINY_TTF=1 LV_TINY_TTF_FILE_SUPPORT=0
    LV_TINY_TTF_CACHE_GLYPH_CNT=16 LV_TINY_TTF_CACHE_KERNING_CNT=16
    LV_FONT_MONTSERRAT_12=1 LV_FONT_MONTSERRAT_18=1 LV_FONT_MONTSERRAT_24=1
    LV_FONT_MONTSERRAT_32=1 LV_FONT_MONTSERRAT_36=1)
add_host_gtest(test_native_extension_ui_events test_native_extension_ui_events.cpp)
target_link_libraries(test_native_extension_ui_events PRIVATE host_lvgl)
add_host_gtest(test_calculator_ui test_calculator_ui.cpp
    ${PROJECT_SOURCE_DIR}/extensions/calculator/calculator.cpp)
target_link_libraries(test_calculator_ui PRIVATE host_lvgl)
target_link_libraries(test_sticky_epaper_driver PRIVATE host_lvgl)
target_link_libraries(test_sticky_epaper_driver_diagnostics PRIVATE host_lvgl)
add_host_legacy_test(test_runtime_ttf_oom
    SOURCES test_runtime_ttf_oom.cpp
    LIBRARIES host_lvgl m
)
target_link_options(test_runtime_ttf_oom PRIVATE
    "-Wl,--wrap=lv_malloc_core" "-Wl,--wrap=lv_realloc_core")
set_tests_properties(test_runtime_ttf_oom PROPERTIES TIMEOUT 15 SKIP_RETURN_CODE 77)
add_host_legacy_test(test_icon_store_cleanup
    SOURCES test_icon_store_cleanup.cpp ${PROJECT_SOURCE_DIR}/src/app/icon_store.cpp
        ${HOST_LVGL_DIR}/libs/lodepng/lodepng.c
    DEFINITIONS HAS_FILESYSTEM=1 USE_SD_STORAGE=0 HOST_LOG_CAPTURE LV_USE_LODEPNG=1 TEST_HEAP_CAPS_ALLOCATOR=1
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/font_store_overrides ${HOST_ARDUINOJSON_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES host_lvgl m
)
add_host_legacy_test(test_icon_store_cleanup_sd
    SOURCES test_icon_store_cleanup.cpp ${PROJECT_SOURCE_DIR}/src/app/icon_store.cpp
        ${HOST_LVGL_DIR}/libs/lodepng/lodepng.c
    DEFINITIONS HAS_FILESYSTEM=1 USE_SD_STORAGE=1 HAS_AUTO_SHUTDOWN=1 HOST_LOG_CAPTURE LV_USE_LODEPNG=1 TEST_HEAP_CAPS_ALLOCATOR=1
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/font_store_overrides ${HOST_ARDUINOJSON_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES host_lvgl m
)
add_host_legacy_test(test_image_decoder
    SOURCES test_image_decoder.cpp ${PROJECT_SOURCE_DIR}/src/app/image_decoder.cpp
        ${HOST_LVGL_DIR}/libs/lodepng/lodepng.c
        ${HOST_LVGL_DIR}/libs/tjpgd/tjpgd.c
    DEFINITIONS HAS_IMAGE_LIBRARY=1 LV_USE_LODEPNG=1 LV_USE_TJPGD=1 HOST_LOG_CAPTURE taskYIELD=sched_yield
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h sched.h
    OPTIONS -Wno-unused-variable
    LIBRARIES host_lvgl m
)
set_tests_properties(test_icon_store_cleanup PROPERTIES TIMEOUT 15)
set_tests_properties(test_icon_store_cleanup_sd PROPERTIES TIMEOUT 15)
add_host_command_test(test_icon_store_cleanup_unreadable $<TARGET_FILE:test_icon_store_cleanup> --unreadable)
set_tests_properties(test_icon_store_cleanup_unreadable PROPERTIES TIMEOUT 15)
add_host_legacy_test(test_font_store
    SOURCES test_font_store.cpp ${PROJECT_SOURCE_DIR}/src/app/font_store.cpp
    DEFINITIONS HAS_TTF_FONTS=0
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_host_legacy_test(test_pad_font_cache
    SOURCES test_pad_font_cache.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp
    DEFINITIONS HAS_TTF_FONTS=1 HAS_FREETYPE_FONTS=0 HOST_LOG_CAPTURE
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/font_runtime_overrides.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES host_lvgl m
)
set_tests_properties(test_pad_font_cache PROPERTIES TIMEOUT 15)
file(GLOB HOST_FREETYPE_SOURCES CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/libraries/MacropadFreeType/src/automono_*.c")
add_library(host_freetype STATIC EXCLUDE_FROM_ALL ${HOST_FREETYPE_SOURCES})
target_include_directories(host_freetype PUBLIC
    "${PROJECT_SOURCE_DIR}/libraries/MacropadFreeType/src")
foreach(diagnostics 0 1)
set(font_cache_target test_pad_font_cache_freetype)
if(diagnostics)
    string(APPEND font_cache_target "_diagnostics")
endif()
add_host_legacy_test(${font_cache_target}
    SOURCES test_pad_font_cache.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp
        ${PROJECT_SOURCE_DIR}/src/app/freetype_mono_font.cpp
    DEFINITIONS HAS_DISPLAY_DIAGNOSTICS=${diagnostics} HAS_TTF_FONTS=1 HAS_FREETYPE_FONTS=1 HOST_LOG_CAPTURE
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/font_runtime_overrides.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES host_lvgl host_freetype m
)
set_tests_properties(${font_cache_target} PROPERTIES TIMEOUT 15)
target_link_options(${font_cache_target} PRIVATE
    "-Wl,--wrap=lv_malloc_core" "-Wl,--wrap=lv_realloc_core")
target_compile_definitions(${font_cache_target} PRIVATE
    TEST_UNICODE_FONT_PATH="${PROJECT_SOURCE_DIR}/tests/fixtures/DevanagariTest.ttf")
endforeach()
foreach(disabled_font_feature IN ITEMS HAS_DISPLAY HAS_TTF_FONTS HAS_FREETYPE_FONTS)
    add_test(NAME test_freetype_disabled_${disabled_font_feature}
        COMMAND ${CMAKE_CXX_COMPILER} -DBOARD_CONFIG_H
            -DHAS_DISPLAY=1 -DHAS_TTF_FONTS=1 -DHAS_FREETYPE_FONTS=1
            -U${disabled_font_feature} -D${disabled_font_feature}=0
            -fsyntax-only ${PROJECT_SOURCE_DIR}/src/app/freetype_mono_font.cpp)
endforeach()
foreach(font_backend IN ITEMS internal sd)
    if(font_backend STREQUAL "sd")
        set(font_sd 1)
    else()
        set(font_sd 0)
    endif()
    add_host_legacy_test(test_font_store_${font_backend}
        SOURCES test_font_store.cpp ${PROJECT_SOURCE_DIR}/src/app/font_store.cpp
        DEFINITIONS HAS_TTF_FONTS=1 HAS_FILESYSTEM=1 USE_SD_STORAGE=${font_sd} TEST_HEAP_CAPS_ALLOCATOR HOST_LOG_CAPTURE
        INCLUDES ${PROJECT_SOURCE_DIR}/tests/font_store_overrides
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    )
    if(font_sd)
        target_compile_definitions(test_font_store_${font_backend} PRIVATE HAS_AUTO_SHUTDOWN=1)
    endif()
    set_tests_properties(test_font_store_${font_backend} PROPERTIES TIMEOUT 15)
endforeach()
add_host_gtest(test_gamepad_widgets test_gamepad_widgets.cpp)
target_sources(test_gamepad_widgets PRIVATE ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp)
add_host_legacy_test(test_font_routes
    SOURCES test_font_routes.cpp ${PROJECT_SOURCE_DIR}/src/app/font_store.cpp
        ${PROJECT_SOURCE_DIR}/src/app/named_colors.cpp
        ${PROJECT_SOURCE_DIR}/src/app/button_defaults.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp
    DEFINITIONS HAS_TTF_FONTS=1 HAS_FREETYPE_FONTS=0 HAS_FILESYSTEM=1 TEST_HEAP_CAPS_ALLOCATOR
    OPTIONS -Wno-deprecated-declarations
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/font_store_overrides ${HOST_ARDUINOJSON_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/font_portal_overrides.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES host_lvgl m
)
target_include_directories(test_gamepad_widgets PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_options(test_gamepad_widgets PRIVATE
    -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h")
target_link_libraries(test_gamepad_widgets PRIVATE host_lvgl)

add_host_gtest(test_sparkline_widget test_sparkline_widget.cpp)
target_sources(test_sparkline_widget PRIVATE ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp)
target_sources(test_sparkline_widget PRIVATE ${PROJECT_SOURCE_DIR}/src/app/label_style.cpp)
# Gauge's pointer-rich state needs more storage on the 64-bit host, not on firmware.
target_compile_definitions(test_sparkline_widget PRIVATE
    WIDGET_STATE_MAX_BYTES=512 DISPLAY_DISABLE_ANIMATIONS=0 HAS_HOME_ASSISTANT=1)
target_include_directories(test_sparkline_widget PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_options(test_sparkline_widget PRIVATE
    -Wno-deprecated-declarations -Wno-unused-parameter -Wno-unused-variable -Wno-format-truncation
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h")
target_link_libraries(test_sparkline_widget PRIVATE host_lvgl m)

add_host_gtest(test_external_widget test_external_widget.cpp)
target_include_directories(test_external_widget PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_external_widget PRIVATE HAS_NATIVE_EXTENSIONS=1)
target_compile_options(test_external_widget PRIVATE
    -Wno-deprecated-declarations -Wno-unused-parameter -Wno-unused-variable
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
target_link_libraries(test_external_widget PRIVATE host_lvgl m)

add_host_gtest(test_slider_widget test_slider_widget.cpp)
target_sources(test_slider_widget PRIVATE ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
    ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp
    ${PROJECT_SOURCE_DIR}/src/app/event_binding.cpp)
target_include_directories(test_slider_widget PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_slider_widget PRIVATE HAS_TOUCH=1 HAS_TTF_FONTS=1 HAS_FREETYPE_FONTS=0 TEST_HEAP_CAPS_ALLOCATOR=1)
target_compile_options(test_slider_widget PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/font_runtime_overrides.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
target_link_libraries(test_slider_widget PRIVATE host_lvgl m)

foreach(profile display_only history)
    set(history_enabled 0)
    if(profile STREQUAL history)
        set(history_enabled 1)
    endif()
    add_host_gtest(test_data_stream_${profile}
        test_data_stream_display_only.cpp
        ${PROJECT_SOURCE_DIR}/src/app/data_stream.cpp
        ${PROJECT_SOURCE_DIR}/src/app/ha_stats_resample.cpp
        ${PROJECT_SOURCE_DIR}/src/app/widgets/widget.cpp)
    target_include_directories(test_data_stream_${profile} PRIVATE
        ${HOST_ARDUINOJSON_DIR}
        ${HOST_LVGL_DIR})
    target_compile_definitions(test_data_stream_${profile} PRIVATE
        HAS_DISPLAY=1 HAS_HOME_ASSISTANT=${history_enabled} HAS_HA_HISTORY=${history_enabled}
        HAS_PSRAM=${history_enabled})
    target_compile_options(test_data_stream_${profile} PRIVATE
        -Wno-deprecated-declarations -Wno-unused-parameter -Wno-unused-variable
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
    target_link_libraries(test_data_stream_${profile} PRIVATE host_lvgl m)
endforeach()

add_host_gtest(test_fill_draw test_fill_draw.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp stubs.cpp)
target_include_directories(test_fill_draw BEFORE PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_fill_draw PRIVATE
    LVGL_CACHE_PATTERNS=1 LVGL_PATTERN_CACHE_BYTES=262144
    LVGL_PATTERN_CACHE_RESERVE=2097152 TEST_PATTERN_CACHE_ALLOCATOR=1)
target_compile_options(test_fill_draw PRIVATE
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
target_link_libraries(test_fill_draw PRIVATE host_lvgl m)

add_host_gtest(test_toggle_widget test_toggle_widget.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
    ${PROJECT_SOURCE_DIR}/src/app/event_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
    ${PROJECT_SOURCE_DIR}/src/app/label_style.cpp stubs.cpp)
target_include_directories(test_toggle_widget PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_toggle_widget PRIVATE HAS_MCP=1 DISPLAY_DISABLE_ANIMATIONS=0)
target_compile_options(test_toggle_widget PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
target_link_libraries(test_toggle_widget PRIVATE host_lvgl m)

foreach(animations 0 1 2)
    add_host_gtest(test_face_widget_${animations} test_face_widget.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp stubs.cpp)
    target_include_directories(test_face_widget_${animations} PRIVATE ${HOST_ARDUINOJSON_DIR})
    target_compile_definitions(test_face_widget_${animations} PRIVATE
        HAS_FACE_WIDGET=1 HAS_MCP=1 DISPLAY_DISABLE_ANIMATIONS=$<BOOL:${animations}>
        HAS_LVGL_EPAPER=$<STREQUAL:${animations},2>)
    target_compile_options(test_face_widget_${animations} PRIVATE -Wno-deprecated-declarations
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
    target_link_libraries(test_face_widget_${animations} PRIVATE host_lvgl m)
endforeach()

foreach(epaper 0 1)
    add_host_gtest(test_ha_assist_view_${epaper} test_ha_assist_widget.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp)
    target_include_directories(test_ha_assist_view_${epaper} PRIVATE ${HOST_ARDUINOJSON_DIR})
    target_compile_definitions(test_ha_assist_view_${epaper} PRIVATE
        HAS_HA_VOICE=1 HAS_MCP=1 DISPLAY_DISABLE_ANIMATIONS=${epaper} HAS_LVGL_EPAPER=${epaper})
    target_compile_options(test_ha_assist_view_${epaper} PRIVATE -Wno-deprecated-declarations
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
    target_link_libraries(test_ha_assist_view_${epaper} PRIVATE host_lvgl)
endforeach()

foreach(profile 0 1 2)
    if(profile EQUAL 0)
        set(progress_target test_progress_widget)
    else()
        set(progress_target test_progress_widget_${profile})
    endif()
    add_host_gtest(${progress_target} test_progress_widget.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp stubs.cpp)
    target_include_directories(${progress_target} PRIVATE ${HOST_ARDUINOJSON_DIR})
    # Host pointers are twice the size of ESP32 pointers; keep the firmware's 256-byte budget unchanged.
    target_compile_definitions(${progress_target} PRIVATE HAS_MCP=1 TEST_HEAP_CAPS_ALLOCATOR=1
        WIDGET_STATE_MAX_BYTES=272
        DISPLAY_DISABLE_ANIMATIONS=$<STREQUAL:${profile},1>
        HAS_LVGL_EPAPER=$<STREQUAL:${profile},2> EPAPER_RENDER_MODE_BW=0)
    target_compile_options(${progress_target} PRIVATE -Wno-deprecated-declarations
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
        "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
    target_link_libraries(${progress_target} PRIVATE host_lvgl m)
    target_link_options(${progress_target} PRIVATE "-Wl,--wrap=lv_malloc_core")
endforeach()
add_test(NAME test_progress_widget COMMAND test_progress_widget)

add_host_legacy_test(test_ota_activity
    SOURCES test_ota_activity.cpp ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/storage_policy_overrides
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    OPTIONS -pthread
    DEFINITIONS OTA_ACTIVITY_HOST_TEST HAS_AUTO_SHUTDOWN=1 HAS_BATTERY_INFO=1 USE_SD_STORAGE=1 HAS_SD_CARD=1
        BOARD_AUTO_SHUTDOWN_REQUEST=0
)

foreach(voice_notes 0 1)
  set(reboot_service_target test_reboot_service)
  if(voice_notes)
    set(reboot_service_target test_reboot_service_voice_notes)
  endif()
  add_host_legacy_test(${reboot_service_target}
    SOURCES test_reboot_service.cpp ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/ota_upload_overrides ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS OTA_ACTIVITY_HOST_TEST HAS_AUDIO=1 HAS_VOICE_NOTES=${voice_notes}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)
endforeach()

add_host_legacy_test(test_pad_layout
    SOURCES test_pad_layout.cpp
    INCLUDES ${HOST_LVGL_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_stopwatch_round_layout
    SOURCES test_pad_layout.cpp
    DEFINITIONS UI_SCALE_TIER=1
    INCLUDES ${HOST_LVGL_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

file(GLOB HOST_PNG_INPUTS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/assets/png/*.png")
add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/png_assets.cpp" "${CMAKE_CURRENT_BINARY_DIR}/png_assets.h"
    COMMAND python3 "${PROJECT_SOURCE_DIR}/tools/png2lvgl_assets.py"
        "${PROJECT_SOURCE_DIR}/assets/png"
        "${CMAKE_CURRENT_BINARY_DIR}/png_assets.cpp"
        "${CMAKE_CURRENT_BINARY_DIR}/png_assets.h"
        --prefix img_
    DEPENDS "${PROJECT_SOURCE_DIR}/tools/png2lvgl_assets.py" ${HOST_PNG_INPUTS}
    VERBATIM
)

add_host_legacy_test(test_stopwatch_round_ui
    SOURCES test_stopwatch_round_ui.cpp ${CMAKE_CURRENT_BINARY_DIR}/png_assets.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp ${PROJECT_SOURCE_DIR}/src/app/component_registry.cpp
    DEFINITIONS UI_SCALE_TIER=1 DISPLAY_DISABLE_ANIMATIONS=1 HAS_AUTO_SHUTDOWN=1
        BOOT_APPEARANCE_DEFAULT_FONT_SIZE=0 BOOT_APPEARANCE_DEFAULT_TEXT_RGB=0x646464
        BOOT_APPEARANCE_DEFAULT_BACKGROUND_RGB=0x000000 DISPLAY_SHAPE_ROUND=1 DISPLAY_SHAPE=1
    OPTIONS -Wno-missing-field-initializers -Wno-deprecated-declarations -Wno-unused-parameter
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/system_screen_overrides
        ${PROJECT_SOURCE_DIR}/tests/audio_worker_overrides
        ${CMAKE_CURRENT_BINARY_DIR} ${HOST_LVGL_DIR} ${HOST_ARDUINOJSON_DIR}
    LIBRARIES host_lvgl
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_numericrocker_zones
    SOURCES test_numericrocker_zones.cpp
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_expr_eval
    SOURCES test_expr_eval.cpp ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
    LIBRARIES m
)

add_host_legacy_test(test_battery_adc_sensor
    SOURCES test_battery_adc_sensor.cpp ${PROJECT_SOURCE_DIR}/src/app/sensors/battery_adc_sensor.cpp
    DEFINITIONS HAS_SENSOR_BATTERY_ADC=0
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
    LIBRARIES m
)

add_host_legacy_test(test_deferred_dispatch_slot
    SOURCES test_deferred_dispatch_slot.cpp
    OPTIONS -pthread
)

add_host_legacy_test(test_pad_resolve_request_lifetime
    SOURCES test_pad_resolve_request_lifetime.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_resolve_request.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
        stubs.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/pad_resolve_overrides ${HOST_ARDUINOJSON_DIR}
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES m
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/pad_resolve_overrides/Arduino.h
        ${PROJECT_SOURCE_DIR}/tests/log_manager.h
        ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_ha_stats_resample
    SOURCES test_ha_stats_resample.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_stats_resample.cpp
    LIBRARIES m
)

add_host_gtest(test_ha_history_decoder
    test_ha_history_decoder.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ha_history_decoder.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ha_stats_resample.cpp)
target_include_directories(test_ha_history_decoder PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_options(test_ha_history_decoder PRIVATE -Wno-deprecated-declarations)

add_host_gtest(test_ha_live
    test_ha_live.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ha_lookup_data.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ha_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp stubs.cpp)
target_include_directories(test_ha_live PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_ha_live PRIVATE HAS_HOME_ASSISTANT=1)
target_compile_options(test_ha_live PRIVATE
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h"
    -Wno-deprecated-declarations)

add_host_gtest(test_ha_assist_pipeline
    test_ha_assist_pipeline.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_assist_pipeline.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ha_native_proto.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_media_http.cpp)
target_include_directories(test_ha_assist_pipeline PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_ha_assist_pipeline PRIVATE HAS_HA_VOICE=1 HAS_HOME_ASSISTANT=1)
target_compile_options(test_ha_assist_pipeline PRIVATE
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h")

add_host_gtest(test_ha_satellite
    test_ha_satellite.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_assist_pipeline.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ha_native_proto.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_media_http.cpp)
target_include_directories(test_ha_satellite PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_ha_satellite PRIVATE HAS_HA_VOICE=1 HAS_HOME_ASSISTANT=1 HAS_SOUND_PLAYER=0
    HAS_HA_MEDIA_PLAYER=0)
target_compile_options(test_ha_satellite PRIVATE
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h")

add_host_gtest(test_ha_media_player test_ha_media_player.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ha_media_http.cpp
    ${PROJECT_SOURCE_DIR}/src/app/audio_byte_stream.cpp)
target_include_directories(test_ha_media_player BEFORE PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/ha_media_player_overrides ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_ha_media_player PRIVATE HAS_AUDIO=1 HAS_HA_VOICE=1 HAS_SOUND_PLAYER=1
    HAS_HA_MEDIA_PLAYER=1 HAS_HOME_ASSISTANT=1 TEST_HEAP_CAPS_ALLOCATOR=1)
target_compile_options(test_ha_media_player PRIVATE
    -Wno-narrowing # Host unsigned long is wider than Arduino millis().
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h")

add_host_legacy_test(test_binding_value
    SOURCES test_binding_value.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
        ${PROJECT_SOURCE_DIR}/src/app/external_data_config.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_EXTERNAL_DATA=1 HAS_DISPLAY=1 HAS_PSRAM=1 HAS_MCP=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h
    OPTIONS -Wno-deprecated-declarations)

add_host_legacy_test(test_ha_service_delivery
    SOURCES test_ha_service_delivery.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_service_delivery.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_MCP=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_mcp_press_button
    SOURCES test_mcp_press_button.cpp ${PROJECT_SOURCE_DIR}/src/app/mcp_press_button.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_MCP=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_expr_binding
    SOURCES test_expr_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
        stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
    LIBRARIES m
)

add_host_legacy_test(test_binding_template
    SOURCES test_binding_template.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp stubs.cpp
    DEFINITIONS ESP_PLATFORM=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
    LIBRARIES m
)

add_host_legacy_test(test_runtime_variables
    SOURCES test_runtime_variables.cpp ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
    DEFINITIONS TEST_HEAP_CAPS_ALLOCATOR
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_host_legacy_test(test_runtime_variables_no_psram
    SOURCES test_runtime_variables.cpp ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
    DEFINITIONS HAS_PSRAM=0
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_library(check_runtime_variables_disabled OBJECT
    ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
    ${PROJECT_SOURCE_DIR}/src/app/var_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
)
target_compile_definitions(check_runtime_variables_disabled PRIVATE HAS_DISPLAY=0 HAS_BUTTON=0)
target_compile_options(check_runtime_variables_disabled PRIVATE -Wall -Wextra -Werror)
add_test(NAME check_runtime_variables_disabled
    COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target check_runtime_variables_disabled)

add_host_legacy_test(test_binding_schema
    SOURCES test_binding_schema.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_schema.cpp
        stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)

add_host_legacy_test(test_music_catalog
    SOURCES test_music_catalog.cpp
        ${PROJECT_SOURCE_DIR}/src/app/music_catalog.cpp
        ${PROJECT_SOURCE_DIR}/src/app/mp3_metadata.cpp
)

add_host_gtest(test_image_library
    test_image_library.cpp
    ${PROJECT_SOURCE_DIR}/src/app/image_library.cpp
)

add_host_gtest(test_file_manager
    test_file_manager.cpp
    ${PROJECT_SOURCE_DIR}/src/app/file_manager.cpp
    ${PROJECT_SOURCE_DIR}/src/app/file_manager_worker.cpp
    ${PROJECT_SOURCE_DIR}/src/app/image_library.cpp
    ${PROJECT_SOURCE_DIR}/src/app/font_store.cpp
    ${PROJECT_SOURCE_DIR}/src/app/sound_store.cpp
    ${PROJECT_SOURCE_DIR}/src/app/music_catalog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/mp3_metadata.cpp
)
target_include_directories(test_file_manager BEFORE PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/file_manager_overrides
    ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides)
target_compile_definitions(test_file_manager PRIVATE HAS_FILESYSTEM=1 USE_SD_STORAGE=0
    HAS_STORAGE_BROWSER=1 HAS_IMAGE_LIBRARY=1 HAS_SOUND_PLAYER=1 HAS_AUDIO=1 HAS_TTF_FONTS=1 HAS_CAMERA=1
    TEST_HEAP_CAPS_ALLOCATOR=1 OTA_ACTIVITY_HOST_TEST=1)
target_compile_options(test_file_manager PRIVATE
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/file_manager_overrides/host.h")

add_host_legacy_test(test_file_manager_routes
    SOURCES test_file_manager_routes.cpp ${PROJECT_SOURCE_DIR}/src/app/web_portal_file_manager.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/file_manager_route_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_FILESYSTEM=1 HAS_STORAGE_BROWSER=0
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/font_portal_overrides.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)

add_host_legacy_test(test_music_binding
    SOURCES test_music_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/music_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_MCP=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)

add_host_legacy_test(test_pad_binding
    SOURCES test_pad_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
        stubs.cpp
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
    LIBRARIES m
)

add_host_legacy_test(test_label_style
    SOURCES test_label_style.cpp ${PROJECT_SOURCE_DIR}/src/app/label_style.cpp stubs.cpp
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
    LIBRARIES m
)

add_host_legacy_test(test_widget_common
    SOURCES test_widget_common.cpp
    LIBRARIES m
)

add_host_legacy_test(test_minimp3_scratch
    SOURCES test_minimp3_scratch.cpp
    LIBRARIES m
)

add_host_legacy_test(test_audio_resampler
    SOURCES test_audio_resampler.cpp
)

add_host_legacy_test(test_tone_alert_overlay
    SOURCES test_tone_alert_overlay.cpp
    LIBRARIES m
)

add_host_legacy_test(test_key_sequence
    SOURCES test_key_sequence.cpp ${PROJECT_SOURCE_DIR}/src/app/key_sequence.cpp
        ${PROJECT_SOURCE_DIR}/src/app/key_sequence_executor.cpp
)
add_host_command_test(check_keyboard_transport_cpp11
    ${CMAKE_CXX_COMPILER} -std=c++11 -pedantic-errors -Wall -Wextra -Werror
    -include ${PROJECT_SOURCE_DIR}/src/app/keyboard_transport.h -x c++ -fsyntax-only /dev/null
)

add_host_legacy_test(test_ble_hid
    SOURCES test_ble_hid.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/ble_hid_overrides ${HOST_ARDUINOJSON_DIR}
    LIBRARIES GTest::gtest_main
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)

add_host_legacy_test(test_bthome_nimble_broadcast
    SOURCES test_ble_hid.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/ble_hid_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_BLE=1 HAS_BLE_HID=0 BLE_BACKEND=1
    LIBRARIES GTest::gtest_main
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)

foreach(backend 0 1)
    add_host_legacy_test(test_ble_telemetry_${backend}
        SOURCES test_ble_telemetry.cpp
        INCLUDES ${PROJECT_SOURCE_DIR}/tests/ble_hid_overrides
        DEFINITIONS HAS_BLE=1 HAS_BLE_HID=0 BLE_BACKEND=${backend}
        LIBRARIES GTest::gtest_main
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    )
endforeach()

add_host_command_test(test_ble_build_profiles
    bash ${PROJECT_SOURCE_DIR}/tests/test_ble_build_profiles.sh ${CMAKE_CXX_COMPILER}
)

foreach(transport IN ITEMS both usb ble none)
    if(transport STREQUAL "usb" OR transport STREQUAL "both")
        set(test_usb_transport 1)
    else()
        set(test_usb_transport 0)
    endif()
    if(transport STREQUAL "ble" OR transport STREQUAL "both")
        set(test_ble_transport 1)
    else()
        set(test_ble_transport 0)
    endif()
    add_host_legacy_test(test_key_action_${transport}
        SOURCES test_key_action_transport.cpp ${PROJECT_SOURCE_DIR}/src/app/key_sequence.cpp
            ${PROJECT_SOURCE_DIR}/src/app/key_sequence_executor.cpp
        INCLUDES ${HOST_ARDUINOJSON_DIR}
        DEFINITIONS ARDUINO=1 TEST_USB_TRANSPORT=${test_usb_transport} TEST_BLE_TRANSPORT=${test_ble_transport}
            ARDUINOJSON_ENABLE_PROGMEM=0 ARDUINOJSON_ENABLE_ARDUINO_STRING=0
            ARDUINOJSON_ENABLE_ARDUINO_STREAM=0 ARDUINOJSON_ENABLE_ARDUINO_PRINT=0
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        OPTIONS -Wno-deprecated-declarations
    )
endforeach()

set(ACTION_TEST_SOURCES
    ${PROJECT_SOURCE_DIR}/src/app/actions.cpp ${PROJECT_SOURCE_DIR}/src/app/music_command.cpp
    ${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp ${PROJECT_SOURCE_DIR}/src/app/action_list.cpp
    ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_cycle.cpp
    ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
    ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp ${PROJECT_SOURCE_DIR}/src/app/action_validate.cpp stubs.cpp
)

add_host_legacy_test(test_action_parse
    SOURCES test_action_parse.cpp ${ACTION_TEST_SOURCES} ${PROJECT_SOURCE_DIR}/src/app/action_catalog.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS ALARM_ENABLED=1 HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_TOUCH=1 HAS_HA_VOICE=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_host_legacy_test(test_action_parse_ha
    SOURCES test_action_parse.cpp ${ACTION_TEST_SOURCES} ${PROJECT_SOURCE_DIR}/src/app/action_catalog.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS ALARM_ENABLED=1 HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_TOUCH=1 HAS_HOME_ASSISTANT=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_host_legacy_test(test_action_parse_no_psram
    SOURCES test_action_parse.cpp ${ACTION_TEST_SOURCES} ${PROJECT_SOURCE_DIR}/src/app/action_catalog.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS ALARM_ENABLED=1 HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_TOUCH=1 HAS_PSRAM=0
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_host_gtest(test_list_navigation_action test_list_navigation_action.cpp)
target_include_directories(test_list_navigation_action PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_options(test_list_navigation_action PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
add_host_legacy_test(test_action_parse_voice_notes
    SOURCES test_action_parse.cpp ${ACTION_TEST_SOURCES} ${PROJECT_SOURCE_DIR}/src/app/action_catalog.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS ALARM_ENABLED=1 HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_TOUCH=1 HAS_VOICE_NOTES=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles/LittleFS.h
)
add_host_legacy_test(test_action_parse_alarm_disabled
    SOURCES test_action_parse.cpp ${ACTION_TEST_SOURCES} ${PROJECT_SOURCE_DIR}/src/app/action_catalog.cpp
        ${PROJECT_SOURCE_DIR}/src/app/alarm_manager.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS ALARM_ENABLED=0 HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_TOUCH=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_action_bindings
    SOURCES test_action_bindings.cpp ${ACTION_TEST_SOURCES}
        ${PROJECT_SOURCE_DIR}/src/app/binding_sources.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
        ${PROJECT_SOURCE_DIR}/src/app/music_analysis.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR} ${PROJECT_SOURCE_DIR}/tests/audio_input_overrides
    DEFINITIONS HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_MUSIC_ANALYSIS=1 HAS_HOME_ASSISTANT=1 AUDIO_SAMPLE_RATE=48000
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/freertos/portmacro.h
    LIBRARIES m
)
foreach(runtime_profile display headless headless_no_psram coffee darkroom shutter relay stopwatch sticky)
if(runtime_profile STREQUAL "headless_no_psram")
    set(runtime_board headless)
elseif(runtime_profile STREQUAL "coffee" OR runtime_profile STREQUAL "darkroom" OR runtime_profile STREQUAL "shutter" OR runtime_profile STREQUAL "relay" OR runtime_profile STREQUAL "stopwatch" OR runtime_profile STREQUAL "sticky")
    set(runtime_board display)
else()
    set(runtime_board ${runtime_profile})
endif()
add_host_legacy_test(test_runtime_variable_actions_${runtime_profile}
    SOURCES test_runtime_variable_actions.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_dispatch.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_list.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
        ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
        ${PROJECT_SOURCE_DIR}/src/app/var_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/actions/set_var_action.cpp
        stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR}
    OPTIONS -Wno-deprecated-declarations -pthread
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
        ${PROJECT_SOURCE_DIR}/tests/runtime_variable_action_overrides/${runtime_board}_board_config.h
    LIBRARIES pthread m
)
if(runtime_profile STREQUAL "headless_no_psram")
    target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE HAS_PSRAM=0)
endif()
if(runtime_profile STREQUAL "headless")
    target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE HAS_HOME_ASSISTANT=1)
endif()
if(runtime_profile STREQUAL "display" OR runtime_profile STREQUAL "coffee" OR runtime_profile STREQUAL "darkroom" OR runtime_profile STREQUAL "shutter" OR runtime_profile STREQUAL "relay" OR runtime_profile STREQUAL "stopwatch" OR runtime_profile STREQUAL "sticky")
    target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE ALARM_ENABLED=1 HAS_VOICE_NOTES=1 HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_CAMERA=1 HAS_MCP=1)
    target_sources(test_runtime_variable_actions_${runtime_profile} PRIVATE
        ${PROJECT_SOURCE_DIR}/src/app/mcp_press_button.cpp
        ${PROJECT_SOURCE_DIR}/src/app/ha_service_delivery.cpp
        ${PROJECT_SOURCE_DIR}/src/app/music_command.cpp
        ${PROJECT_SOURCE_DIR}/src/app/actions/voice_note_record_action.cpp
        ${PROJECT_SOURCE_DIR}/src/app/actions/voice_note_process_action.cpp
        ${PROJECT_SOURCE_DIR}/src/app/actions/voice_note_load_action.cpp
        ${PROJECT_SOURCE_DIR}/src/app/actions/voice_note_delete_action.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source.cpp
        ${PROJECT_SOURCE_DIR}/src/app/item_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/item_binding_scheme.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp)
    target_include_directories(test_runtime_variable_actions_${runtime_profile} BEFORE PRIVATE
        ${PROJECT_SOURCE_DIR}/tests/list_source_overrides)
    if(runtime_profile MATCHES "^(coffee|darkroom|shutter)$")
        target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE TEST_SPECIALIZED_MCP_BRIDGE=1)
        target_sources(test_runtime_variable_actions_${runtime_profile} PRIVATE
            test_shutter_mcp_bridge.cpp
            ${PROJECT_SOURCE_DIR}/src/app/main_loop_bridge.cpp)
        target_compile_options(test_runtime_variable_actions_${runtime_profile} PRIVATE -ffunction-sections -fdata-sections)
        # Preserve the voice-note enqueue fake; synchronous MCP dispatch uses the real bridge.
        target_link_options(test_runtime_variable_actions_${runtime_profile} PRIVATE
            -Wl,--wrap=_Z19loop_bridge_enqueuePFvPKvPbPcmES0_m
            -Wl,--wrap=_Z23loop_bridge_is_consumerv)
    endif()
    if(runtime_profile STREQUAL "shutter" OR runtime_profile STREQUAL "relay")
        target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE HAS_FILESYSTEM=1)
        target_compile_options(test_runtime_variable_actions_${runtime_profile} PRIVATE
            -Wno-unused-parameter
            "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides/LittleFS.h"
            "SHELL:-idirafter ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides")
    else()
        target_compile_options(test_runtime_variable_actions_${runtime_profile} PRIVATE
            "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles/LittleFS.h")
    endif()
    if(runtime_profile STREQUAL "darkroom" OR runtime_profile STREQUAL "relay")
        target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE IS_DARKROOM_TIMER=1)
        if(runtime_profile STREQUAL "relay")
            target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE TEST_RELAY_HOST=1)
            target_include_directories(test_runtime_variable_actions_${runtime_profile} BEFORE PRIVATE
                ${PROJECT_SOURCE_DIR}/tests/relay_test_overrides)
        endif()
        target_sources(test_runtime_variable_actions_${runtime_profile} PRIVATE
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/shelly_actions.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/print_log_actions.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/expose_actions.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/test_strip_actions.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/meter_actions.cpp)
    elseif(runtime_profile STREQUAL "shutter")
        target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE TEST_SHUTTER_OPERATIONS=1
            SCREEN_HISTORY_MAX=8 MAX_SCREENS=32)
        target_sources(test_runtime_variable_actions_${runtime_profile} PRIVATE
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester/shutter_actions.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester/shutter_session_actions.cpp)
    elseif(runtime_profile STREQUAL "stopwatch")
        target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE
            TEST_STOPWATCH_OPERATIONS=1 STOPWATCH_CHARGING_MODE=1)
        target_sources(test_runtime_variable_actions_${runtime_profile} PRIVATE
            ${PROJECT_SOURCE_DIR}/src/boards/m5stack-stopwatch/stopwatch_actions.cpp)
    elseif(runtime_profile STREQUAL "sticky")
        target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE TEST_STICKY_OPERATIONS=1)
        target_sources(test_runtime_variable_actions_${runtime_profile} PRIVATE
            ${PROJECT_SOURCE_DIR}/src/boards/reterminal-sticky-interactive/sticky_actions.cpp)
    elseif(runtime_profile STREQUAL "coffee")
        target_compile_definitions(test_runtime_variable_actions_${runtime_profile} PRIVATE IS_COFFEE_SCALE=1 HAS_SCALE=1)
        target_include_directories(test_runtime_variable_actions_${runtime_profile} PRIVATE
            ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles)
        target_sources(test_runtime_variable_actions_${runtime_profile} PRIVATE
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/scale_actions.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew_actions.cpp)
    endif()
endif()
endforeach()

add_library(test_ha_event_action_hardware OBJECT ${PROJECT_SOURCE_DIR}/src/app/actions/ha_event_action.cpp)
target_include_directories(test_ha_event_action_hardware PRIVATE
    ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/src/app ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_ha_event_action_hardware PRIVATE ARDUINO=10819 HAS_HOME_ASSISTANT=1 HAS_PSRAM=1
    ARDUINOJSON_ENABLE_ARDUINO_STRING=0 ARDUINOJSON_ENABLE_ARDUINO_STREAM=0
    ARDUINOJSON_ENABLE_ARDUINO_PRINT=0 ARDUINOJSON_ENABLE_PROGMEM=0)
target_compile_options(test_ha_event_action_hardware PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h")
target_sources(test_runtime_variable_actions_display PRIVATE $<TARGET_OBJECTS:test_ha_event_action_hardware>)
target_compile_definitions(test_runtime_variable_actions_display PRIVATE TEST_HA_EVENTS=1)

add_library(test_mcp_direct_control_actions OBJECT
    ${PROJECT_SOURCE_DIR}/src/app/actions/volume_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/visual_alert_action.cpp)
target_include_directories(test_mcp_direct_control_actions PRIVATE
    ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/src/app ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_mcp_direct_control_actions PRIVATE
    ARDUINO=10819 HAS_AUDIO=1 HAS_PSRAM=0
    ARDUINOJSON_ENABLE_ARDUINO_STRING=0 ARDUINOJSON_ENABLE_ARDUINO_STREAM=0
    ARDUINOJSON_ENABLE_ARDUINO_PRINT=0 ARDUINOJSON_ENABLE_PROGMEM=0)
target_compile_options(test_mcp_direct_control_actions PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/runtime_variable_action_overrides/display_board_config.h")
add_host_legacy_test(test_mcp_direct_controls
    SOURCES test_mcp_direct_controls.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_dispatch.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_run_context.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
        ${PROJECT_SOURCE_DIR}/src/app/var_binding.cpp
        $<TARGET_OBJECTS:test_mcp_direct_control_actions>
        stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR} ${PROJECT_SOURCE_DIR}/tests/list_source_overrides
    DEFINITIONS HAS_MCP=1 HAS_AUDIO=1 HAS_PSRAM=0 MIN_USER_BRIGHTNESS=5
        ARDUINOJSON_ENABLE_ARDUINO_STRING=0 ARDUINOJSON_ENABLE_ARDUINO_STREAM=0
        ARDUINOJSON_ENABLE_ARDUINO_PRINT=0 ARDUINOJSON_ENABLE_PROGMEM=0
    OPTIONS -Wno-deprecated-declarations -Wno-unused-function -Wno-unused-variable -ffunction-sections -fdata-sections -pthread
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
        ${PROJECT_SOURCE_DIR}/tests/runtime_variable_action_overrides/display_board_config.h
    LIBRARIES pthread m
)
target_link_options(test_mcp_direct_controls PRIVATE -Wl,--gc-sections)
add_library(test_action_operations_hardware OBJECT
    ${PROJECT_SOURCE_DIR}/src/app/actions/ha_service_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/screen_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/back_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/music_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/camera_capture_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/timer_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/system_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/brightness_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/volume_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/save_brightness_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/save_volume_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/key_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/mouse_button_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/gamepad_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/ble_pair_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/notify_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/confirm_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/visual_alert_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/display_refresh_action.cpp
    ${PROJECT_SOURCE_DIR}/src/app/actions/delay_action.cpp)
set_property(SOURCE ${PROJECT_SOURCE_DIR}/src/app/actions/confirm_action.cpp
    APPEND PROPERTY COMPILE_DEFINITIONS HAS_TOUCH=1)
set_property(SOURCE ${PROJECT_SOURCE_DIR}/src/app/actions/display_refresh_action.cpp
    APPEND PROPERTY COMPILE_DEFINITIONS HAS_LVGL_EPAPER=1 HAS_EPAPER_GRAYSCALE=1
        EPAPER_DEFAULT_VCOM_MV=0 EPAPER_RENDER_MODE_BW=0 EPAPER_RENDER_MODE_GRAYSCALE=1)
target_include_directories(test_action_operations_hardware PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/list_source_overrides ${HOST_ARDUINOJSON_DIR}
    ${HOST_LVGL_DIR} ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/src/app)
target_compile_definitions(test_action_operations_hardware PRIVATE
    ARDUINO=10819 ARDUINOJSON_ENABLE_ARDUINO_STRING=0 ARDUINOJSON_ENABLE_ARDUINO_STREAM=0
    ARDUINOJSON_ENABLE_ARDUINO_PRINT=0 ARDUINOJSON_ENABLE_PROGMEM=0
    HAS_MCP=1 HAS_VOICE_NOTES=1 HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_CAMERA=1 SCREEN_HISTORY_MAX=8 MAX_SCREENS=32 MIN_USER_BRIGHTNESS=5)
target_compile_options(test_action_operations_hardware PRIVATE -Wno-deprecated-declarations -ffunction-sections -fdata-sections
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/runtime_variable_action_overrides/display_board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles/LittleFS.h")
target_sources(test_runtime_variable_actions_display PRIVATE $<TARGET_OBJECTS:test_action_operations_hardware>)
target_sources(test_runtime_variable_actions_coffee PRIVATE $<TARGET_OBJECTS:test_action_operations_hardware>)
target_sources(test_runtime_variable_actions_darkroom PRIVATE $<TARGET_OBJECTS:test_action_operations_hardware>)
target_sources(test_runtime_variable_actions_shutter PRIVATE $<TARGET_OBJECTS:test_action_operations_hardware>)
target_sources(test_runtime_variable_actions_relay PRIVATE $<TARGET_OBJECTS:test_action_operations_hardware>)
target_sources(test_runtime_variable_actions_stopwatch PRIVATE $<TARGET_OBJECTS:test_action_operations_hardware>)
target_sources(test_runtime_variable_actions_sticky PRIVATE $<TARGET_OBJECTS:test_action_operations_hardware>)
target_link_options(test_runtime_variable_actions_display PRIVATE -Wl,--gc-sections)
target_link_options(test_runtime_variable_actions_coffee PRIVATE -Wl,--gc-sections)
target_link_options(test_runtime_variable_actions_darkroom PRIVATE -Wl,--gc-sections)
target_link_options(test_runtime_variable_actions_shutter PRIVATE -Wl,--gc-sections)
target_link_options(test_runtime_variable_actions_relay PRIVATE -Wl,--gc-sections)
target_link_options(test_runtime_variable_actions_stopwatch PRIVATE -Wl,--gc-sections)
target_link_options(test_runtime_variable_actions_sticky PRIVATE -Wl,--gc-sections)
add_host_legacy_test(test_action_continuation
    SOURCES test_action_continuation.cpp ${PROJECT_SOURCE_DIR}/src/app/action_list.cpp ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
    DEFINITIONS HAS_AUTO_SHUTDOWN=1 TEST_HEAP_CAPS_ALLOCATOR=1
)
add_host_legacy_test(test_action_continuation_no_psram
    SOURCES test_action_continuation.cpp ${PROJECT_SOURCE_DIR}/src/app/action_list.cpp ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
    DEFINITIONS HAS_AUTO_SHUTDOWN=1 HAS_PSRAM=0
)
add_host_legacy_test(test_action_registry_value_field
    SOURCES test_action_registry_value_field.cpp ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_storage.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HOST_LOG_CAPTURE=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
    LIBRARIES m
)
add_host_legacy_test(test_action_sizes
    SOURCES test_action_sizes.cpp stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    OPTIONS -Wno-unused
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_host_legacy_test(test_pad_confirmation
    SOURCES test_pad_confirmation.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_validate.cpp ${PROJECT_SOURCE_DIR}/src/app/action_validate.cpp ${PROJECT_SOURCE_DIR}/src/app/image_library.cpp stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_IMAGE_LIBRARY=1 HAS_MCP=1 TEST_HEAP_CAPS_ALLOCATOR=1
        HAS_IMAGE_FETCH=1 HAS_NATIVE_EXTENSIONS=0 DISPLAY_WIDTH=480 DISPLAY_HEIGHT=320
    OPTIONS -Wno-deprecated-declarations -Wno-unused-function -Wno-unused-variable
        -ffunction-sections -fdata-sections
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
target_link_options(test_pad_confirmation PRIVATE -Wl,--gc-sections)
add_host_legacy_test(test_camera_capture_action
    SOURCES test_camera_capture_action.cpp ${PROJECT_SOURCE_DIR}/src/app/action_catalog.cpp ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp ${PROJECT_SOURCE_DIR}/src/app/action_validate.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp stubs.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_CAMERA=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_host_legacy_test(test_pad_cycle SOURCES test_pad_cycle.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_cycle.cpp PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_pad_config_dynamic_layout SOURCES test_pad_config_dynamic_layout.cpp PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h)

foreach(sd 0 1)
  add_host_legacy_test(test_welcome_pad_${sd}
    SOURCES test_welcome_pad.cpp ${PROJECT_SOURCE_DIR}/src/app/welcome_pad.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/font_store_overrides ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR}
    DEFINITIONS HAS_FILESYSTEM=1 USE_SD_STORAGE=${sd} HAS_AUTO_SHUTDOWN=${sd} PROGMEM=
        MAX_GRID_COLS=5 MAX_GRID_ROWS=5
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/log_manager.h
  )
endforeach()
add_host_gtest(test_option_selector_config test_option_selector_config.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widgets/option_selector_config.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widgets/state_icon_config.cpp)
add_executable(test_option_selector_config_monochrome test_option_selector_config.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widgets/option_selector_config.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widgets/state_icon_config.cpp)
target_compile_features(test_option_selector_config_monochrome PRIVATE cxx_std_17)
target_compile_options(test_option_selector_config_monochrome PRIVATE -Wall -Wextra -Werror)
target_include_directories(test_option_selector_config_monochrome PRIVATE
    ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(test_option_selector_config_monochrome PRIVATE GTest::gtest_main)
gtest_discover_tests(test_option_selector_config_monochrome TEST_PREFIX "Monochrome.")
foreach(option_selector_target test_option_selector_config test_option_selector_config_monochrome)
target_include_directories(${option_selector_target} PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(${option_selector_target} PRIVATE TEST_HEAP_CAPS_ALLOCATOR=1 HAS_STATE_ICON_WIDGET=1)
target_compile_options(${option_selector_target} PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h")
endforeach()
target_compile_definitions(test_option_selector_config_monochrome PRIVATE APPEARANCE_PROFILE=APPEARANCE_PROFILE_MONOCHROME)
add_host_gtest(test_state_icon_widget test_state_icon_widget.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp stubs.cpp)
target_include_directories(test_state_icon_widget PRIVATE ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_state_icon_widget PRIVATE HAS_STATE_ICON_WIDGET=1 HAS_MCP=1 TEST_HEAP_CAPS_ALLOCATOR=1)
target_compile_options(test_state_icon_widget PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
target_link_libraries(test_state_icon_widget PRIVATE host_lvgl m)
add_host_legacy_test(test_pad_overlay_input
    SOURCES test_pad_overlay_input.cpp
    INCLUDES ${HOST_LVGL_DIR}
    LIBRARIES host_lvgl
)
add_host_legacy_test(test_pad_background
    SOURCES test_pad_background.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_background.cpp
    INCLUDES ${HOST_LVGL_DIR}
    DEFINITIONS HAS_IMAGE_LIBRARY=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES host_lvgl
)
add_host_legacy_test(test_parse_hex_color SOURCES test_parse_hex_color.cpp PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_wifi_reconnect SOURCES test_wifi_reconnect.cpp ${PROJECT_SOURCE_DIR}/src/app/wifi_reconnect.cpp)
add_host_legacy_test(test_screen_saver_schedule SOURCES test_screen_saver_schedule.cpp)
add_host_legacy_test(test_component_registry SOURCES test_component_registry.cpp ${PROJECT_SOURCE_DIR}/src/app/component_registry.cpp stubs.cpp PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_command_test(test_portal_asset_cache bash ${PROJECT_SOURCE_DIR}/tests/test_portal_asset_cache.sh)

add_host_legacy_test(test_timer_binding_target
    SOURCES test_timer_binding_target.cpp ${PROJECT_SOURCE_DIR}/src/app/timer_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/timer_engine.cpp ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp ${PROJECT_SOURCE_DIR}/src/app/action_storage.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp stubs.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR}
    DEFINITIONS DEFAULT_PIXEL_SHIFT_DISTANCE=4
    OPTIONS -ffunction-sections -fdata-sections -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES host_lvgl m pthread -Wl,--gc-sections
)
add_host_legacy_test(test_timer_commands
    SOURCES test_timer_commands.cpp ${PROJECT_SOURCE_DIR}/src/app/timer_command.cpp ${PROJECT_SOURCE_DIR}/src/app/timer_mcp_adapter.cpp ${PROJECT_SOURCE_DIR}/src/app/timer_engine.cpp ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp ${PROJECT_SOURCE_DIR}/src/app/action_storage.cpp stubs.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides ${HOST_ARDUINOJSON_DIR}
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES m pthread -Wl,--wrap=calloc
)
add_test(NAME test_timer_commands_pre_init_controls COMMAND test_timer_commands pre-init-controls)
add_test(NAME test_timer_commands_mutex_failure COMMAND test_timer_commands mutex-failure)
add_test(NAME test_timer_commands_allocation_failure COMMAND test_timer_commands allocation-failure)
add_host_legacy_test(test_timer_config
    SOURCES test_timer_config.cpp ${PROJECT_SOURCE_DIR}/src/app/timer_config.cpp ${PROJECT_SOURCE_DIR}/src/app/boot_actions.cpp ${PROJECT_SOURCE_DIR}/src/app/swipe_config.cpp ${PROJECT_SOURCE_DIR}/src/app/camera_motion_actions.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_remote_actions.cpp ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp
        ${PROJECT_SOURCE_DIR}/src/app/actions.cpp ${PROJECT_SOURCE_DIR}/src/app/music_command.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_validate.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_cycle.cpp ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp stubs.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_FILESYSTEM=1 HAS_CAMERA=1 HAS_HOME_ASSISTANT=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/Arduino.h
    LIBRARIES m pthread
)
add_test(NAME test_timer_config_config_mutex_failure COMMAND test_timer_config config-mutex-failure)
add_test(NAME test_timer_config_save_mutex_failure COMMAND test_timer_config save-mutex-failure)
add_host_legacy_test(test_alarm_manager
    SOURCES test_alarm_manager.cpp ${PROJECT_SOURCE_DIR}/src/app/alarm_manager.cpp
        ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp
        ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
        ${PROJECT_SOURCE_DIR}/src/app/actions.cpp ${PROJECT_SOURCE_DIR}/src/app/music_command.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp ${PROJECT_SOURCE_DIR}/src/app/action_validate.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_cycle.cpp ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp stubs.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS ALARM_ENABLED=1 HOST_LOG_CAPTURE=1 HAS_FILESYSTEM=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/Arduino.h
    LIBRARIES m pthread -Wl,--wrap=calloc)
add_test(NAME test_alarm_manager_allocation_failure COMMAND test_alarm_manager allocation-failure)
add_host_command_test(test_static_state python3 ${PROJECT_SOURCE_DIR}/tests/test_static_state.py)
add_host_legacy_test(test_timer_format SOURCES test_timer_format.cpp ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp ${PROJECT_SOURCE_DIR}/src/app/action_storage.cpp stubs.cpp INCLUDES ${HOST_ARDUINOJSON_DIR} PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h)
add_host_legacy_test(test_sound_player_loop
    SOURCES test_sound_player_loop.cpp ${PROJECT_SOURCE_DIR}/src/app/audio_byte_stream.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/timer_test_overrides
    DEFINITIONS HAS_AUDIO=1 HAS_SOUND_PLAYER=1 HAS_FILESYSTEM=1 HAS_HA_VOICE=1 AUDIO_SAMPLE_RATE=48000
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES m)

foreach(audio_profile IN ITEMS disabled beep mp3 mp3_no_voice mp3_media_player voice_text_only)
    set(profile_audio 1)
    set(profile_mp3 0)
    set(profile_voice 0)
    set(profile_media 0)
    if(audio_profile STREQUAL "disabled")
        set(profile_audio 0)
    elseif(audio_profile STREQUAL "mp3")
        set(profile_mp3 1)
        set(profile_voice 1)
        set(profile_media 1)
    elseif(audio_profile STREQUAL "mp3_no_voice")
        set(profile_mp3 1)
    elseif(audio_profile STREQUAL "mp3_media_player")
        # Speaker-only playback: streaming without voice or a microphone.
        set(profile_mp3 1)
        set(profile_media 1)
    elseif(audio_profile STREQUAL "voice_text_only")
        # Assist microphone streaming does not require MP3 playback hardware.
        set(profile_voice 1)
    endif()
    add_host_legacy_test(test_audio_worker_${audio_profile}
        SOURCES test_audio_worker.cpp ${PROJECT_SOURCE_DIR}/src/app/music_transport.cpp ${PROJECT_SOURCE_DIR}/src/app/music_catalog.cpp
            ${PROJECT_SOURCE_DIR}/src/app/audio_byte_stream.cpp
        INCLUDES ${PROJECT_SOURCE_DIR}/tests/audio_worker_overrides ${HOST_ARDUINOJSON_DIR}
        DEFINITIONS HAS_AUDIO=${profile_audio} HAS_SOUND_PLAYER=${profile_mp3} HAS_HA_VOICE=${profile_voice} HAS_HA_MEDIA_PLAYER=${profile_media} HAS_MUSIC_ANALYSIS=0 AUDIO_SAMPLE_RATE=48000 AUDIO_DMA_DESC_NUM=6 AUDIO_DMA_FRAME_NUM=512 AUDIO_TASK_STACK_SIZE=16384
            $<$<BOOL:${profile_media}>:TEST_HEAP_CAPS_ALLOCATOR>
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/Arduino.h
        LIBRARIES m)
endforeach()

add_host_legacy_test(test_shutter_curtain_stats SOURCES test_shutter_curtain_stats.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester/shutter_curtain_stats.cpp INCLUDES ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester LIBRARIES m)
add_host_legacy_test(test_shutter_capture SOURCES test_shutter_capture.cpp INCLUDES ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester DEFINITIONS IS_SHUTTER_TESTER=true PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h)
add_host_legacy_test(test_shutter_measure SOURCES test_shutter_measure.cpp stubs.cpp INCLUDES ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester DEFINITIONS IS_SHUTTER_TESTER=true PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h LIBRARIES m)
add_host_legacy_test(test_shutter_measure_no_csv SOURCES test_shutter_measure.cpp stubs.cpp INCLUDES ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester DEFINITIONS IS_SHUTTER_TESTER=true LOG_SHUTTER_CSV=0 PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h LIBRARIES m)
add_host_legacy_test(test_shutter_binding SOURCES test_shutter_binding.cpp stubs.cpp INCLUDES ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester DEFINITIONS HAS_DISPLAY=true IS_SHUTTER_TESTER=true PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h LIBRARIES m)
add_host_legacy_test(test_shutter_session SOURCES test_shutter_session.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester/shutter_session.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester/shutter_curtain_stats.cpp stubs.cpp INCLUDES ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester ${HOST_ARDUINOJSON_DIR} DEFINITIONS IS_SHUTTER_TESTER=true HAS_FILESYSTEM=1 OPTIONS -Wno-deprecated-declarations -pthread PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h LIBRARIES pthread m)
set(LIST_SOURCE_TEST_SOURCES test_list_source.cpp stubs.cpp ${PROJECT_SOURCE_DIR}/src/app/list_source.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source_service.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source_voice_notes.cpp
        ${PROJECT_SOURCE_DIR}/src/app/widgets/list_config.cpp
        ${PROJECT_SOURCE_DIR}/src/app/lvgl_heap.cpp
        ${PROJECT_SOURCE_DIR}/src/app/item_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/item_binding_scheme.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp
        ${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp)
add_host_legacy_test(test_list_source
    SOURCES ${LIST_SOURCE_TEST_SOURCES} ${PROJECT_SOURCE_DIR}/src/app/pad_validate.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/list_source_overrides ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR}
    DEFINITIONS HAS_VOICE_NOTES=1 LV_CONF_SKIP=1 LIST_TEST_BUTTON_DEFAULTS=1 TEST_PAD_RECOVERY=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/Arduino.h
    OPTIONS -Wno-deprecated-declarations -ffunction-sections -fdata-sections
    LIBRARIES GTest::gtest_main m pthread)
target_link_options(test_list_source PRIVATE -Wl,--gc-sections)
add_host_legacy_test(test_list_source_health
    SOURCES ${LIST_SOURCE_TEST_SOURCES} ${PROJECT_SOURCE_DIR}/src/app/list_source_health.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/list_source_overrides ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR}
        ${PROJECT_SOURCE_DIR}/src
    DEFINITIONS HAS_VOICE_NOTES=1 HAS_AUDIO=1 TEST_LIST_SOURCE_HEALTH=1 LV_CONF_SKIP=1 LIST_TEST_BUTTON_DEFAULTS=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/Arduino.h
        ${PROJECT_SOURCE_DIR}/tests/list_source_overrides/health_platform.h
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES GTest::gtest_main m pthread)
set(LIST_WIDGET_TEST_SOURCES ${LIST_SOURCE_TEST_SOURCES})
list(REMOVE_ITEM LIST_WIDGET_TEST_SOURCES test_list_source.cpp
    ${PROJECT_SOURCE_DIR}/src/app/list_source_voice_notes.cpp
    ${PROJECT_SOURCE_DIR}/src/app/lvgl_heap.cpp)
add_host_gtest(test_list_widget test_list_widget.cpp ${LIST_WIDGET_TEST_SOURCES}
    ${PROJECT_SOURCE_DIR}/src/app/label_style.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp
    ${PROJECT_SOURCE_DIR}/src/app/event_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/widgets/option_selector_config.cpp)
target_include_directories(test_list_widget PRIVATE ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR})
target_compile_definitions(test_list_widget PRIVATE LIST_TEST_BUTTON_DEFAULTS=1)
target_compile_options(test_list_widget PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")
target_link_libraries(test_list_widget PRIVATE host_lvgl m)

# The input fixture compiles PadScreen's intact production aggregate and executes
# screen.open/variable.set through the real action dispatcher.
set(TEMPLATE_WIDGET_TEST_SOURCES test_template_widget.cpp
    template_widget/production_pad.cpp template_widget/production_actions.cpp template_widget/host_services.cpp
    template_widget/discovery.cpp ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widgets/template_widget.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widgets/template_config.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widgets/widget.cpp
    ${PROJECT_SOURCE_DIR}/src/app/template_catalog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/font_store.cpp
    ${PROJECT_SOURCE_DIR}/src/app/template_catalog_service.cpp
    ${PROJECT_SOURCE_DIR}/src/app/storage.cpp ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp
    ${PROJECT_SOURCE_DIR}/src/app/list_source.cpp ${PROJECT_SOURCE_DIR}/src/app/list_source_service.cpp
    ${PROJECT_SOURCE_DIR}/src/app/item_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/item_binding_scheme.cpp
    ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
    ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ext_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/external_data_collection.cpp
    ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp
    ${PROJECT_SOURCE_DIR}/src/app/var_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
    ${PROJECT_SOURCE_DIR}/src/app/pad_font_cache.cpp ${PROJECT_SOURCE_DIR}/src/app/event_binding.cpp
    ${PROJECT_SOURCE_DIR}/src/app/swipe_actions.cpp ${PROJECT_SOURCE_DIR}/src/app/action_list.cpp
    ${PROJECT_SOURCE_DIR}/src/app/action_dispatch.cpp ${PROJECT_SOURCE_DIR}/src/app/action_continuation.cpp
    ${PROJECT_SOURCE_DIR}/src/app/action_run_context.cpp ${PROJECT_SOURCE_DIR}/src/app/action_registry.cpp
    ${PROJECT_SOURCE_DIR}/src/app/action_parse.cpp)
foreach(template_target test_template_widget test_template_widget_notouch test_template_widget_ttf)
add_host_gtest(${template_target} ${TEMPLATE_WIDGET_TEST_SOURCES})
target_include_directories(${template_target} BEFORE PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/template_widget ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
    ${PROJECT_SOURCE_DIR}/tests/list_source_overrides ${HOST_ARDUINOJSON_DIR}
    ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles)
target_compile_definitions(${template_target} PRIVATE TEMPLATE_CATALOG_HOST_TEST=1 OTA_ACTIVITY_HOST_TEST=1
    HAS_EXTERNAL_DATA=1
    TEST_HEAP_CAPS_ALLOCATOR=1 TEMPLATE_EXAMPLES="${PROJECT_SOURCE_DIR}/docs/samples/template-catalog.json"
    TEMPLATE_SHOWCASE="${PROJECT_SOURCE_DIR}/docs/samples/pad-launcher-timer-health.json"
    TEMPLATE_CALENDAR_STRESS="${PROJECT_SOURCE_DIR}/docs/samples/week-calendar-stress.json"
    TEMPLATE_GRAPHICS="${PROJECT_SOURCE_DIR}/docs/samples/template-graphics.json"
    TEMPLATE_WEATHER_STRESS="${PROJECT_SOURCE_DIR}/docs/samples/weather-dashboard.json")
target_compile_options(${template_target} PRIVATE -Wno-deprecated-declarations -Wno-unused-parameter
    -Wno-error=class-memaccess -Wno-error=extra -Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-variable
    -ffunction-sections -fdata-sections
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/template_widget/host.h")
target_link_options(${template_target} PRIVATE -Wl,--gc-sections)
target_link_libraries(${template_target} PRIVATE host_lvgl m pthread)
endforeach()
target_compile_definitions(test_template_widget_notouch PRIVATE HAS_TOUCH=0)
target_compile_definitions(test_template_widget_ttf PRIVATE HAS_TTF_FONTS=1 HAS_FREETYPE_FONTS=0)
add_test(NAME test_template_preview COMMAND ${CMAKE_COMMAND} -E env
    TEMPLATE_PREVIEW_RENDERER=$<TARGET_FILE:test_template_widget>
    python3 ${PROJECT_SOURCE_DIR}/tests/test_template_preview.py)

add_host_legacy_test(test_list_source_pads
    SOURCES ${LIST_SOURCE_TEST_SOURCES} ${PROJECT_SOURCE_DIR}/src/app/list_source_pads.cpp
        ${PROJECT_SOURCE_DIR}/src/app/pad_config_list.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/list_source_overrides
        ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR}
    DEFINITIONS HAS_VOICE_NOTES=1 TEST_LIST_SOURCE_PADS=1 HAS_FILESYSTEM=1 USE_SD_STORAGE=0 LIST_TEST_BUTTON_DEFAULTS=1
        ARDUINOJSON_ENABLE_ARDUINO_STRING=1 LV_CONF_SKIP=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES GTest::gtest_main m pthread)
add_host_legacy_test(test_list_source_shutter
    SOURCES test_list_source_shutter.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source_service.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester/shutter_test_scripts.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester/list_source_shutter_tests.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/list_source_overrides
        ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_FILESYSTEM=1 USE_SD_STORAGE=0 ARDUINOJSON_ENABLE_ARDUINO_STRING=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES GTest::gtest_main)
add_host_legacy_test(test_list_source_recent_brews
    SOURCES test_list_source_recent_brews.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source_service.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_log.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_history.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/list_source_recent_brews.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/list_source_overrides
        ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides
        ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS IS_COFFEE_SCALE=1 HAS_SCALE=1 HAS_FILESYSTEM=1 USE_SD_STORAGE=0
        ARDUINOJSON_ENABLE_ARDUINO_STRING=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES GTest::gtest_main m pthread)
add_host_legacy_test(test_coffee_template_registry
    SOURCES test_coffee_template_registry.cpp
        ${PROJECT_SOURCE_DIR}/src/app/storage.cpp
        ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source.cpp
        ${PROJECT_SOURCE_DIR}/src/app/list_source_service.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_templates.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_template_loader.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_template_dsl.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/list_source_templates.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/list_source_overrides
        ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides
        ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS IS_COFFEE_SCALE=1 HAS_SCALE=1 HAS_FILESYSTEM=1 USE_SD_STORAGE=0 OTA_ACTIVITY_HOST_TEST
        ARDUINOJSON_ENABLE_ARDUINO_STRING=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES GTest::gtest_main pthread)
add_host_legacy_test(test_net_activity SOURCES test_net_activity.cpp ${PROJECT_SOURCE_DIR}/src/app/net_activity.cpp)
add_host_legacy_test(test_epaper_frame_battery SOURCES test_epaper_frame_battery.cpp)
add_host_legacy_test(test_epaper_frame_media_conformance SOURCES test_epaper_frame_media_conformance.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_media_validation.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_transport_crc32.cpp LIBRARIES z)
add_host_legacy_test(test_expose_dry_down SOURCES test_expose_dry_down.cpp INCLUDES ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer DEFINITIONS IS_DARKROOM_TIMER=1 HAS_AUDIO=0 LIBRARIES m)
add_host_legacy_test(test_meter_mag SOURCES test_meter_mag.cpp INCLUDES ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer DEFINITIONS IS_DARKROOM_TIMER=1 LIBRARIES m)
add_host_legacy_test(test_print_log SOURCES test_print_log.cpp ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp INCLUDES ${PROJECT_SOURCE_DIR}/tests/print_log_overrides ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer ${HOST_ARDUINOJSON_DIR} DEFINITIONS IS_DARKROOM_TIMER=1 HAS_FILESYSTEM=1 HAS_PSRAM=1 LIBRARIES m pthread)
add_host_legacy_test(test_mcp_result_strings SOURCES test_mcp_result_strings.cpp INCLUDES ${HOST_ARDUINOJSON_DIR})
add_host_legacy_test(test_mcp_device_identity SOURCES test_mcp_device_identity.cpp ${PROJECT_SOURCE_DIR}/src/app/mcp_device_identity.cpp INCLUDES ${HOST_ARDUINOJSON_DIR} DEFINITIONS HAS_MCP=1 HAS_EXTERNAL_DATA=1 PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_json_integer SOURCES test_json_integer.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_BLE=0 HAS_BLE_HID=0 HAS_AUTO_SHUTDOWN=1 HAS_MCP=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_fs_health_littlefs SOURCES test_fs_health.cpp ${PROJECT_SOURCE_DIR}/src/app/fs_health.cpp DEFINITIONS USE_SD_STORAGE=0 PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_fs_health_sdmmc SOURCES test_fs_health.cpp ${PROJECT_SOURCE_DIR}/src/app/fs_health.cpp DEFINITIONS USE_SD_STORAGE=1 HAS_SD_CARD=1 PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_fs_health_sd_spi SOURCES test_fs_health.cpp ${PROJECT_SOURCE_DIR}/src/app/fs_health.cpp DEFINITIONS USE_SD_STORAGE=1 HAS_SD_CARD=1 SD_STORAGE_SPI=1 PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_fs_health_telemetry SOURCES test_fs_health_telemetry.cpp INCLUDES ${HOST_ARDUINOJSON_DIR} PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/board_config.h)
add_host_legacy_test(test_storage_policy_littlefs SOURCES test_storage_policy.cpp INCLUDES ${PROJECT_SOURCE_DIR}/tests/storage_policy_overrides DEFINITIONS USE_SD_STORAGE=0)
add_host_legacy_test(test_storage_policy_sdmmc SOURCES test_storage_policy.cpp INCLUDES ${PROJECT_SOURCE_DIR}/tests/storage_policy_overrides DEFINITIONS USE_SD_STORAGE=1 HAS_SD_CARD=1)
add_host_legacy_test(test_sd_storage_spi SOURCES test_sd_storage_spi.cpp ${PROJECT_SOURCE_DIR}/src/app/sd_storage.cpp ${PROJECT_SOURCE_DIR}/src/app/fs_health.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/sd_storage_spi_overrides
    DEFINITIONS HAS_FILESYSTEM=1 USE_SD_STORAGE=1 HAS_SD_CARD=1 SD_STORAGE_SPI=1 SD_SPI_CS_PIN=42 SD_SPI_SCK_PIN=43 SD_SPI_MOSI_PIN=44 SD_SPI_MISO_PIN=39 SD_SPI_FREQUENCY_HZ=25000000
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h)
add_host_legacy_test(test_sd_storage_spi_shared SOURCES test_sd_storage_spi.cpp ${PROJECT_SOURCE_DIR}/src/app/sd_storage.cpp ${PROJECT_SOURCE_DIR}/src/app/fs_health.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/sd_storage_spi_overrides
    DEFINITIONS TEST_SHARED_SD=1 HAS_FILESYSTEM=1 USE_SD_STORAGE=1 HAS_SD_CARD=1 SD_STORAGE_SPI=1 SD_SPI_CS_PIN=42 SD_SPI_SCK_PIN=43 SD_SPI_MOSI_PIN=44 SD_SPI_MISO_PIN=39 SD_SPI_FREQUENCY_HZ=25000000
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h)
add_host_legacy_test(test_factory_reset_storage SOURCES test_factory_reset_storage.cpp INCLUDES ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides OPTIONS -ffunction-sections -fdata-sections LIBRARIES -Wl,--gc-sections)
add_host_legacy_test(test_config_level_save SOURCES test_factory_reset_storage.cpp INCLUDES ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides DEFINITIONS HAS_AUDIO=1 OPTIONS -ffunction-sections -fdata-sections LIBRARIES -Wl,--gc-sections)
add_host_legacy_test(test_config_microphone_save SOURCES test_factory_reset_storage.cpp INCLUDES ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides ${HOST_ARDUINOJSON_DIR} DEFINITIONS HAS_AUDIO=1 HAS_AUDIO_INPUT=1 OPTIONS -ffunction-sections -fdata-sections LIBRARIES -Wl,--gc-sections)
foreach(profile lcd epaper epaper_backlight)
    set(config_defaults_definitions HAS_DISPLAY=1 HAS_PSRAM=1 ARDUINOJSON_ENABLE_ARDUINO_STRING=1)
    if(profile STREQUAL "lcd")
        list(APPEND config_defaults_definitions HAS_AUDIO=1 AUDIO_DEFAULT_VOLUME=40)
    else()
        list(APPEND config_defaults_definitions HAS_EPAPER_PANEL=1)
        if(profile STREQUAL "epaper_backlight")
            list(APPEND config_defaults_definitions SCREENSAVER_BACKLIGHT_ONLY=1 SCREENSAVER_DEFAULT_TIMEOUT_SECONDS=0)
        endif()
    endif()
    add_host_legacy_test(test_config_defaults_${profile}
        SOURCES test_factory_reset_storage.cpp ${PROJECT_SOURCE_DIR}/src/app/dialog_appearance.cpp
            ${PROJECT_SOURCE_DIR}/src/app/external_data_config.cpp
        INCLUDES ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides ${HOST_ARDUINOJSON_DIR}
        DEFINITIONS ${config_defaults_definitions}
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides/board_config.h
        OPTIONS -ffunction-sections -fdata-sections -Wno-deprecated-declarations
        LIBRARIES -Wl,--gc-sections)
endforeach()
add_host_legacy_test(test_factory_reset_no_filesystem SOURCES test_factory_reset_storage.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides
    DEFINITIONS HAS_FILESYSTEM=0 USE_SD_STORAGE=0
    OPTIONS -ffunction-sections -fdata-sections LIBRARIES -Wl,--gc-sections)

# Real ArduinoJson for the schema emitter; the profiles use a minimal JSON stub.
add_library(binding_schema_json OBJECT
    ${PROJECT_SOURCE_DIR}/src/app/binding_schema.cpp binding_schema_profiles/dump_json.cpp)
target_compile_features(binding_schema_json PRIVATE cxx_std_17)
target_compile_options(binding_schema_json PRIVATE -Wall -Wextra -Werror)
target_include_directories(binding_schema_json PRIVATE ${HOST_ARDUINOJSON_DIR} ${PROJECT_SOURCE_DIR}/src/app)

add_library(binding_schema_values STATIC ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp)
target_include_directories(binding_schema_values PRIVATE ${HOST_ARDUINOJSON_DIR}
    ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/src/app)
target_compile_definitions(binding_schema_values PRIVATE HAS_EXTERNAL_DATA=1 HAS_DISPLAY=1 HAS_PSRAM=1)
target_compile_options(binding_schema_values PRIVATE -Wno-deprecated-declarations)
target_link_libraries(test_pad_binding PRIVATE binding_schema_values)

function(add_binding_schema_profile name definition)
    add_host_legacy_test(test_binding_schema_${name}
        SOURCES test_binding_schema_production.cpp binding_schema_profiles/stubs.cpp
            ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp ${PROJECT_SOURCE_DIR}/src/app/binding_builtin_schemes.cpp ${PROJECT_SOURCE_DIR}/src/app/item_binding_scheme.cpp ${PROJECT_SOURCE_DIR}/src/app/event_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/health_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/timer_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/sensor_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/battery_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/battery_info.cpp
            ${PROJECT_SOURCE_DIR}/src/app/alarm_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/music_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/net_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/expr_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/pad_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/camera_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/expr_eval.cpp
            ${PROJECT_SOURCE_DIR}/src/app/time_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/time_service.cpp
            ${PROJECT_SOURCE_DIR}/src/app/config_psram.cpp
            ${PROJECT_SOURCE_DIR}/src/app/ha_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/var_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/color_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/ext_binding.cpp
            ${PROJECT_SOURCE_DIR}/src/app/runtime_variables.cpp
            $<TARGET_OBJECTS:binding_schema_json> ${ARGN}
        INCLUDES ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles ${PROJECT_SOURCE_DIR}/src
        DEFINITIONS ${definition}
        OPTIONS -Wno-unused-parameter -Wno-unused-variable -Wno-unused-function
        LIBRARIES binding_schema_values
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles/platform_stubs.h
    )
endfunction()

add_binding_schema_profile(baseline "")
add_binding_schema_profile(display_only "HAS_HOME_ASSISTANT=0")
add_binding_schema_profile(alarm_disabled "ALARM_ENABLED=0")
add_binding_schema_profile(camera BINDING_SCHEMA_PROFILE_CAMERA)
add_binding_schema_profile(full "BINDING_SCHEMA_PROFILE_FULL;HAS_VOICE_NOTES=1" ${PROJECT_SOURCE_DIR}/src/app/audio_input_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/image_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/voice_notes_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_assist_binding.cpp)
# Portal dev-server fixture for GET /api/bindings?docs=1; regenerate with
# build/host-tests/tests/test_binding_schema_full --emit-json > tools/mock-data/binding-docs.json
add_test(NAME test_binding_docs_fixture
    COMMAND sh -c "$<TARGET_FILE:test_binding_schema_full> --emit-json | diff -u tools/mock-data/binding-docs.json -")
set_tests_properties(test_binding_docs_fixture PROPERTIES WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
add_binding_schema_profile(full_no_psram "BINDING_SCHEMA_PROFILE_FULL;HAS_PSRAM=0;HAS_VOICE_NOTES=1" ${PROJECT_SOURCE_DIR}/src/app/audio_input_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/image_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/voice_notes_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/ha_assist_binding.cpp)
add_binding_schema_profile(ha_only "HAS_HOME_ASSISTANT=1")
add_binding_schema_profile(coffee BINDING_SCHEMA_PROFILE_COFFEE ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/scale_binding.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_binding.cpp)
function(add_coffee_scale_config_test target backend)
    add_host_legacy_test(${target}
       SOURCES test_coffee_scale_config_validation.cpp
           ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/coffee_scale_config_validation.cpp
           ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/coffee_scale_config.cpp
           ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/scale_hal.cpp
       INCLUDES ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides
           ${PROJECT_SOURCE_DIR}/tests
           ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides
           ${HOST_ARDUINOJSON_DIR} ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles
       DEFINITIONS IS_COFFEE_SCALE=1 HAS_SCALE=1 ${backend}=1
       OPTIONS -Wno-deprecated-declarations
       PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
           ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
       LIBRARIES pthread)
endfunction()
add_coffee_scale_config_test(test_coffee_scale_config_validation HAS_SENSOR_NAU7802)
add_coffee_scale_config_test(test_coffee_scale_config_hx711 HAS_SENSOR_HX711)
function(add_coffee_sensor_persistence_test target backend source)
    add_host_legacy_test(${target}
        SOURCES test_coffee_sensor_persistence.cpp ${source}
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/scale_hal.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/coffee_scale_config.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/coffee_scale_config_validation.cpp
            ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/sensors/scale_smoothing.cpp
        INCLUDES ${PROJECT_SOURCE_DIR}/tests/coffee_scale_overrides
            ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides
            ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides ${HOST_ARDUINOJSON_DIR}
        DEFINITIONS IS_COFFEE_SCALE=1 HAS_SCALE=1 ${backend}=1
            SENSOR_I2C_SDA=1 SENSOR_I2C_SCL=2 SENSOR_I2C_FREQUENCY=100000
            HX711_DOUT_PIN=1 HX711_SCK_PIN=2
        OPTIONS -Wno-deprecated-declarations
        PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h ${PROJECT_SOURCE_DIR}/tests/board_config.h
            ${PROJECT_SOURCE_DIR}/tests/coffee_scale_overrides/Arduino.h
        LIBRARIES pthread)
endfunction()
add_coffee_sensor_persistence_test(test_coffee_sensor_nau7802 HAS_SENSOR_NAU7802
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/sensors/nau7802_sensor.cpp)
add_coffee_sensor_persistence_test(test_coffee_sensor_hx711 HAS_SENSOR_HX711
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/sensors/hx711_sensor.cpp)
add_host_legacy_test(test_coffee_brew_log
    SOURCES test_coffee_brew_log.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_log.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_history.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides
        ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_SCALE=1 HAS_FILESYSTEM=1 ARDUINOJSON_ENABLE_ARDUINO_STRING=1
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES pthread
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
        ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h)
add_host_legacy_test(test_coffee_brew_runtime
    SOURCES test_coffee_brew_runtime.cpp
        ${PROJECT_SOURCE_DIR}/src/app/storage.cpp
        ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_manager.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_log.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_history.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_templates.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_template_loader.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_template_dsl.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/list_source_overrides
        ${PROJECT_SOURCE_DIR}/tests
        ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides
        ${PROJECT_SOURCE_DIR}/tests/factory_reset_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_SCALE=1 HAS_AUDIO=0 HAS_MCP=1 HAS_FILESYSTEM=1 OTA_ACTIVITY_HOST_TEST
        ARDUINOJSON_ENABLE_ARDUINO_STRING=1
    OPTIONS -Wno-deprecated-declarations
    LIBRARIES pthread
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
        ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h)
add_binding_schema_profile(darkroom "BINDING_SCHEMA_PROFILE_DARKROOM;HAS_FILESYSTEM=1" ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/print_log.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/meter.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/expose_timer.cpp ${PROJECT_SOURCE_DIR}/src/app/device_classes/darkroom_timer/test_strip.cpp)
add_binding_schema_profile(shutter BINDING_SCHEMA_PROFILE_SHUTTER ${PROJECT_SOURCE_DIR}/src/app/device_classes/shutter_tester/shutter_binding.cpp)

function(add_host_compile_check target source)
    add_library(${target} OBJECT ${source})
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror ${ARGN})
    target_include_directories(${target} PRIVATE ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/src/app ${HOST_ARDUINOJSON_DIR} ${HOST_LVGL_DIR})
    target_compile_definitions(${target} PRIVATE HAS_HA_HISTORY=0 HAS_MCP=0)
    target_compile_options(${target} PRIVATE "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/Arduino.h" "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h" "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h")
    add_test(NAME ${target} COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target ${target})
    set_tests_properties(${target} PROPERTIES RESOURCE_LOCK host_test_build_tree)
endfunction()

add_host_compile_check(check_sparkline_no_ha ${PROJECT_SOURCE_DIR}/src/app/widgets/sparkline_widget.cpp -Wno-unused-parameter -Wno-unused-variable -Wno-unused-but-set-variable -Wno-format-truncation)
add_host_compile_check(check_ha_service_delivery_no_mcp ${PROJECT_SOURCE_DIR}/src/app/ha_service_delivery.cpp)
add_host_compile_check(check_mcp_press_button_no_mcp ${PROJECT_SOURCE_DIR}/src/app/mcp_press_button.cpp)
add_host_compile_check(check_mcp_device_identity_no_mcp ${PROJECT_SOURCE_DIR}/src/app/mcp_device_identity.cpp)

foreach(script
    test_brew_storage_and_tare_guards.sh test_branding_mirror.sh test_portal_asset_config.sh test_word_clock_logic.sh
    test_extension_config_contracts.sh test_dial_mosaic_clock.sh
    test_camera_preview_widget.sh test_camera_motion.sh test_mcp_scheme_parity.sh
    test_action_catalog_completeness.sh test_mcp_storage_parity.sh test_display_safe_telemetry.sh
    test_rtos_task_stack_helpers.sh
    test_sd_wifi_order.sh test_photoframe_vector_drift.sh test_epaper_frame_portal_contract.sh
    test_epaper_macro_contract.sh test_esp_web_tools_site.sh
)
    get_filename_component(name ${script} NAME_WE)
    add_host_command_test(${name} bash ${PROJECT_SOURCE_DIR}/tests/${script})
endforeach()
set_tests_properties(test_camera_preview_widget PROPERTIES RESOURCE_LOCK host_test_build_tree)

add_host_command_test(test_portal_component_capacity_matrix python3 ${PROJECT_SOURCE_DIR}/tests/test_portal_component_capacity_matrix.py)
add_host_command_test(test_widget_schema python3 ${PROJECT_SOURCE_DIR}/tools/lint_widget_schema.py)
add_host_command_test(test_gauge_caption_cache python3 ${PROJECT_SOURCE_DIR}/tests/test_gauge_caption_cache.py)
add_host_legacy_test(test_display_perf SOURCES test_display_perf.cpp DEFINITIONS HAS_DISPLAY_DIAGNOSTICS=0)
add_host_legacy_test(test_display_perf_diagnostics SOURCES test_display_perf.cpp DEFINITIONS HAS_DISPLAY_DIAGNOSTICS=1)
add_host_legacy_test(test_mipi_frame_fence SOURCES test_mipi_frame_fence.cpp LIBRARIES host_lvgl m)
add_host_command_test(test_pad_refresh_schedule python3 ${PROJECT_SOURCE_DIR}/tests/test_pad_refresh_schedule.py)
add_host_command_test(test_portal_info_preparation python3 ${PROJECT_SOURCE_DIR}/tests/test_portal_info_preparation.py)
add_host_command_test(test_portal_dev_server python3 ${PROJECT_SOURCE_DIR}/tests/test_portal_dev_server.py)
add_host_command_test(test_gt911_touch python3 ${PROJECT_SOURCE_DIR}/tests/test_gt911_touch.py)
add_host_command_test(test_touch_driver_samples python3 ${PROJECT_SOURCE_DIR}/tests/test_touch_driver_samples.py)
add_host_command_test(test_touch_manager_snapshots python3 ${PROJECT_SOURCE_DIR}/tests/test_touch_manager_snapshots.py)
add_host_command_test(test_usb_hid_naming python3 ${PROJECT_SOURCE_DIR}/tests/test_usb_hid_naming.py)
add_host_command_test(test_display_perf_api python3 ${PROJECT_SOURCE_DIR}/tests/test_display_perf_api.py)
add_host_command_test(test_timer_mcp_integration python3 ${PROJECT_SOURCE_DIR}/tests/test_timer_mcp_integration.py)

foreach(script
    test_timer_action_editor.js test_portal_action_editor_cycle.js test_portal_action_picker.js
    test_portal_action_list.js test_portal_timer_binding.js test_portal_pad_dialog_transaction.js
    test_portal_pad_import.js test_portal_pad_dirty.js test_portal_recipes.js
    test_portal_ble_config.js test_portal_audio_config.js test_portal_epaper_config.js test_portal_ha_signin.js test_portal_pad_preview.js test_portal_startup.js
    test_portal_logs.js test_portal_screensaver.js test_portal_pad_colors.js test_portal_voice_notes.js test_portal_live_microphone.js
    test_portal_binding_help.js test_portal_asset_gates.js test_portal_widget_progress.js test_portal_templates.js
    test_portal_extension_upload.js test_portal_file_manager.js
)
    get_filename_component(name ${script} NAME_WE)
    add_host_command_test(${name} node ${PROJECT_SOURCE_DIR}/tests/${script})
    if(script STREQUAL "test_portal_action_picker.js" OR script STREQUAL "test_portal_recipes.js")
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "ACTION_CATALOG_BINARY=$<TARGET_FILE:test_action_parse>")
    endif()
    if(script STREQUAL "test_portal_action_picker.js")
        set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT
            "ACTION_CATALOG_FULL_BINARY=$<TARGET_FILE:test_action_parse_ha>")
    endif()
endforeach()
set_tests_properties(test_portal_asset_gates PROPERTIES COST 66)

file(GLOB action_editor_scripts CONFIGURE_DEPENDS RELATIVE "${PROJECT_SOURCE_DIR}/src/app/web"
    "${PROJECT_SOURCE_DIR}/src/app/web/portal_action_editor*.js")
foreach(script ${action_editor_scripts} portal_binding_validator.js portal_pad_dialog.js portal_config_actions.js
        portal_recipes.js portal_templates.js portal_widget_template.js)
    get_filename_component(name ${script} NAME_WE)
    add_host_command_test(check_${name}_syntax node --check ${PROJECT_SOURCE_DIR}/src/app/web/${script})
endforeach()

add_host_gtest(test_epaper_frame_carousel
    test_epaper_frame_carousel.cpp
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_carousel.cpp
)
target_compile_definitions(test_epaper_frame_carousel PRIVATE IS_EPAPER_FRAME=1)

add_host_gtest(test_epaper_frame_schedule
    test_epaper_frame_schedule.cpp
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_schedule.cpp
)
target_compile_definitions(test_epaper_frame_schedule PRIVATE IS_EPAPER_FRAME=1)

add_host_gtest(test_button_shadow_color
    test_button_shadow_color.cpp
)

add_host_gtest(test_audio_gain
    test_audio_gain.cpp
)

add_host_gtest(test_image_rgba_source
    test_image_rgba_source.cpp
)

add_host_gtest(test_music_command
    test_music_command.cpp
    ${PROJECT_SOURCE_DIR}/src/app/music_command.cpp
)

add_host_gtest(test_music_transport
    test_music_transport.cpp
    ${PROJECT_SOURCE_DIR}/src/app/music_transport.cpp
)

add_host_legacy_test(test_voice_notes_enrichment
    SOURCES test_voice_notes_enrichment.cpp ${PROJECT_SOURCE_DIR}/src/app/voice_notes_enrichment.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS HAS_VOICE_NOTES=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h
    LIBRARIES GTest::gtest_main
)

add_host_legacy_test(test_loaded_data
    SOURCES test_loaded_data.cpp ${PROJECT_SOURCE_DIR}/src/app/loaded_data.cpp
    INCLUDES ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS TEST_HEAP_CAPS_ALLOCATOR=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/Arduino.h
        ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    OPTIONS -Wno-deprecated-declarations
)

add_host_gtest(test_voice_wav
    test_voice_wav.cpp
    ${PROJECT_SOURCE_DIR}/src/app/voice_wav.cpp
)
target_compile_definitions(test_voice_wav PRIVATE HAS_VOICE_NOTES=1)
target_compile_options(test_voice_wav PRIVATE
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h")

set(FS_INDEXED_STORE_TEST_SOURCES
    test_fs_indexed_store.cpp
    ${PROJECT_SOURCE_DIR}/src/app/fs_indexed_store.cpp
    ${PROJECT_SOURCE_DIR}/src/app/voice_wav.cpp
    ${PROJECT_SOURCE_DIR}/src/app/voice_notes_metadata.cpp
)
foreach(storage_profile IN ITEMS flash sd no_hid)
    set(voice_notes_target test_voice_notes)
    set(voice_notes_storage_definitions USE_SD_STORAGE=0)
    set(voice_notes_activity_source)
    if(storage_profile STREQUAL "sd")
        set(voice_notes_target test_voice_notes_sd)
        set(voice_notes_storage_definitions USE_SD_STORAGE=1 HAS_AUTO_SHUTDOWN=1 OTA_ACTIVITY_HOST_TEST)
        set(voice_notes_activity_source ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp)
    elseif(storage_profile STREQUAL "no_hid")
        set(voice_notes_target test_voice_notes_no_hid)
        list(APPEND voice_notes_storage_definitions HAS_BLE_HID=0)
    endif()
add_host_legacy_test(${voice_notes_target}
    SOURCES test_voice_notes.cpp
        ${PROJECT_SOURCE_DIR}/src/app/voice_notes.cpp
        ${PROJECT_SOURCE_DIR}/src/app/voice_notes_detail.cpp
        ${PROJECT_SOURCE_DIR}/src/app/voice_notes_loaded.cpp
        ${PROJECT_SOURCE_DIR}/src/app/loaded_data.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_value.cpp
        ${PROJECT_SOURCE_DIR}/src/app/binding_template.cpp
        ${PROJECT_SOURCE_DIR}/src/app/storage_browser.cpp
        ${PROJECT_SOURCE_DIR}/src/app/fs_indexed_store.cpp
        ${PROJECT_SOURCE_DIR}/src/app/voice_wav.cpp
        ${PROJECT_SOURCE_DIR}/src/app/voice_notes_metadata.cpp
        ${PROJECT_SOURCE_DIR}/src/app/voice_notes_processing.cpp
        ${PROJECT_SOURCE_DIR}/src/app/voice_notes_binding.cpp
        ${voice_notes_activity_source}
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/audio_input_overrides
        ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides ${HOST_ARDUINOJSON_DIR}
        ${PROJECT_SOURCE_DIR}/tests/binding_schema_profiles
    DEFINITIONS HAS_VOICE_NOTES=1 HAS_STORAGE_BROWSER=1 HAS_AUDIO_INPUT=1 HAS_FILESYSTEM=1 HOST_LOG_CAPTURE
        ${voice_notes_storage_definitions}
        ARDUINOJSON_ENABLE_ARDUINO_STRING=1
    OPTIONS -Wno-deprecated-declarations -pthread
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
        ${PROJECT_SOURCE_DIR}/tests/board_config.h ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)
set_tests_properties(${voice_notes_target} PROPERTIES COST 101)
endforeach()
add_test(NAME test_voice_notes_no_psram COMMAND test_voice_notes --no-psram)
add_host_legacy_test(test_voice_note_range
    SOURCES test_voice_note_range.cpp ${PROJECT_SOURCE_DIR}/src/app/voice_note_range.cpp
    DEFINITIONS HAS_VOICE_NOTES=1
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/board_config.h
)
add_host_gtest(test_fs_indexed_store ${FS_INDEXED_STORE_TEST_SOURCES})
target_include_directories(test_fs_indexed_store BEFORE PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
    ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides
    ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_fs_indexed_store PRIVATE
    HAS_VOICE_NOTES=1 HAS_FILESYSTEM=1 USE_SD_STORAGE=0
    ARDUINOJSON_ENABLE_ARDUINO_STRING=1 TEST_HEAP_CAPS_ALLOCATOR=1)
target_compile_options(test_fs_indexed_store PRIVATE -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/board_config.h"
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")

add_host_legacy_test(test_fs_indexed_store_headless
    SOURCES ${FS_INDEXED_STORE_TEST_SOURCES}
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides
        ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides ${HOST_ARDUINOJSON_DIR}
    DEFINITIONS ARDUINOJSON_ENABLE_ARDUINO_STRING=1 TEST_HEAP_CAPS_ALLOCATOR=1
    OPTIONS -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/shutter_session_overrides/Arduino.h
        ${PROJECT_SOURCE_DIR}/tests/fs_indexed_store_overrides/board_config.h
        ${PROJECT_SOURCE_DIR}/tests/log_manager.h
    LIBRARIES GTest::gtest_main
)

add_host_gtest(test_epaper_frame_next_client_logic
    test_epaper_frame_next_client_logic.cpp
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_next_client_logic.cpp
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_transport_crc32.cpp
)

add_host_gtest(test_epaper_frame_offline_queue
    test_epaper_frame_offline_queue.cpp
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_offline_queue_logic.cpp
)

add_host_gtest(test_power_config
    test_power_config.cpp
    ${PROJECT_SOURCE_DIR}/src/app/power_config.cpp
)

set(POWER_MANAGER_TEST_SOURCES
    test_power_manager.cpp
    ${PROJECT_SOURCE_DIR}/src/app/power_manager.cpp
    ${PROJECT_SOURCE_DIR}/src/app/portal_idle.cpp
    ${PROJECT_SOURCE_DIR}/src/app/power_config.cpp
    ${PROJECT_SOURCE_DIR}/src/app/device_class.cpp
    ${PROJECT_SOURCE_DIR}/src/app/ota_activity.cpp
)
add_host_gtest(test_power_manager ${POWER_MANAGER_TEST_SOURCES})
target_include_directories(test_power_manager BEFORE PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/power_manager_overrides ${HOST_ARDUINOJSON_DIR})
target_compile_definitions(test_power_manager PRIVATE
    OTA_ACTIVITY_HOST_TEST HAS_DISPLAY=0 HAS_BUTTON=1 HAS_BUILTIN_LED=0)
target_compile_options(test_power_manager PRIVATE -Wno-unused-variable -Wno-deprecated-declarations
    "SHELL:-include ${PROJECT_SOURCE_DIR}/tests/log_manager.h")

add_host_legacy_test(test_power_manager_display
    SOURCES ${POWER_MANAGER_TEST_SOURCES}
    DEFINITIONS OTA_ACTIVITY_HOST_TEST HAS_DISPLAY=1 HAS_PSRAM=1 HAS_BUTTON=1 HAS_BUILTIN_LED=0
    INCLUDES ${PROJECT_SOURCE_DIR}/tests/power_manager_overrides ${HOST_ARDUINOJSON_DIR}
    LIBRARIES GTest::gtest_main
    OPTIONS -Wno-unused-variable -Wno-deprecated-declarations
    PREINCLUDE ${PROJECT_SOURCE_DIR}/tests/log_manager.h
)

add_host_gtest(test_epaper_frame_wake_journal
        test_epaper_frame_wake_journal.cpp
        ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_timing.cpp
)
target_compile_definitions(test_epaper_frame_wake_journal PRIVATE IS_EPAPER_FRAME=1)

add_host_gtest(test_epaper_frame_wake_budget
    test_epaper_frame_wake_budget.cpp
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/epaper_frame/epaper_frame_wake_budget.cpp
)
target_compile_definitions(test_epaper_frame_wake_budget PRIVATE IS_EPAPER_FRAME=1)

add_host_gtest(test_mp3_metadata
    test_mp3_metadata.cpp
    ${PROJECT_SOURCE_DIR}/src/app/mp3_metadata.cpp
)

add_host_gtest(test_brew_template_dsl
    test_brew_template_dsl.cpp
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew/brew_template_dsl.cpp
)
target_compile_definitions(test_brew_template_dsl PRIVATE HAS_SCALE=1)
target_include_directories(test_brew_template_dsl PRIVATE
    ${PROJECT_SOURCE_DIR}/src/app/device_classes/coffee_scale/brew
    $ENV{HOME}/Arduino/libraries/ArduinoJson/src
)