#include <gtest/gtest.h>
#include "../tools/c6-updater/c6_update_policy.h"

TEST(C6UpdatePolicy, WritesOnlyForKnownOlderVersion) {
    constexpr C6Version target{2, 12, 13};
    EXPECT_EQ(c6_update_decision(true, {2, 3, 2}, target), C6Decision::Older);
    EXPECT_EQ(c6_update_decision(true, {2, 12, 13}, target), C6Decision::Same);
    EXPECT_EQ(c6_update_decision(true, {2, 12, 14}, target), C6Decision::Newer);
    EXPECT_EQ(c6_update_decision(true, {3, 0, 0}, target), C6Decision::Newer);
    EXPECT_EQ(c6_update_decision(false, {2, 3, 2}, target), C6Decision::Unknown);
    EXPECT_EQ(c6_update_decision(true, {0, 0, 0}, target), C6Decision::Unknown);
}

TEST(C6UpdatePolicy, RestoreRequiresExpectedOtaSlotsInEitherOrder) {
    EXPECT_TRUE(c6_restore_layout_matches(0x10000, 0x640000, 0x650000, 0x640000));
    EXPECT_TRUE(c6_restore_layout_matches(0x650000, 0x640000, 0x10000, 0x640000));
    EXPECT_FALSE(c6_restore_layout_matches(0x10000, 0x640000, 0x10000, 0x640000));
    EXPECT_FALSE(c6_restore_layout_matches(0x10000, 0x640000, 0x650000, 0x630000));
    EXPECT_FALSE(c6_restore_layout_matches(0x20000, 0x640000, 0x650000, 0x640000));
}
