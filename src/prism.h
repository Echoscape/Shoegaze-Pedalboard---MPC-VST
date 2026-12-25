// prism.h - PRISM: three parallel drives, tracked like three takes (inspired by triple-tracker distortions).
//
//   Purple  the core: hard-clipped, compressed and heaviest (Gain / Vol / Tone), centre.
//   Green   a smoother overdrive with its own short delay (Time / Decay), leaning left.
//   Blue    a brighter, fuzzier voice with its own delay (Time / Decay), leaning right.
//   Deviate wanders the two delay times randomly: doubling, chorus, flange or a broken vibrato.
// Short times and little Decay sound like extra tracked guitars; long times give slap-back echoes.
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "dsp/delay_line.h"

namespace m6 {

struct DriveVoice
{
    OnePole hp, tone; float gain = 1.0f, vol = 1.0f;
    void set(float sr, float gainKnob, float volKnob, float toneKnob, float maxDb, float hpHz)
    {
        gain = dbToGain(2.0f + clampf(gainKnob, 0.0f, 1.0f) * maxDb);
        vol = clampf(volKnob, 0.0f, 1.0f) * 1.4f;
        hp.setLP(hpHz, sr);
        tone.setLP(700.0f * std::pow(18.0f, clampf(toneKnob, 0.0f, 1.0f)), sr);
    }
};

class Prism
{
public:
    void prepare(float sr)
    {
        sr_ = sr;
        for (auto& d : dly_) d.prepare((int)(0.42f * sr) + 8);
        wanderG_.setTime(180.0f, sr); wanderB_.setTime(220.0f, sr);
        reset();
    }
    void reset()
    {
        for (auto& d : dly_) d.reset();
        for (int i = 0; i < 3; ++i) { v_[i].hp.reset(); v_[i].tone.reset(); }
        fbG_ = fbB_ = 0.0f; wanderCount_ = 0;
    }
    // Knobs 0..1; times 0..1 map to 0..400 ms.
    void set(const float* k /* 14 values: pG pV pT gG gV gT gTime gDecay bG bV bT bTime bDecay deviate */)
    {
        v_[0].set(sr_, k[0], k[1], k[2], 44.0f, 90.0f);
        v_[1].set(sr_, k[3], k[4], k[5], 30.0f, 140.0f);
        v_[2].set(sr_, k[8], k[9], k[10], 38.0f, 220.0f);
        timeG_ = 0.4f * sr_ * k[6] * k[6] + 0.002f * sr_;
        timeB_ = 0.4f * sr_ * k[11] * k[11] + 0.003f * sr_;
        decG_ = clampf(k[7], 0.0f, 1.0f) * 0.85f;
        decB_ = clampf(k[12], 0.0f, 1.0f) * 0.85f;
        dev_ = clampf(k[13], 0.0f, 1.0f);
    }
    void process(float& l, float& r)
    {
        const float x = 0.5f * (l + r);
        // Deviate: a new random target for each delay a few times a second, smoothed.
        if (--wanderCount_ <= 0) { wanderCount_ = (int)(sr_ * 0.09f); tgtG_ = rng_.bipolar(); tgtB_ = rng_.bipolar(); }
        const float wG = wanderG_.next(tgtG_) * dev_ * 0.012f * sr_;
        const float wB = wanderB_.next(tgtB_) * dev_ * 0.012f * sr_;

        // Purple: hard clip, compressed.
        float p = v_[0].hp.hp(x) * v_[0].gain;
        p = clampf(fastTanh(p * 1.5f), -0.8f, 0.8f) * 1.2f;
        p = v_[0].tone.lp(p) * v_[0].vol;
        // Green: soft asymmetric overdrive.
        float g = v_[1].hp.hp(x) * v_[1].gain;
        g = fastTanh(g + 0.2f) - 0.197f;
        g = v_[1].tone.lp(g) * v_[1].vol;
        // Blue: fuzz with a rectified edge, brighter.
        float b = v_[2].hp.hp(x) * v_[2].gain;
        b = fastTanh(b) * 0.7f + 0.3f * fastTanh(std::fabs(b) * 2.0f - 0.5f);
        b = v_[2].tone.lp(b) * v_[2].vol;

        dly_[0].write(g + flushDenormal(fbG_) * decG_);
        dly_[1].write(b + flushDenormal(fbB_) * decB_);
        const float gd = dly_[0].readLinear(clampf(timeG_ + wG, 2.0f, 0.41f * sr_));
        const float bd = dly_[1].readLinear(clampf(timeB_ + wB, 2.0f, 0.41f * sr_));
        fbG_ = gd; fbB_ = bd;

        l = (p * 0.6f + gd * 0.75f + bd * 0.3f) * 0.24f;
        r = (p * 0.6f + gd * 0.3f + bd * 0.75f) * 0.24f;
    }
private:
    float sr_ = 44100.0f, timeG_ = 100.0f, timeB_ = 140.0f, decG_ = 0.0f, decB_ = 0.0f, dev_ = 0.0f;
    float fbG_ = 0.0f, fbB_ = 0.0f, tgtG_ = 0.0f, tgtB_ = 0.0f;
    int   wanderCount_ = 0;
    DriveVoice v_[3];
    mpc::dsp::DelayLine dly_[2];
    Smooth wanderG_, wanderB_;
    Rng rng_;
};

} // namespace m6
