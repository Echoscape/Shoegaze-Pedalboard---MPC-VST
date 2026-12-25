// blocks.h - building blocks shared by the Shoegaze Board pedals.
//
//   Verb4      small stereo FDN reverb: 2 input diffusers per side, 4 modulated delay lines, Hadamard
//              feedback, damping, size, RT60 decay and freeze. Cheap enough to run five at once.
//   Pitch      two-grain pitch shifter (+/- 24 semitones) on a short delay line.
//   Crusher    sample-rate and bit-depth reduction.
//   Tail       keeps a delay / reverb running after its pedal is switched off until it is silent.
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "dsp/delay_line.h"

namespace m6 {

using mpc::dsp::DelayLine;

// Schroeder allpass on a delay line (input diffusion).
struct AllpassDL
{
    DelayLine d; int len = 1; float g = 0.6f;
    void prepare(int n) { d.prepare(n + 2); len = n; }
    void reset() { d.reset(); }
    float process(float x)
    {
        const float z = d.readInt(len);
        const float v = x + g * z;
        d.write(v);
        return z - g * v;
    }
};

class Verb4
{
public:
    void prepare(float sr, float maxSize = 2.4f)
    {
        sr_ = sr;
        static const float base[4] = { 29.7f, 37.1f, 41.1f, 43.7f };   // ms, mutually prime-ish
        for (int i = 0; i < 4; ++i) { baseMs_[i] = base[i]; line_[i].prepare((int)(base[i] * 0.001f * sr * maxSize) + 64); }
        static const float dif[4] = { 4.7f, 3.6f, 5.3f, 2.9f };
        for (int i = 0; i < 4; ++i) diff_[i].prepare((int)(dif[i] * 0.001f * sr));
        lfo_.setHz(0.31f, sr);
        dcL_.setLP(18.0f, sr); dcR_.setLP(18.0f, sr);
        maxSize_ = maxSize;
        set(1.0f, 3.0f, 0.4f, 0.3f, false);
        reset();
    }
    void reset()
    {
        for (auto& l : line_) l.reset();
        for (auto& d : diff_) d.reset();
        for (auto& z : damp_) z = 0.0f;
        dcL_.reset(); dcR_.reset();
    }
    // size 0.3..maxSize (multiplies the line lengths), rt60 seconds, damping 0..1 (1 = dark), mod 0..1.
    void set(float size, float rt60, float damping, float mod, bool freeze)
    {
        size = clampf(size, 0.3f, maxSize_);
        freeze_ = freeze;
        for (int i = 0; i < 4; ++i)
        {
            len_[i] = baseMs_[i] * 0.001f * sr_ * size;
            const float g = std::pow(10.0f, -3.0f * (len_[i] / sr_) / clampf(rt60, 0.05f, 60.0f));
            fb_[i] = freeze ? 1.0f : clampf(g, 0.0f, 0.9995f);
        }
        dampC_ = freeze ? 1.0f : 1.0f - clampf(damping, 0.0f, 0.97f);
        // Energy normalisation: a long decay builds up far more level on sustained input, so the output is
        // scaled by sqrt(1 - g^2), calibrated to unity at about a 3 s decay (shorter decays are not boosted).
        if (!freeze) outGain_ = std::fmin(1.0f, std::sqrt(std::fmax(1.0f - fb_[0] * fb_[0], 0.02f)) * 2.44f);
        modDepth_ = clampf(mod, 0.0f, 1.0f) * 0.0025f * sr_;
    }
    void process(float inL, float inR, float& outL, float& outR)
    {
        if (freeze_) { inL = 0.0f; inR = 0.0f; }
        // DC blocker: the feedback network passes DC with very high gain, so any offset must stay out.
        inL = dcL_.hp(inL); inR = dcR_.hp(inR);
        float a = diff_[1].process(diff_[0].process(inL));
        float b = diff_[3].process(diff_[2].process(inR));
        const float m = Phasor::sine(lfo_.tick()) * modDepth_;
        float y[4];
        y[0] = line_[0].readLinear(len_[0] + m + 2.0f);
        y[1] = line_[1].readLinear(len_[1] - m * 0.7f + 2.0f);
        y[2] = line_[2].readLinear(len_[2] + 2.0f);
        y[3] = line_[3].readLinear(len_[3] - m * 0.4f + 2.0f);
        for (int i = 0; i < 4; ++i) { damp_[i] += dampC_ * (y[i] - damp_[i]); y[i] = damp_[i]; }
        // Hadamard mix (energy preserving, x 0.5).
        const float h0 = 0.5f * (y[0] + y[1] + y[2] + y[3]);
        const float h1 = 0.5f * (y[0] - y[1] + y[2] - y[3]);
        const float h2 = 0.5f * (y[0] + y[1] - y[2] - y[3]);
        const float h3 = 0.5f * (y[0] - y[1] - y[2] + y[3]);
        line_[0].write(flushDenormal(a + h0 * fb_[0]));
        line_[1].write(flushDenormal(b + h1 * fb_[1]));
        line_[2].write(flushDenormal(a + h2 * fb_[2]));
        line_[3].write(flushDenormal(b + h3 * fb_[3]));
        outL = (y[0] + y[2]) * 0.6f * outGain_;
        outR = (y[1] + y[3]) * 0.6f * outGain_;
    }
private:
    float sr_ = 44100.0f, maxSize_ = 2.4f, dampC_ = 0.6f, modDepth_ = 0.0f, outGain_ = 1.0f;
    bool  freeze_ = false;
    float baseMs_[4] = {}, len_[4] = {}, fb_[4] = {}, damp_[4] = {};
    DelayLine line_[4];
    AllpassDL diff_[4];
    Phasor lfo_;
    OnePole dcL_, dcR_;
};

// Two overlapping grains read a short delay line at a changed speed.
class Pitch
{
public:
    void prepare(float sr) { sr_ = sr; win_ = (float)(int)(0.046f * sr); dl_.prepare((int)(win_ * 2) + 8); reset(); }
    void reset() { dl_.reset(); p_ = 0.0f; }
    void setSemis(float s) { ratio_ = std::pow(2.0f, clampf(s, -24.0f, 24.0f) / 12.0f); inc_ = (1.0f - ratio_) / win_; }
    float process(float x)
    {
        dl_.write(x);
        p_ += inc_;
        if (p_ >= 1.0f) p_ -= 1.0f;
        if (p_ < 0.0f) p_ += 1.0f;
        float p2 = p_ + 0.5f; if (p2 >= 1.0f) p2 -= 1.0f;
        const float w1 = 0.5f - 0.5f * fastSin01(p_ + 0.25f);     // sin^2(pi p)
        const float w2 = 1.0f - w1;
        return dl_.readLinear(p_ * win_ + 1.0f) * w1 + dl_.readLinear(p2 * win_ + 1.0f) * w2;
    }
private:
    float sr_ = 44100.0f, win_ = 2000.0f, ratio_ = 1.0f, inc_ = 0.0f, p_ = 0.0f;
    DelayLine dl_;
};

struct Crusher
{
    float hold = 0.0f, levels = 256.0f; int count = 0, every = 1;
    void set(float bits, int downsample) { levels = std::pow(2.0f, clampf(bits, 2.0f, 16.0f) - 1.0f); every = downsample < 1 ? 1 : downsample; }
    float process(float x)
    {
        if (++count >= every) { count = 0; hold = x; }
        return std::round(hold * levels) / levels;
    }
};

// Keeps a time-based pedal running after it is switched off, until its output has been quiet for 1 s.
struct Tail
{
    float level = 0.0f; int quiet = 0, quietMax = 44100; bool active = false;
    void prepare(float sr) { quietMax = (int)sr; }
    // Call per sample with the pedal's on-state and its wet output.
    bool running(bool on) const { return on || active; }
    void track(bool on, float wl, float wr)
    {
        if (on) { active = true; quiet = 0; return; }
        const float a = std::fabs(wl) + std::fabs(wr);
        if (a > 1.0e-4f) quiet = 0; else if (++quiet > quietMax) active = false;
    }
};

} // namespace m6
