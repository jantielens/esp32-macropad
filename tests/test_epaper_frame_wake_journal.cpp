#include <gtest/gtest.h>

#include "device_classes/epaper_frame/epaper_frame_timing.h"

static EpaperWakeRecord last_logged_record = {};
static uint32_t wake_log_append_count = 0;

void epaper_frame_wake_log_append(const EpaperWakeRecord& record) {
		last_logged_record = record;
		++wake_log_append_count;
}

TEST(EpaperWakeJournal, LogsCurrentRefreshOutcomeAndBattery) {
		const uint32_t appends_before = wake_log_append_count;
		epaper_frame_timing_begin_wake(EpaperWakeReason::Timer);
		epaper_frame_timing_last.boot_to_wifi_ms = 3200;
		epaper_frame_wake_journal_checkpoint(EpaperWakeStage::Refresh);
		epaper_frame_wake_journal_finalize(EpaperWakeResult::Updated, 3850, 200);

		ASSERT_EQ(wake_log_append_count, appends_before + 1);
		EXPECT_EQ(last_logged_record.wake_reason, EpaperWakeReason::Timer);
		EXPECT_EQ(last_logged_record.last_stage, EpaperWakeStage::Refresh);
		EXPECT_EQ(last_logged_record.result, EpaperWakeResult::Updated);
		EXPECT_EQ(last_logged_record.battery_mv, 3850);
		EXPECT_EQ(last_logged_record.sidecar_http_status, 200);
		EXPECT_EQ(last_logged_record.timing.boot_to_wifi_ms, 3200u);
}

TEST(EpaperWakeJournal, LogsInterruptedWakeBeforeStartingNextWake) {
		const uint32_t appends_before = wake_log_append_count;
		epaper_frame_timing_begin_wake(EpaperWakeReason::Timer);
		epaper_frame_timing_last.boot_to_wifi_ms = 3000;
		epaper_frame_wake_journal_checkpoint(EpaperWakeStage::Wifi);
		epaper_frame_timing_begin_wake(EpaperWakeReason::Button);

		ASSERT_EQ(wake_log_append_count, appends_before + 1);
		EXPECT_EQ(last_logged_record.result, EpaperWakeResult::Interrupted);
		EXPECT_EQ(last_logged_record.last_stage, EpaperWakeStage::Wifi);
		EXPECT_EQ(last_logged_record.timing.boot_to_wifi_ms, 3000u);
		epaper_frame_wake_journal_finalize(EpaperWakeResult::Skipped, 3800, 0);
}

TEST(EpaperWakeJournal, RetainsBatchTimingAndSleepRequest) {
		epaper_frame_timing_begin_wake(EpaperWakeReason::Timer);
		epaper_frame_timing_record_batch_request(120);
		epaper_frame_timing_record_batch_request(300);
		epaper_frame_timing_last.batch_manifest_status =
				EpaperBatchManifestStatus::FailedFetch;
		epaper_frame_timing_last.batch_fallback_used = true;
		epaper_frame_wake_journal_finalize(EpaperWakeResult::Updated, 3800, 0);
		EXPECT_EQ(last_logged_record.timing.batch_http_ms, 420u);
		EXPECT_EQ(last_logged_record.timing.batch_slowest_request_ms, 300u);
		EXPECT_EQ(last_logged_record.timing.batch_manifest_status,
				EpaperBatchManifestStatus::FailedFetch);
		EXPECT_TRUE(last_logged_record.timing.batch_fallback_used);

		epaper_frame_timing_record_sleep_request(600);
		epaper_frame_timing_begin_wake(EpaperWakeReason::Button);
		EXPECT_TRUE(epaper_frame_timing_last.previous_sleep_requested);
		EXPECT_EQ(epaper_frame_timing_last.previous_requested_sleep_s, 600u);
		epaper_frame_wake_journal_finalize(EpaperWakeResult::Skipped, 3800, 0);
}
