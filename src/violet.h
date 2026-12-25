// violet.h - SHRINKING VIOLET: an all-in-one shoegaze box (inspired by all-in-one "shoegazer" pedals).
//
//   Chorale   chorus depth; Chorale Mode Detune (two static detuned voices, subtle) or Classic (swirling LFO)
//   Fuzz      a thick distortion with its own on/off (Fuzz On), before the reverbs
//   Layer     octave up + octave down voices sent into the reverb
//   Bloom     a long, swelling pad reverb
//   Hollow    a low-pass over everything, from open to muffled
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "blocks.h"

namespace m6 {

class Violet
{
public:
    void prepare(float sr)
    {
        sr_ = sr;
        for (auto& d : ch_) d.prepare((int)(0.04f * sr) + 8);
        verb_.prepare(sr, 2.4f);
        up_.prepare(sr); down_.prepare(sr);
        up_.setSemis(12.0f); down_.setSemis(-12.0f);
        lfo_.setHz(0.9f, sr); slow_.setHz(0.13f, sr);
        for (int c = 0; c < 2; ++c) hollow_[c].setSampleRate(sr);
        reset();
    }
    void reset()
    {
        for (auto& d : ch_) d.reset();
        verb_.reset(); up_.reset(); down_.reset();
        for (int c = 0; c < 2; ++c) { hollow_[c].reset(); fzHp_[c].reset(); fzLp_[c].reset(); }
    }
    void set(float hollow, float chorale, int choraleMode, float layer, float bloom, float fuzz, bool fuzzOn)
    {
        chorale_ = clampf(chorale, 0.0f, 1.0f); classic_ = choraleMode == 1;
        layer_ = clampf(layer, 0.0f, 1.0f); bloom_ = clampf(bloom, 0.0f, 1.0f);
        fuzzOn_ = fuzzOn;
        fuzzG_ = dbToGain(6.0f + clampf(fuzz, 0.0f, 1.0f) * 36.0f);
        fuzzOut_ = 0.42f * dbToGain(-6.0f * clampf(fuzz, 0.0f, 1.0f));
        verb_.set(1.5f + bloom_ * 0.9f, 1.2f + bloom_ * 11.0f, 0.45f, 0.6f, false);
        const float hz = 18000.0f * std::pow(450.0f / 18000.0f, clampf(hollow, 0.0f, 1.0f));
        for (int c = 0; c < 2; ++c) { hollow_[c].set(hz, 0.15f); fzHp_[c].setLP(120.0f, sr_); fzLp_[c].setLP(5200.0f, sr_); }
    }
    void process(float& l, float& r)
    {
        const float in[2] = { l, r };
        float x[2];
        // Chorale.
        const float s = Phasor::sine(lfo_.tick());
        const float s2 = Phasor::sine(slow_.tick());
        for (int c = 0; c < 2; ++c)
        {
            ch_[c].write(in[c]);
            float d;
            if (classic_) d = (0.007f + 0.004f * chorale_ * (c ? -s : s)) * sr_;
            else          d = (0.011f + 0.0016f * chorale_ * (c ? s2 : -s2)) * sr_;   // slow drift = detune
            const float w = ch_[c].readLinear(d);
            x[c] = in[c] * (1.0f - 0.45f * chorale_) + w * 0.85f * chorale_;
        }
        // Fuzz.
        if (fuzzOn_)
            for (int c = 0; c < 2; ++c)
                x[c] = fzLp_[c].lp(fastTanh(fzHp_[c].hp(x[c]) * fuzzG_)) * fuzzOut_ * 0.55f;
        // Layer + Bloom into one reverb.
        const float mono = 0.5f * (x[0] + x[1]);
        const float oct = layer_ > 0.001f ? (up_.process(mono) * 0.6f + down_.process(mono) * 0.8f) * layer_ : 0.0f;
        float rl, rr;
        verb_.process(x[0] * (0.25f + bloom_) + oct, x[1] * (0.25f + bloom_) + oct, rl, rr);
        const float wet = 0.35f + 0.8f * std::fmax(bloom_, layer_);
        for (int c = 0; c < 2; ++c)
        {
            float lp, bp, hp;
            hollow_[c].processAll(x[c] + (c ? rr : rl) * wet, lp, bp, hp);
            x[c] = lp;
        }
        l = x[0]; r = x[1];
    }
private:
    float sr_ = 44100.0f, chorale_ = 0.4f, layer_ = 0.3f, bloom_ = 0.5f, fuzzG_ = 1.0f, fuzzOut_ = 0.4f;
    bool  classic_ = false, fuzzOn_ = false;
    mpc::dsp::DelayLine ch_[2];
    Verb4 verb_;
    Pitch up_, down_;
    Phasor lfo_, slow_;
    mpc::dsp::SVF hollow_[2];
    OnePole fzHp_[2], fzLp_[2];
};

} // namespace m6
