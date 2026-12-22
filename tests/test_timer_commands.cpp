#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits.h>
#include <thread>
#include <string>
#include <vector>
#include <freertos/semphr.h>
#include <ArduinoJson.h>

#include "timer_command.h"
#include "timer_config.h"
#include "timer_mcp_adapter.h"
#include "action_continuation.h"

static unsigned long g_now = 0;
extern "C" unsigned long millis() { return g_now; }

static bool g_fail_calloc = false;
static unsigned g_calloc_calls = 0;
extern "C" void* __real_calloc(size_t count, size_t size);
extern "C" void* __wrap_calloc(size_t count, size_t size) {
    ++g_calloc_calls;
    return g_fail_calloc ? nullptr : __real_calloc(count, size);
}

static int g_dispatched = 0;
static bool g_restart_on_first = false;
static bool g_snapshot_ok = false;
static TimerExpirySnapshot g_snapshot = {};
static std::vector<std::string> g_operation_values;

void action_list_dispatch(const ButtonAction* actions, uint8_t count, const char*,
                          ActionContinuationOwner, bool) {
    for (uint8_t index = 0; index < count; index++) {
        if (actions[index].type[0] == '@') {
            const ActionArgumentBlock* block = actions[index].payload.operation.arguments;
            g_operation_values.emplace_back(action_storage_text(block, action_storage_arguments(block)[0]));
        }
        g_dispatched++;
        if (g_restart_on_first && index == 0) {
            timer_configure_and_start(1, TIMER_MODE_UP, 0, nullptr, 0);
        }
    }
}

bool timer_config_snapshot_expiry(uint8_t, TimerExpirySnapshot* out) {
    if (!g_snapshot_ok || !out) return false;
    *out = TimerExpirySnapshot{};
    out->count = g_snapshot.count;
    return action_storage_copy_actions(out->storage, out->actions, g_snapshot.actions, out->count);
}

static TimerPayload payload(uint8_t id, const char* command,
                            const char* mode = "", const char* value = "") {
    TimerPayload result = {};
    result.timer_id = id;
    strlcpy(result.timer_command, command, sizeof(result.timer_command));
    strlcpy(result.timer_mode, mode, sizeof(result.timer_mode));
    strlcpy(result.timer_value, value, sizeof(result.timer_value));
    return result;
}

static PreparedTimerCommand prepare_ok(const TimerPayload& input) {
    PreparedTimerCommand command = {};
    char error[96] = {};
    assert(timer_command_prepare(input, &command, error, sizeof(error)));
    assert(error[0] == '\0');
    return command;
}

static void prepare_fails(const TimerPayload& input) {
    PreparedTimerCommand command = {};
    char error[96] = {};
    assert(!timer_command_prepare(input, &command, error, sizeof(error)));
    assert(error[0] != '\0');
}

static void execute_ok(const PreparedTimerCommand& command,
                       const TimerExpirySnapshot* snapshot = nullptr) {
    char error[96] = {};
    assert(timer_command_execute(command, snapshot, error, sizeof(error)));
}

static void test_validation_contract() {
    timer_engine_init();
    prepare_fails(payload(0, "start", "up"));
    prepare_fails(payload(4, "start", "up"));
    prepare_fails(payload(1, "lap"));
    prepare_fails(payload(1, "start"));
    prepare_fails(payload(1, "toggle", "sideways"));
    prepare_fails(payload(1, "start", "up", "1"));

    const char* invalid_down[] = {
        "", "0", "-1", "+1", "1.5", "1x", "NaN", "inf", "[ha:sensor.x]",
        "4294968"
    };
    for (const char* value : invalid_down) {
        prepare_fails(payload(1, "start", "down", value));
        prepare_fails(payload(1, "toggle", "down", value));
    }
    assert(prepare_ok(payload(1, "start", "down", "4294967")).value_ms
           == 4294967000U);

    prepare_fails(payload(1, "set", "down", "1"));
    prepare_fails(payload(1, "adjust", "up", "1"));
    prepare_fails(payload(2, "set", "", "0"));
    prepare_fails(payload(2, "adjust", "", "0"));
    prepare_fails(payload(2, "adjust", "", "-1"));
    prepare_fails(payload(1, "stop", "", "1"));
    prepare_fails(payload(1, "pause", "up"));
    prepare_fails(payload(1, "resume", "", "1"));
    prepare_fails(payload(1, "reset", "down"));

    timer_configure_and_start(1, TIMER_MODE_DOWN, 10000, nullptr, 0);
    assert(prepare_ok(payload(1, "set", "", "0")).value_ms == 0);
    assert(prepare_ok(payload(1, "adjust", "", "-2147483648")).delta_seconds
           == INT32_MIN);
    assert(prepare_ok(payload(1, "adjust", "", "2147483647")).delta_seconds
           == INT32_MAX);
    prepare_fails(payload(1, "set", "", "-1"));
    prepare_fails(payload(1, "set", "", "1.0"));
    prepare_fails(payload(1, "adjust", "", "2147483648"));
    prepare_fails(payload(1, "adjust", "", "--1"));

    const char* controls[] = {"stop", "pause", "resume", "reset"};
    for (const char* control : controls) prepare_ok(payload(1, control));
}

