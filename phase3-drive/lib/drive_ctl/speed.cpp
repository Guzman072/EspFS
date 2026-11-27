#include "speed.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kArcOuterRatio = 1.5f;
}

bool validResolution(int d) { return d >= 1 && d <= 10; }

int16_t rpmToRaw(float rpm, int d) {
    const float raw = std::round(rpm * static_cast<float>(d));
    if (raw > 32767.0f) return 32767;
    if (raw < -32768.0f) return -32768;
    return static_cast<int16_t>(raw);
}

int16_t limitRawFor(int d) { return rpmToRaw(kSpeedLimitRpm, d); }

float overspeedTargetRpm(float knobRpm, float limitRpm) {
    const float cap = std::min(limitRpm, kSpeedLimitRpm);
    return std::min(cap, kArcOuterRatio * knobRpm);
}

int overspeedLimit01(float basisRpm) { return static_cast<int>(basisRpm * kOverspeedFactor * 10.0f); }

static float channelRatio(int value, int deadband, int fullOffset) {
    const int offset = value - kIbusCenter;
    const int magnitude = std::min(std::abs(offset), fullOffset);
    if (magnitude <= deadband) return 0.0f;
    const float ratio = static_cast<float>(magnitude - deadband) / (fullOffset - deadband);
    return offset < 0 ? -ratio : ratio;
}

float throttleToRpm(int ibusValue, int deadband, float limitRpm) {
    return channelRatio(ibusValue, deadband, kIbusHalfRange) * limitRpm;
}

float speedKnobToRpm(int ibusValue) {
    const int value = std::max(kChannelValidMin, std::min(ibusValue, kChannelValidMax));
    const float ratio = static_cast<float>(value - kChannelValidMin) / (kChannelValidMax - kChannelValidMin);
    return kSpeedKnobMinRpm + (kSpeedKnobMaxRpm - kSpeedKnobMinRpm) * ratio;
}

float steeringRatio(int ibusValue, int deadband) {
    return channelRatio(ibusValue, deadband, kSteerFullOffset) * kSteerInputSign;
}

WheelTargets mixWheelTargets(float throttleRpm, float steer, float knobRpm, float limitRpm) {
    const float cap = std::min(limitRpm, kSpeedLimitRpm);
    const auto capWheel = [cap](float rpm) { return std::max(-cap, std::min(rpm, cap)); };
    if (steer == 0.0f) {
        const float straight = capWheel(throttleRpm);
        return {straight, straight, SteerMode::Off};
    }

    const float s = std::fabs(steer);
    const bool arc = throttleRpm == 0.0f;
    const SteerMode mode = arc ? SteerMode::Arc : SteerMode::Single;
    const float inner = capWheel(arc ? knobRpm * s : throttleRpm * (1.0f - s));
    const float outer = capWheel(arc ? kArcOuterRatio * knobRpm * s : throttleRpm);
    return steer < 0.0f ? WheelTargets{inner, outer, mode} : WheelTargets{outer, inner, mode};
}

float SlewLimiter::step(float targetRpm, uint32_t dtMs) {
    if (targetRpm > limit_) targetRpm = limit_;
    if (targetRpm < -limit_) targetRpm = -limit_;
    const float maxDelta = rate_ * (static_cast<float>(dtMs) / 1000.0f);
    const float diff = targetRpm - value_;
    if (std::fabs(diff) <= maxDelta) {
        value_ = targetRpm;
    } else {
        value_ += diff > 0 ? maxDelta : -maxDelta;
    }
    return value_;
}
