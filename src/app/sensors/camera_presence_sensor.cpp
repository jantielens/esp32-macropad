#include "camera_motion.h"

#if HAS_CAMERA

#include "camera_motion_actions.h"
#include "sensor_manager.h"
#if HAS_DISPLAY
#include "screen_saver_manager.h"
#endif

namespace {

bool camera_presence_loop() {
    bool presence = false;
    const bool presence_changed = camera_motion_take_presence_change(&presence);
#if HAS_DISPLAY
    if (camera_motion_take_confirmed_motion() && camera_motion_get_settings().keep_display_awake) {
        screen_saver_manager_notify_activity(true);
    }
#endif
    if (presence_changed) {
#if CAMERA_MOTION_ACTIONS_ENABLED
        if (presence) camera_motion_actions_on_presence_started();
#endif
    }
    const CameraMotionStatus snapshot = camera_motion_get_status();
    static bool previous_enabled = false;
    static uint32_t previous_motion = 0;
    const uint32_t motion = snapshot.has_last_motion ? snapshot.last_motion_epoch : 0;
    const bool changed = presence_changed || previous_enabled != snapshot.enabled || previous_motion != motion;
    previous_enabled = snapshot.enabled;
    previous_motion = motion;
    return changed;
}

void camera_presence_sample(JsonObject& doc) {
    const CameraMotionStatus status = camera_motion_get_status();
    sensor_manager_set_bool(doc, "camera_presence", status.presence, status.enabled);
    if (status.enabled) {
        if (status.has_last_motion && status.last_motion_epoch)
            doc["camera_last_motion_at"] = status.last_motion_epoch;
        else
            doc["camera_last_motion_at"] = nullptr;
    } else {
        doc["camera_last_motion_at"] = nullptr;
    }
}

} // namespace

void register_camera_presence_sensor(SensorRegistry& registry) {
    static const SensorField fields[] = {
        {"camera_presence", "Camera presence detected: 1 or 0.", "", "1"},
        {"camera_last_motion_at", "Last camera motion as Unix seconds when known.", "s", "1791360000"},
    };
    SensorCallbacks callbacks = {};
    callbacks.name = "Camera Presence";
    callbacks.loop = camera_presence_loop;
    callbacks.sample = camera_presence_sample;
    callbacks.event_driven = true;
    callbacks.fields = fields;
    callbacks.field_count = sizeof(fields) / sizeof(fields[0]);
    registry.add(callbacks);
}

#endif // HAS_CAMERA