static void test_start_and_toggle_states() {
    timer_engine_init();
    g_now = 10;
    PreparedTimerCommand start = prepare_ok(payload(1, "start", "down", "30"));
    TimerExpirySnapshot snapshot = {};
    snapshot.count = 1;
    strlcpy(snapshot.actions[0].type, ACTION_TYPE_SOUND_ALERT,
            sizeof(snapshot.actions[0].type));
    execute_ok(start, &snapshot);
    assert(timer_get_state(1) == TIMER_RUNNING);
    assert(timer_get_mode(1) == TIMER_MODE_DOWN);
    assert(timer_get_ms(1) == 30000);

    g_now = 5010;
    PreparedTimerCommand restart = prepare_ok(payload(1, "start", "up"));
    execute_ok(restart);
    assert(timer_get_mode(1) == TIMER_MODE_UP);
    assert(timer_get_ms(1) == 0);

    PreparedTimerCommand toggle = prepare_ok(payload(1, "toggle", "down", "9"));
    execute_ok(toggle);
    assert(timer_get_state(1) == TIMER_PAUSED);
    assert(timer_get_mode(1) == TIMER_MODE_UP);

    PreparedTimerCommand stale = prepare_ok(payload(1, "toggle", "down", "9"));
    timer_resume(1);
    char error[96] = {};
    assert(!timer_command_execute(stale, nullptr, error, sizeof(error)));
    assert(timer_get_state(1) == TIMER_RUNNING);

    PreparedTimerCommand pause = prepare_ok(payload(1, "toggle", "down", "9"));
    execute_ok(pause);
    PreparedTimerCommand resume = prepare_ok(payload(1, "toggle", "up"));
    execute_ok(resume);
    assert(timer_get_state(1) == TIMER_RUNNING);
    assert(timer_get_mode(1) == TIMER_MODE_UP);

    timer_stop(1);
    PreparedTimerCommand stopped = prepare_ok(payload(1, "toggle", "down", "7"));
    assert(stopped.needs_expiry_snapshot);
    execute_ok(stopped, &snapshot);
    assert(timer_get_state(1) == TIMER_RUNNING);
    assert(timer_get_mode(1) == TIMER_MODE_DOWN);
    assert(timer_get_ms(1) == 7000);
}

static void test_set_adjust_and_expiry() {
    timer_engine_init();
    g_now = 0;
    timer_configure_and_start(1, TIMER_MODE_UP, 0, nullptr, 0);
    prepare_fails(payload(1, "set", "", "5"));
    prepare_fails(payload(1, "adjust", "", "5"));
    assert(timer_get_mode(1) == TIMER_MODE_UP);
    assert(timer_get_state(1) == TIMER_RUNNING);

    TimerExpirySnapshot snapshot = {};
    snapshot.count = 3;
    for (uint8_t index = 0; index < snapshot.count; index++) {
        strlcpy(snapshot.actions[index].type, ACTION_TYPE_SOUND_ALERT,
                sizeof(snapshot.actions[index].type));
    }
    execute_ok(prepare_ok(payload(1, "start", "down", "1")), &snapshot);
    snapshot = {};
    g_dispatched = 0;
    g_restart_on_first = true;
    g_now = 1000;
    timer_engine_tick();
    assert(g_dispatched == 3);
    assert(timer_get_mode(1) == TIMER_MODE_UP);
    timer_engine_tick();
    assert(g_dispatched == 3);
    g_restart_on_first = false;

    execute_ok(prepare_ok(payload(1, "start", "down", "1")), &snapshot);
    g_now = 2000;
    timer_engine_tick();
    assert(timer_is_expired(1));
    execute_ok(prepare_ok(payload(1, "set", "", "5")));
    assert(!timer_is_expired(1));
    g_now = 6000;
    timer_engine_tick();
    assert(timer_is_expired(1));

    timer_stop(1);
    execute_ok(prepare_ok(payload(1, "start", "down", "1")), &snapshot);
    execute_ok(prepare_ok(payload(1, "adjust", "", "2147483647")));
    assert(timer_get_ms(1) == UINT32_MAX);
    execute_ok(prepare_ok(payload(1, "adjust", "", "-2147483648")));
    assert(timer_get_ms(1) == 0);
}

