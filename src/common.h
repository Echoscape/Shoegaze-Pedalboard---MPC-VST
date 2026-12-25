// common.h - small shared pieces for Model 6's pedal engines.
// SPDX-License-Identifier: MIT
#pragma once

#include "dsp/math.h"
#include "dsp/biquad.h"
#include <cmath>
#include <cstdint>

namespace m6 {

using mpc::dsp::Biquad;
using mpc::dsp::BiquadCoeffs;
using mpc::dsp::fastTanh;
using mpc::dsp::flushDenormal;
using mpc::dsp::fastSin01;

constexpr float kPi  = 3.14159265358979f;
constexpr float kTau = 6.28318530717959f;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float dbToGain(float db) { return std::pow(10.0f, db * 0.05f); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

// One-pole smoother toward a target (per sample).
struct Smooth
{
    float v = 0.0f, c = 0.002f;
    void  setTime(float ms, float sr) { c = mpc::dsp::onePoleCoeff(ms, sr); }
    void  snap(float x) { v = x; }
    float next(float target) { v += c * (target - v); return v; }
};

// One-pole lowpass / highpass (cheap tone shaping).
struct OnePole
{
    float z = 0.0f, a = 1.0f;
    void  setLP(float hz, float sr) { hz = clampf(hz, 5.0f, 0.45f * sr); a = 1.0f - std::exp(-kTau * hz / sr); }
    float lp(float x) { z += a * (x - z); return z; }
    float hp(float x) { z += a * (x - z); return x - z; }
    void  reset() { z = 0.0f; }
};

// Envelope follower (peak, separate attack / release).
struct Envelope
{
    float e = 0.0f, att = 0.01f, rel = 0.001f;
    void  set(float attackMs, float releaseMs, float sr)
    {
        att = mpc::dsp::onePoleCoeff(attackMs, sr);
        rel = mpc::dsp::onePoleCoeff(releaseMs, sr);
    }
    float process(float x)
    {
        const float a = std::fabs(x);
        e += (a > e ? att : rel) * (a - e);
        return e;
    }
    void reset() { e = 0.0f; }
};

// Free-running LFO phase with a cheap sine.
struct Phasor
{
    float phase = 0.0f, inc = 0.0f;
    void  setHz(float hz, float sr) { inc = clampf(hz / sr, 0.0f, 0.25f); }
    float tick() { phase += inc; if (phase >= 1.0f) phase -= 1.0f; return phase; }
    static float sine(float p) { return fastSin01(p); }                         // -1..1
    static float tri(float p) { return 4.0f * std::fabs(p - 0.5f) - 1.0f; }     // -1..1
};

// Tiny deterministic random source (audio-thread safe).
struct Rng
{
    uint32_t s = 0x12345678u;
    float next01() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float)(s >> 8) * (1.0f / 16777216.0f); }
    float bipolar() { return next01() * 2.0f - 1.0f; }
};

// First-order allpass (phaser / vibe stages). a in (-1, 1).
struct Allpass1
{
    float z = 0.0f;
    float process(float x, float a) { const float y = -a * x + z; z = x + a * y; return y; }
    void  reset() { z = 0.0f; }
};
inline float allpassCoef(float hz, float sr)
{
    const float t = std::tan(kPi * clampf(hz, 10.0f, 0.45f * sr) / sr);
    return (t - 1.0f) / (t + 1.0f);
}

} // namespace m6
