#include "epaper_frame_timing.h"
#include "epaper_frame_wake_log.h"

#if IS_EPAPER_FRAME

#include <esp_attr.h>
#ifdef ARDUINO
#include <esp_system.h>
#endif

// RTC-retained. Survives deep sleep; zeroed on cold boot.
RTC_DATA_ATTR EpaperTimingBudget epaper_frame_timing_last = {};
RTC_DATA_ATTR static uint32_t s_epaper_wake_id = 0;
RTC_DATA_ATTR static uint32_t s_epaper_requested_sleep_s = 0;
RTC_DATA_ATTR static bool s_epaper_sleep_requested = false;

RTC_DATA_ATTR static uint64_t s_epaper_session_id = 0;
RTC_DATA_ATTR static EpaperWakeRecord s_epaper_wake_record = {};
RTC_DATA_ATTR static bool s_epaper_wake_record_valid = false;

static uint64_t next_session_id() {
#ifdef ARDUINO
		return ((uint64_t)esp_random() << 32) | esp_random();
#else
		static uint64_t host_session_id = 0;
		return ++host_session_id;
#endif
}

static void ensure_wake_journal() {
		if (s_epaper_session_id) return;
		s_epaper_requested_sleep_s = 0;
		s_epaper_sleep_requested = false;
		s_epaper_session_id = next_session_id();
}

static EpaperWakeRecord* current_wake_record() {
		return s_epaper_wake_record_valid ? &s_epaper_wake_record : nullptr;
}

uint32_t epaper_frame_timing_begin_wake(EpaperWakeReason wake_reason) {
		ensure_wake_journal();
		EpaperWakeRecord* previous = current_wake_record();
		if (previous && previous->result == EpaperWakeResult::InProgress) {
			previous->result = EpaperWakeResult::Interrupted;
			previous->timing = epaper_frame_timing_last;
			epaper_frame_wake_log_append(*previous);
		}

		const uint32_t next_wake_id = ++s_epaper_wake_id;
		epaper_frame_timing_last = {};
		epaper_frame_timing_last.session_id = s_epaper_session_id;
		epaper_frame_timing_last.wake_id = next_wake_id;
		if (s_epaper_sleep_requested) {
			epaper_frame_timing_last.previous_requested_sleep_s = s_epaper_requested_sleep_s;
			epaper_frame_timing_last.previous_sleep_requested = true;
		}
		s_epaper_sleep_requested = false;

		EpaperWakeRecord& record = s_epaper_wake_record;
		record = {};
		record.timing = epaper_frame_timing_last;
		record.wake_reason = wake_reason;
		record.last_stage = EpaperWakeStage::Boot;
		record.result = EpaperWakeResult::InProgress;
		s_epaper_wake_record_valid = true;
		return next_wake_id;
}

void epaper_frame_wake_journal_checkpoint(EpaperWakeStage stage) {
		ensure_wake_journal();
		EpaperWakeRecord* record = current_wake_record();
		if (!record) return;
		record->timing = epaper_frame_timing_last;
		record->last_stage = stage;
}

void epaper_frame_wake_journal_finalize(EpaperWakeResult result, uint16_t battery_mv,
															int16_t sidecar_http_status) {
		ensure_wake_journal();
		EpaperWakeRecord* record = current_wake_record();
		if (!record || record->result != EpaperWakeResult::InProgress) return;
		record->timing = epaper_frame_timing_last;
		record->battery_mv = battery_mv;
		record->sidecar_http_status = sidecar_http_status;
		record->result = result;
		epaper_frame_wake_log_append(*record);
}

void epaper_frame_timing_reset_draw_steps() {
		epaper_frame_timing_last.resolve_ms = 0;
		epaper_frame_timing_last.fetch_ms = 0;
		epaper_frame_timing_last.draw_ms = 0;
		epaper_frame_timing_last.image_source = 0;
}

void epaper_frame_timing_set_resolve_ms(uint32_t ms) {
		epaper_frame_timing_last.resolve_ms = ms;
}

void epaper_frame_timing_set_fetch(uint32_t ms, bool from_cache) {
		epaper_frame_timing_set_fetch_source(ms, from_cache
				? EpaperImageSource::OnlineCache : EpaperImageSource::Download);
}

void epaper_frame_timing_set_fetch_source(uint32_t ms, EpaperImageSource source) {
		epaper_frame_timing_last.fetch_ms = ms;
		epaper_frame_timing_last.image_source =
				static_cast<uint8_t>(source);
}

void epaper_frame_timing_set_draw_ms(uint32_t ms) {
		epaper_frame_timing_last.draw_ms = ms;
}

void epaper_frame_timing_set_batch_manifest_count(uint8_t count) {
		epaper_frame_timing_last.batch_manifest_count = count;
}

void epaper_frame_timing_record_batch_entry(bool cache_hit, bool succeeded,
		size_t body_bytes) {
		if (cache_hit) {
			++epaper_frame_timing_last.batch_cache_hits;
		} else {
			++epaper_frame_timing_last.batch_cache_misses;
			if (!succeeded) ++epaper_frame_timing_last.batch_download_failures;
			epaper_frame_timing_last.batch_download_bytes += body_bytes;
		}
}

void epaper_frame_timing_record_batch_request(uint32_t duration_ms) {
		epaper_frame_timing_last.batch_http_ms += duration_ms;
		if (duration_ms > epaper_frame_timing_last.batch_slowest_request_ms) {
			epaper_frame_timing_last.batch_slowest_request_ms = duration_ms;
		}
}

void epaper_frame_timing_record_sleep_request(uint32_t seconds) {
		s_epaper_requested_sleep_s = seconds;
		s_epaper_sleep_requested = true;
}

#endif // IS_EPAPER_FRAME