static void test_prepare_countdown_from_set_or_adjust() {
    timer_engine_init();
    g_now = 0;
    g_snapshot = {};
    g_snapshot_ok = true;

    PreparedTimerCommand adjust = prepare_ok(payload(1, "adjust", "", "20"));
    assert(adjust.initializes_countdown);
    execute_ok(adjust);
    assert(timer_get_state(1) == TIMER_PAUSED);
    assert(timer_get_mode(1) == TIMER_MODE_DOWN);
    assert(timer_get_ms(1) == 20000);
    assert(timer_countdown_needs_expiry_snapshot(1));

    g_snapshot.count = 2;
    for (uint8_t index = 0; index < g_snapshot.count; index++) {
        strlcpy(g_snapshot.actions[index].type, ACTION_TYPE_SOUND_ALERT,
                sizeof(g_snapshot.actions[index].type));
    }
    PreparedTimerCommand toggle = prepare_ok(payload(1, "toggle", "down", "1"));
    assert(toggle.needs_expiry_snapshot);
    execute_ok(toggle, &g_snapshot);
    assert(timer_get_state(1) == TIMER_RUNNING);
    assert(timer_get_ms(1) == 20000);
    assert(!timer_countdown_needs_expiry_snapshot(1));

    g_now = 5000;
    execute_ok(prepare_ok(payload(1, "reset")));
    assert(timer_get_ms(1) == 20000);
    g_now = 25000;
    g_dispatched = 0;
    timer_engine_tick();
    assert(g_dispatched == 2);

    PreparedTimerCommand set = prepare_ok(payload(2, "set", "", "30"));
    assert(set.initializes_countdown);
    execute_ok(set);
    assert(timer_get_state(2) == TIMER_PAUSED);
    assert(timer_get_ms(2) == 30000);
    PreparedTimerCommand start = prepare_ok(payload(2, "toggle", "down", "1"));
    execute_ok(start, &g_snapshot);
    assert(timer_get_ms(2) == 30000);

    execute_ok(prepare_ok(payload(3, "set", "", "15")));
    PreparedTimerCommand resume = prepare_ok(payload(3, "resume"));
    assert(resume.needs_expiry_snapshot);
    execute_ok(resume, &g_snapshot);
    assert(timer_get_state(3) == TIMER_RUNNING);
    assert(timer_get_ms(3) == 15000);

    g_snapshot_ok = false;
}

static void test_countdown_target_lifecycle() {
    timer_engine_init();
    g_now = 0;
    assert(timer_get_target_seconds(1) == 0);

    assert(timer_configure_and_start(1, TIMER_MODE_DOWN, 120000, nullptr, 0));
    assert(timer_get_target_seconds(1) == 120);
    g_now = 45000;
    assert(timer_get_target_seconds(1) == 120);

    assert(timer_set_countdown_ms(1, 90000));
    assert(timer_get_target_seconds(1) == 90);
    assert(timer_adjust(1, 15));
    assert(timer_get_target_seconds(1) == 105);

    timer_stop(1);
    assert(timer_get_target_seconds(1) == 105);
    timer_reset(1);
    assert(timer_get_target_seconds(1) == 105);

    assert(timer_configure_and_start(1, TIMER_MODE_UP, 0, nullptr, 0));
    assert(timer_get_target_seconds(1) == 0);
    assert(timer_get_target_seconds(4) == 0);
}

