#include <unity.h>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include "speed.h"

static void test_resolution_validity() {
    TEST_ASSERT_FALSE(validResolution(0));
    for (int d = 1; d <= 10; ++d) TEST_ASSERT_TRUE(validResolution(d));
    TEST_ASSERT_FALSE(validResolution(11));
    TEST_ASSERT_FALSE(validResolution(-1));
}
static void test_conversion_for_value_1_and_A() {
    // 2022h＝1：單位 1 r/min；2022h＝A（10）：單位 0.1 r/min（V4 RS485 p.14、p.7）
    TEST_ASSERT_EQUAL_INT16(30, rpmToRaw(30.0f, 1));
    TEST_ASSERT_EQUAL_INT16(300, rpmToRaw(30.0f, 10));
    TEST_ASSERT_EQUAL_INT16(100, limitRawFor(1));
    TEST_ASSERT_EQUAL_INT16(1000, limitRawFor(10));
    TEST_ASSERT_EQUAL_INT16(-15, rpmToRaw(-15.0f, 1));
    TEST_ASSERT_EQUAL_INT16(-150, rpmToRaw(-15.0f, 10));
    TEST_ASSERT_EQUAL_INT16(0, rpmToRaw(0.0f, 10));
}
static void test_conversion_other_divisors_and_rounding() {
    TEST_ASSERT_EQUAL_INT16(60, rpmToRaw(30.0f, 2));
    TEST_ASSERT_EQUAL_INT16(150, rpmToRaw(30.0f, 5));
    TEST_ASSERT_EQUAL_INT16(2, rpmToRaw(0.25f, 8));
    TEST_ASSERT_EQUAL_INT16(32767, rpmToRaw(100000.0f, 10));   // 飽和，不溢位
    TEST_ASSERT_EQUAL_INT16(-32768, rpmToRaw(-100000.0f, 10));
}
static void test_throttle_mapping() {
    const float L = kSpeedLimitRpm;
    TEST_ASSERT_EQUAL_FLOAT(0.0f, throttleToRpm(1500, kDeadband, L));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, throttleToRpm(1500 + kDeadband, kDeadband, L));   // 死區邊界
    TEST_ASSERT_EQUAL_FLOAT(0.0f, throttleToRpm(1500 - kDeadband, kDeadband, L));
    TEST_ASSERT_TRUE(throttleToRpm(1500 + kDeadband + 1, kDeadband, L) > 0.0f);
    TEST_ASSERT_TRUE(throttleToRpm(1500 - kDeadband - 1, kDeadband, L) < 0.0f);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, L, throttleToRpm(2000, kDeadband, L));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, -L, throttleToRpm(1000, kDeadband, L));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, L, throttleToRpm(2400, kDeadband, L));          // 超出範圍被夾住
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, -L, throttleToRpm(0, kDeadband, L));
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, L / 2.0f, throttleToRpm(1500 + kDeadband + (500 - kDeadband) / 2, kDeadband, L));
}
static void test_speed_knob_mapping_is_linear_and_clamped() {
    struct Case { int raw; float rpm; };
    const Case cases[] = {{0, 30}, {999, 30}, {1000, 30}, {1001, 30.06f}, {1250, 45},
                          {1500, 60}, {1750, 75}, {1999, 89.94f}, {2000, 90}, {2001, 90}, {65535, 90}};
    for (const auto& c : cases) {
        TEST_ASSERT_FLOAT_WITHIN(0.001f, c.rpm, speedKnobToRpm(c.raw));
    }
}

static void test_steering_ratio_deadband_half_and_full_throw() {
    struct Case { int raw; float ratio; };
    const Case cases[] = {{0, -1}, {1099, -1}, {1100, -1}, {1280, -0.5f},
                          {1459, -1.0f / 360}, {1460, 0}, {1500, 0}, {1540, 0},
                          {1541, 1.0f / 360}, {1720, 0.5f}, {1900, 1}, {1901, 1}, {2400, 1}};
    for (const auto& c : cases) {
        TEST_ASSERT_FLOAT_WITHIN(0.0001f, c.ratio, steeringRatio(c.raw, kDeadband));
    }
}

static void test_mixed_targets_are_bounded_mirrored_and_never_reverse_one_wheel() {
    for (float knob : {30.0f, 60.0f, 90.0f}) {
        for (int throttle = -10; throttle <= 10; ++throttle) {
            const float rpm = knob * throttle / 10.0f;
            for (int steering = 0; steering <= 10; ++steering) {
                const float ratio = steering / 10.0f;
                const auto right = mixWheelTargets(rpm, ratio, knob, kSpeedLimitRpm);
                const auto left = mixWheelTargets(rpm, -ratio, knob, kSpeedLimitRpm);
                TEST_ASSERT_TRUE(std::fabs(right.left) <= 100.0f && std::fabs(right.right) <= 100.0f);
                TEST_ASSERT_EQUAL_FLOAT(right.left, left.right);
                TEST_ASSERT_EQUAL_FLOAT(right.right, left.left);
                if (throttle < 0) {
                    TEST_ASSERT_TRUE(right.left < 0.0f && right.right <= 0.0f);
                } else {
                    TEST_ASSERT_TRUE(right.left >= 0.0f && right.right >= 0.0f);
                }
            }
        }
    }
}

