// quark.h - QUARK SWARM: a spectral decomposer (inspired by "atomic" spectral-decomposer pedals).
//
// The input is split by 16 band-pass filters (90 Hz .. 7 kHz). Every frame (Speed, or a tempo division)
// the strongest bands are measured: their level, and their pitch from zero crossings. A bank of sine
// oscillators then re-sings them - the sound broken down into its "atoms".
//   Atoms  how many bands survive each frame (few = sparse and glitchy, many = dense and smooth)
//   Mode   Sharp (levels jump each frame: rhythmic glitch) or Smooth (they glide: resonant washes)
//   Blend  wet / dry;  Quark Vol  output level
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "dsp/svf.h"

namespace m6 {

class Quark
{
public:
    static constexpr int N = 16;
    void prepare(float sr)
    {
        sr_ = sr;
        for (int i = 0; i < N; ++i)
        {
            centre_[i] = 90.0f * std::pow(7000.0f / 90.0f, (float)i / (float)(N - 1));
            bank_[i].setSampleRate(sr);
            bank_[i].set(centre_[i], 0.82f);
            env_[i].set(2.0f, 25.0f, sr);
        }
        reset();
    }
    void reset()
    {
        for (int i = 0; i < N; ++i)
        {
            bank_[i].reset(); env_[i].reset(); amp_[i] = tgt_[i] = 0.0f; ph_[i] = 0.0f;
            hz_[i] = centre_[i]; zc_[i] = 0; prev_[i] = 0.0f;
        }
        count_ = 0;
    }
    void set(float atoms, float frameHz, bool smooth, float blend, float volDb)
    {
        keep_ = 2 + (int)(clampf(atoms, 0.0f, 1.0f) * 12.0f);
        frameLen_ = (int)(sr_ / clampf(frameHz, 0.5f, 60.0f));
        smooth_ = smooth;
        blend_ = clampf(blend, 0.0f, 1.0f);
        vol_ = dbToGain(volDb);
        slew_ = smooth ? 1.0f / (float)frameLen_ : 1.0f / (0.0015f * sr_);
    }
    void process(float& l, float& r)
    {
        const float x = 0.5f * (l + r);
        for (int i = 0; i < N; ++i)
        {
            float lp, bp, hp; bank_[i].processAll(x, lp, bp, hp);
            env_[i].process(bp);
            if (prev_[i] <= 0.0f && bp > 0.0f) ++zc_[i];
            prev_[i] = bp;
        }
        if (++count_ >= frameLen_) frame();

        float wl = 0.0f, wr = 0.0f;
        for (int i = 0; i < N; ++i)
        {
            amp_[i] += (tgt_[i] - amp_[i]) * slew_;
            if (amp_[i] < 1.0e-5f) continue;
            ph_[i] += hz_[i] / sr_; if (ph_[i] >= 1.0f) ph_[i] -= 1.0f;
            const float s = fastSin01(ph_[i]) * amp_[i];
            if (i & 1) { wl += s * 0.35f; wr += s; } else { wl += s; wr += s * 0.35f; }
        }
        wl *= vol_ * 0.8f; wr *= vol_ * 0.8f;
        l = l * (1.0f - blend_) + wl * blend_;
        r = r * (1.0f - blend_) + wr * blend_;
    }
private:
    void frame()
    {
        const float secs = (float)count_ / sr_;
        // Pick the strongest `keep_` bands.
        float lev[N]; bool on[N];
        for (int i = 0; i < N; ++i) { lev[i] = env_[i].e; on[i] = false; }
        for (int k = 0; k < keep_; ++k)
        {
            int best = -1; float bl = 1.0e-4f;
            for (int i = 0; i < N; ++i) if (!on[i] && lev[i] > bl) { bl = lev[i]; best = i; }
            if (best < 0) break;
            on[best] = true;
        }
        for (int i = 0; i < N; ++i)
        {
            tgt_[i] = on[i] ? lev[i] : 0.0f;
            const float f = (float)zc_[i] / secs;
            if (f > centre_[i] * 0.6f && f < centre_[i] * 1.7f) hz_[i] = f;     // pitch the atom to what it heard
            zc_[i] = 0;
        }
        count_ = 0;
    }

    float sr_ = 44100.0f, blend_ = 0.6f, vol_ = 1.0f, slew_ = 0.01f;
    int   keep_ = 8, frameLen_ = 4410, count_ = 0;
    bool  smooth_ = false;
    float centre_[N] = {}, amp_[N] = {}, tgt_[N] = {}, ph_[N] = {}, hz_[N] = {}, prev_[N] = {};
    int   zc_[N] = {};
    mpc::dsp::SVF bank_[N];
    Envelope env_[N];
};

} // namespace m6