static void test_basic_control_outcomes() {
    timer_engine_init();
    g_now = 0;

    assert(!timer_stop(0));
    assert(!timer_pause(4));
    assert(!timer_resume(0));
    assert(!timer_reset(4));

    // Valid state no-ops are accepted by a ready engine.
    assert(timer_stop(1));
    assert(timer_pause(1));
    assert(timer_resume(1));
    assert(timer_reset(1));
    assert(timer_get_state(1) == TIMER_STOPPED);

    assert(timer_configure_and_start(1, TIMER_MODE_UP, 0, nullptr, 0));
    g_now = 100;
    assert(timer_pause(1));
    assert(timer_get_state(1) == TIMER_PAUSED);
    assert(timer_resume(1));
    assert(timer_get_state(1) == TIMER_RUNNING);
    assert(timer_reset(1));
    assert(timer_get_ms(1) == 0);
    assert(timer_stop(1));
    assert(timer_get_state(1) == TIMER_STOPPED);
}

static void test_run_entry_point() {
    timer_engine_init();
    char error[96] = {};
    assert(timer_command_run(payload(1, "start", "up"), error, sizeof(error)));
    assert(timer_get_mode(1) == TIMER_MODE_UP);

    g_snapshot = {};
    g_snapshot.count = 1;
    strlcpy(g_snapshot.actions[0].type, ACTION_TYPE_SOUND_ALERT,
            sizeof(g_snapshot.actions[0].type));
    g_snapshot_ok = true;
    assert(timer_command_run(payload(1, "start", "down", "2"),
                             error, sizeof(error)));
    g_snapshot_ok = false;
    g_snapshot = {};
    g_dispatched = 0;
    g_now += 2000;
    timer_engine_tick();
    assert(g_dispatched == 1);
}

static void test_concurrent_engine_access() {
    timer_engine_init();
    std::thread writer([]() {
        for (int iteration = 0; iteration < 1000; iteration++) {
            assert(timer_configure_and_start(1, TIMER_MODE_DOWN, 1000,
                                             nullptr, 0));
            timer_pause(1);
            timer_resume(1);
            timer_stop(1);
        }
    });
    std::thread reader([]() {
        for (int iteration = 0; iteration < 4000; iteration++) {
            (void)timer_get_state(1);
            (void)timer_get_mode(1);
            (void)timer_get_ms(1);
            (void)timer_is_expired(1);
            char formatted[24];
            timer_format(1, formatted, sizeof(formatted));
        }
    });
    writer.join();
    reader.join();
}

static void test_mcp_adapter_and_execution() {
    timer_engine_init();
    g_snapshot = {};
    g_snapshot_ok = true;

    JsonDocument doc;
    doc["timer_id"] = 2;
    doc["command"] = "start";
    doc["mode"] = "down";
    doc["value"] = 12;
    TimerPayload parsed = {};
    char error[96] = {};
    assert(timer_mcp_parse_args(doc.as<JsonObjectConst>(), &parsed,
                                error, sizeof(error)));
    assert(timer_command_run(parsed, error, sizeof(error)));
    assert(timer_get_state(2) == TIMER_RUNNING);
    assert(timer_get_mode(2) == TIMER_MODE_DOWN);
    assert(timer_get_ms(2) == 12000);

    doc["value"] = "1234567890123456";
    assert(!timer_mcp_parse_args(doc.as<JsonObjectConst>(), &parsed,
                                 error, sizeof(error)));
    doc["value"] = "12";
    doc["mode"] = "downx";
    assert(!timer_mcp_parse_args(doc.as<JsonObjectConst>(), &parsed,
                                 error, sizeof(error)));
    doc["mode"] = "down";
    doc["command"] = "lap";
    assert(!timer_mcp_parse_args(doc.as<JsonObjectConst>(), &parsed,
                                 error, sizeof(error)));
    g_snapshot_ok = false;
}

static void test_mutex_allocation_failure() {
    timer_test_mutex_fail_on_call = 1;
    timer_engine_init();
    assert(!timer_configure_and_start(1, TIMER_MODE_UP, 0, nullptr, 0));
    const char* controls[] = {"stop", "pause", "resume", "reset"};
    for (const char* control : controls) {
        char error[96] = {};
        assert(!timer_command_run(payload(1, control), error, sizeof(error)));
        assert(error[0] != '\0');
    }
    assert(!timer_stop(1));
    assert(!timer_pause(1));
    assert(!timer_resume(1));
    assert(!timer_reset(1));
    assert(timer_get_state(1) == TIMER_STOPPED);
    assert(timer_get_ms(1) == 0);
    timer_engine_tick();
}