static void test_slew_rises_linearly_at_3_rpm_per_50ms_to_limit() {
    SlewLimiter s(kSpeedLimitRpm, kSlewRpmPerSec);
    float v = s.step(kSpeedLimitRpm, 50);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 3.0f, v);
    for (int ms = 100; ms <= 500; ms += 50) v = s.step(kSpeedLimitRpm, 50);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 30.0f, v);
    for (int ms = 550; ms <= 1650; ms += 50) v = s.step(kSpeedLimitRpm, 50);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 99.0f, v);
    v = s.step(kSpeedLimitRpm, 50);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 100.0f, v);
}
static void test_slew_decelerates_at_same_rate_and_handles_reverse() {
    SlewLimiter s(kSpeedLimitRpm, kSlewRpmPerSec);
    s.step(100.0f, 2000);
    float v = s.step(0.0f, 500);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 70.0f, v);
    v = s.step(0.0f, 1200);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 0.0f, v);
    v = s.step(-100.0f, 1000);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, -60.0f, v);
}
static void test_slew_clamps_target_and_resets() {
    SlewLimiter s(kSpeedLimitRpm, kSlewRpmPerSec);
    float v = s.step(500.0f, 100000);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, kSpeedLimitRpm, v);
    s.reset();
    TEST_ASSERT_EQUAL_FLOAT(0.0f, s.value());
    TEST_ASSERT_EQUAL_FLOAT(0.0f, s.step(0.0f, 0));
}
static void test_overspeed_threshold_tracks_knob_and_caps_outer_wheel() {
    struct Case { int ch3, threshold01; };
    const Case cases[] = {{1000, 540}, {1010, 550}, {1500, 1080},
                          {1611, 1199}, {1612, 1200}, {2000, 1200}};
    for (const auto& c : cases) {
        TEST_ASSERT_EQUAL_INT(c.threshold01, overspeedLimit01(overspeedTargetRpm(speedKnobToRpm(c.ch3), kSpeedLimitRpm)));
    }
    for (int ch3 = 1000; ch3 <= 2000; ++ch3) {
        const int expected = std::min(1200, 540 + (ch3 - 1000) * 108 / 100);
        TEST_ASSERT_EQUAL_INT(expected, overspeedLimit01(overspeedTargetRpm(speedKnobToRpm(ch3), kSpeedLimitRpm)));
    }
    TEST_ASSERT_EQUAL_INT(960, overspeedLimit01(overspeedTargetRpm(90.0f, 80.0f)));
}
static void test_constants_are_the_agreed_defaults() {
    TEST_ASSERT_EQUAL_FLOAT(100.0f, kSpeedLimitRpm);
    TEST_ASSERT_EQUAL_INT(2, kSpeedKnobChannel);
    TEST_ASSERT_EQUAL_FLOAT(60.0f, kSlewRpmPerSec);                 // 每 50 ms 3.0 r/min
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 3.0f, kSlewRpmPerSec * (kControlPeriodMs / 1000.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.2f, kOverspeedFactor);               // 使用者決定（2026-11-23）：1.5 → 1.2
    TEST_ASSERT_EQUAL_INT(40, kDeadband);
    TEST_ASSERT_EQUAL_INT(1700, kArmOnThreshold);
    TEST_ASSERT_EQUAL_UINT32(50, kControlPeriodMs);
    TEST_ASSERT_EQUAL_UINT32(100, kKeepaliveMaxMs);
    TEST_ASSERT_EQUAL_UINT16(500, kOfflineWriteMs);
    TEST_ASSERT_EQUAL_INT(30, kTorqueStopLimit01A);
    TEST_ASSERT_FALSE(kSteeringEnabled);
    TEST_ASSERT_EQUAL_INT(1, kSteerInputSign);  // 假設右推＝2000，待 dryrun 確認
}

void run_speed_tests() {
    RUN_TEST(test_resolution_validity);
    RUN_TEST(test_conversion_for_value_1_and_A);
    RUN_TEST(test_conversion_other_divisors_and_rounding);
    RUN_TEST(test_throttle_mapping);
    RUN_TEST(test_speed_knob_mapping_is_linear_and_clamped);
    RUN_TEST(test_steering_ratio_deadband_half_and_full_throw);
    RUN_TEST(test_mixed_targets_are_bounded_mirrored_and_never_reverse_one_wheel);
    RUN_TEST(test_slew_rises_linearly_at_3_rpm_per_50ms_to_limit);
    RUN_TEST(test_slew_decelerates_at_same_rate_and_handles_reverse);
    RUN_TEST(test_slew_clamps_target_and_resets);
    RUN_TEST(test_overspeed_threshold_tracks_knob_and_caps_outer_wheel);
    RUN_TEST(test_constants_are_the_agreed_defaults);
}
