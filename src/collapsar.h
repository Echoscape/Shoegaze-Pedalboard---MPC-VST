// collapsar.h - COLLAPSAR: a lo-fi pad reverb for slow swells (inspired by stereo "soundscape" pad reverbs).
//
// in -> Lag (pre-delay, with Multiply = its own feedback loop) -> two pitch voices (Pitch 1 / Pitch 2,
// +/- 2 octaves) -> a long reverb (Decay; fully up = freeze) -> Crush (left = saturate, right = bit crush)
// -> Filter (left = low-pass, right = high-pass) -> Spread (stereo width) -> Star Vol, Star Mix.
// The reverb rings on after the pedal is switched off.
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "blocks.h"
#include "dsp/svf.h"

namespace m6 {

class Collapsar
{
public:
    void prepare(float sr)
    {
        sr_ = sr;
        verb_.prepare(sr, 2.4f);
        for (auto& d : lag_) d.prepare((int)(sr * 1.02f) + 8);
        p1_.prepare(sr); p2_.prepare(sr);
        for (auto& f : filt_) f.setSampleRate(sr);
        reset();
    }
    void reset()
    {
        verb_.reset(); for (auto& d : lag_) d.reset(); p1_.reset(); p2_.reset();
        for (auto& f : filt_) f.reset();
        lfb_[0] = lfb_[1] = 0.0f;
    }
    void set(float filter /*-1..1*/, float pitch1, float pitch2, float crush /*-1..1*/, float lagMs, float multiply,
             float decay, float volDb, float mix, float spread)
    {
        filter_ = clampf(filter, -1.0f, 1.0f);
        if (filter_ < -0.02f) { lpMode_ = true;  filtHz_ = 18000.0f * std::pow(250.0f / 18000.0f, -filter_); }
        else if (filter_ > 0.02f) { lpMode_ = false; filtHz_ = 20.0f * std::pow(2500.0f / 20.0f, filter_); }
        else { filtHz_ = 0.0f; }
        for (auto& f : filt_) f.set(filtHz_ > 0.0f ? filtHz_ : 1000.0f, 0.25f);
        p1_.setSemis(pitch1); p2_.setSemis(pitch2);
        pitchOn1_ = std::fabs(pitch1) > 0.01f; pitchOn2_ = std::fabs(pitch2) > 0.01f;
        crush_ = clampf(crush, -1.0f, 1.0f);
        sat_ = 1.0f + std::fmax(0.0f, -crush_) * 8.0f;
        for (auto& c : cr_) c.set(16.0f - std::fmax(0.0f, crush_) * 12.0f, 1 + (int)(std::fmax(0.0f, crush_) * 9.0f));
        lagT_ = clampf(lagMs, 0.0f, 1000.0f) * 0.001f * sr_ + 2.0f;
        mult_ = clampf(multiply, 0.0f, 1.0f) * 0.92f;
        const float d = clampf(decay, 0.0f, 1.0f);
        verb_.set(2.2f, 0.8f + d * d * 28.0f, 0.35f, 0.5f, d >= 0.995f);
        vol_ = dbToGain(volDb); mix_ = clampf(mix, 0.0f, 1.0f); spread_ = clampf(spread, 0.0f, 1.0f);
    }
    void process(float& l, float& r, float feed, float on, float& wetOutL, float& wetOutR)
    {
        const float in[2] = { l * feed, r * feed };
        float lagged[2];
        for (int c = 0; c < 2; ++c)
        {
            lag_[c].write(in[c] + flushDenormal(lfb_[c]) * mult_);
            lagged[c] = lag_[c].readLinear(lagT_ * (c ? 1.013f : 1.0f));
            lfb_[c] = fastTanh(lagged[c]);
        }
        const float mono = 0.5f * (lagged[0] + lagged[1]);
        const float v1 = pitchOn1_ ? p1_.process(mono) : mono;
        const float v2 = pitchOn2_ ? p2_.process(mono) : mono;
        float rl, rr;
        verb_.process(0.5f * lagged[0] + 0.5f * v1, 0.5f * lagged[1] + 0.5f * v2, rl, rr);
        float w[2] = { rl, rr };
        for (int c = 0; c < 2; ++c)
        {
            float y = w[c];
            if (crush_ < -0.02f) y = fastTanh(y * sat_) / fastTanh(sat_);
            else if (crush_ > 0.02f) y = cr_[c].process(y);
            if (filtHz_ > 0.0f) { float lp, bp, hp; filt_[c].processAll(y, lp, bp, hp); y = lpMode_ ? lp : hp; }
            w[c] = y;
        }
        // Spread: mid / side width.
        const float mid = 0.5f * (w[0] + w[1]), side = 0.5f * (w[0] - w[1]) * (spread_ * 2.0f);
        w[0] = (mid + side) * vol_ * 1.6f; w[1] = (mid - side) * vol_ * 1.6f;
        wetOutL = w[0]; wetOutR = w[1];
        const float dryG = 1.0f - on * mix_;
        const float wetG = mix_;
        l = l * (on > 0.0f ? dryG : 1.0f) + w[0] * wetG;
        r = r * (on > 0.0f ? dryG : 1.0f) + w[1] * wetG;
    }
private:
    float sr_ = 44100.0f, filter_ = 0.0f, filtHz_ = 0.0f, crush_ = 0.0f, sat_ = 1.0f, lagT_ = 2.0f, mult_ = 0.0f;
    float vol_ = 1.0f, mix_ = 0.5f, spread_ = 0.5f;
    bool  lpMode_ = true, pitchOn1_ = false, pitchOn2_ = false;
    Verb4 verb_;
    mpc::dsp::DelayLine lag_[2];
    float lfb_[2] = {0, 0};
    Pitch p1_, p2_;
    Crusher cr_[2];
    mpc::dsp::SVF filt_[2];
};

} // namespace m6