static void test_pre_initialization_controls() {
    const char* controls[] = {"stop", "pause", "resume", "reset"};
    for (const char* control : controls) {
        char error[96] = {};
        assert(!timer_command_run(payload(1, control), error, sizeof(error)));
        assert(error[0] != '\0');
    }
    assert(!timer_stop(1));
    assert(!timer_pause(1));
    assert(!timer_resume(1));
    assert(!timer_reset(1));
}

static void test_state_allocation_failure() {
    g_fail_calloc = true;
    timer_engine_init();
    test_pre_initialization_controls();
    assert(!timer_configure_and_start(1, TIMER_MODE_UP, 0, nullptr, 0));
    assert(timer_get_state(1) == TIMER_STOPPED);
    assert(timer_get_ms(1) == 0);
    timer_engine_tick();
    g_fail_calloc = false;
    timer_engine_init();
    assert(timer_configure_and_start(1, TIMER_MODE_UP, 0, nullptr, 0));
    const unsigned allocated = g_calloc_calls;
    g_fail_calloc = true;
    timer_engine_init();
    assert(g_calloc_calls == allocated);
    assert(timer_get_state(1) == TIMER_STOPPED);
    assert(timer_configure_and_start(1, TIMER_MODE_UP, 0, nullptr, 0));
}

static void add_typed_expiry(TimerExpirySnapshot& snapshot, const char* text) {
    const size_t offset = sizeof(ActionArgumentBlock) + sizeof(ActionStoredArgument);
    const size_t size = offset + strlen(text) + 1;
    auto* block = static_cast<ActionArgumentBlock*>(action_storage_allocate(size));
    assert(block);
    memset(block, 0, size);
    block->next = snapshot.storage.blocks;
    block->bytes = static_cast<uint16_t>(size);
    block->count = 1;
    snapshot.storage.blocks = block;
    auto* argument = reinterpret_cast<ActionStoredArgument*>(block + 1);
    argument->offset = static_cast<uint16_t>(offset);
    memcpy(reinterpret_cast<char*>(block) + offset, text, strlen(text) + 1);
    ButtonAction& action = snapshot.actions[snapshot.count++];
    action.type[0] = '@';
    action.payload.operation.arguments = block;
}

static void test_typed_expiry_ownership() {
    timer_engine_init();
    g_now = 0;
    g_snapshot = {};
    add_typed_expiry(g_snapshot, "original-1");
    add_typed_expiry(g_snapshot, "original-2");
    g_snapshot_ok = true;
    char error[96] = {};
    assert(timer_command_run(payload(1, "start", "down", "1"), error, sizeof(error)));
    g_snapshot = {};
    add_typed_expiry(g_snapshot, "replacement");
    TimerExpirySnapshot invalid;
    ActionArgumentBlock corrupt = {};
    invalid.count = 1;
    invalid.actions[0].type[0] = '@';
    invalid.actions[0].payload.operation.arguments = &corrupt;
    assert(!timer_configure_and_start(1, TIMER_MODE_DOWN, 5000, invalid.actions, invalid.count));
    assert(timer_get_state(1) == TIMER_RUNNING && timer_get_ms(1) == 1000);
    g_operation_values.clear();
    g_dispatched = 0;
    g_restart_on_first = true;
    g_now = 1000;
    timer_engine_tick();
    assert(g_operation_values.size() == 2);
    assert(g_operation_values[0] == "original-1" && g_operation_values[1] == "original-2");
    assert(timer_get_mode(1) == TIMER_MODE_UP);
    g_restart_on_first = false;
    g_snapshot_ok = false;
    g_snapshot = {};
}

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "allocation-failure") == 0) {
        test_state_allocation_failure();
        std::puts("timer_commands allocation-failure: PASS");
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "pre-init-controls") == 0) {
        test_pre_initialization_controls();
        std::puts("timer_commands pre-init-controls: PASS");
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "mutex-failure") == 0) {
        test_mutex_allocation_failure();
        std::puts("timer_commands mutex-failure: PASS");
        return 0;
    }
    test_validation_contract();
    test_start_and_toggle_states();
    test_set_adjust_and_expiry();
    test_prepare_countdown_from_set_or_adjust();
    test_countdown_target_lifecycle();
    test_basic_control_outcomes();
    test_run_entry_point();
    test_concurrent_engine_access();
    test_mcp_adapter_and_execution();
    test_typed_expiry_ownership();
    std::puts("timer_commands: PASS");
    return 0;
}
