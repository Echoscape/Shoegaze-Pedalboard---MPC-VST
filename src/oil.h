// oil.h - OIL SLICK: a stereo oil-can style delay (inspired by oil-can delay emulations).
//
//   Modern   clean-ish repeats, 20 ms .. 1 s (or tempo synced), gentle wobble
//   Organ    a fixed ~21 ms delay with deep, fast modulation: the warbly "organ" tone of old oil cans
//   Vintage  dark, saturated repeats with a lopsided wobble
// Fluid = modulation depth, Rate = modulation speed, Feedback = repeats, Tone = repeat brightness,
// Oil Hold = infinite repeats (new input stops entering). Repeats ring on after the pedal is turned off.
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "dsp/delay_line.h"

namespace m6 {

class OilSlick
{
public:
    void prepare(float sr)
    {
        sr_ = sr;
        for (auto& d : dl_) d.prepare((int)(sr * 2.05f) + 8);
        timeS_.setTime(140.0f, sr);
        reset();
    }
    void reset()
    {
        for (auto& d : dl_) d.reset();
        for (int c = 0; c < 2; ++c) { lp_[c].reset(); hp_[c].reset(); fb_[c] = 0.0f; }
        lfo_.phase = 0.0f; timeS_.snap(timeT_);
    }
    void set(int mode, float timeSamples, float feedback, float fluid, float rateHz, float tone, float mix, bool hold)
    {
        mode_ = mode < 0 ? 0 : (mode > 2 ? 2 : mode);
        timeT_ = mode_ == 1 ? 0.021f * sr_ : clampf(timeSamples, 0.02f * sr_, 2.0f * sr_);
        fbk_ = hold ? 1.0f : clampf(feedback, 0.0f, 1.0f) * (mode_ == 1 ? 0.7f : 1.02f);
        hold_ = hold;
        depth_ = clampf(fluid, 0.0f, 1.0f) * (mode_ == 1 ? 0.0035f : 0.0022f) * sr_;
        lfo_.setHz(mode_ == 1 ? 1.5f + rateHz : rateHz, sr_);
        float toneHz = 1500.0f * std::pow(9.0f, clampf(tone, 0.0f, 1.0f));
        if (mode_ == 2) toneHz *= 0.45f;
        for (int c = 0; c < 2; ++c) { lp_[c].setLP(toneHz, sr_); hp_[c].setLP(mode_ == 2 ? 160.0f : 70.0f, sr_); }
        mix_ = clampf(mix, 0.0f, 1.0f);
    }
    // feed: 0..1 how much input enters the delay (0 while the pedal is off, so repeats ring out).
    // on: 0..1 crossfade of the pedal's dry / wet balance. Returns the wet level for the tail tracker.
    void process(float& l, float& r, float feed, float on, float& wetL, float& wetR)
    {
        const float t = timeS_.next(timeT_);
        const float p = lfo_.tick();
        const float s = Phasor::sine(p);
        const float sR = Phasor::sine(p + 0.25f);
        float wob = s, wobR = sR;
        if (mode_ == 2) { wob = s > 0 ? s : s * 0.4f; wobR = sR > 0 ? sR : sR * 0.4f; }     // lopsided can
        const float inGain = hold_ ? 0.0f : feed;
        const float in[2] = { l * inGain, r * inGain };
        float w[2];
        const float tt[2] = { t + depth_ * (1.0f + wob), t * 1.031f + depth_ * (1.0f + wobR) };
        for (int c = 0; c < 2; ++c)
        {
            const float y = dl_[c].readLinear(tt[c] + 2.0f);
            float f = hp_[c].hp(lp_[c].lp(y));
            if (mode_ != 0 || fbk_ > 0.9f) f = fastTanh(f * 1.2f) * 0.84f;          // can saturation / runaway tamer
            const float cross = fb_[1 - c] * 0.18f;
            dl_[c].write(in[c] + flushDenormal(f * fbk_ + cross * fbk_));
            fb_[c] = f;
            w[c] = y;
        }
        wetL = w[0]; wetR = w[1];
        const float dryG = 1.0f - on * (mix_ > 0.5f ? 2.0f * (mix_ - 0.5f) : 0.0f);
        const float wetG = mix_ < 0.5f ? 2.0f * mix_ : 1.0f;
        l = l * dryG + w[0] * wetG;
        r = r * dryG + w[1] * wetG;
    }
private:
    float sr_ = 44100.0f, timeT_ = 10000.0f, fbk_ = 0.4f, depth_ = 0.0f, mix_ = 0.35f;
    int   mode_ = 0;
    bool  hold_ = false;
    mpc::dsp::DelayLine dl_[2];
    OnePole lp_[2], hp_[2];
    float fb_[2] = {0, 0};
    Phasor lfo_;
    Smooth timeS_;
};

} // namespace m6
