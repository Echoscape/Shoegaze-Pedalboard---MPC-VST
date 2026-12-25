// sulk.h - SULK: two channels of moody ambience (inspired by two-channel micro-looper / reverb pedals).
//
// WET CHANNEL (Wet Ch on/off)
//   Smear   a diffuse reverb: Time = size and decay, Modify = movement
//   Warp    a delay whose pitch bends and wobbles: Time = delay, Modify = warp depth
//   Rot     a delay that crumbles as it repeats: Time = delay, Modify = how crushed
// LOOPER CHANNEL (Loop Ch on/off) - always listening to the last 4 seconds
//   Stretch replays the last Length at half speed or slower (Loop Mod = how slow): an octave-down smear
//   Reverse replays the last Length backwards
//   Slip    chops the last Length into slices and jumps between them (Loop Mod = slices / chaos)
//   Freeze  stops listening, so the loop holds still
// Both channels pass through Glue (saturation) and Clock (lower = grittier, sample-rate reduced), then Sulk Mix.
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "blocks.h"
#include <vector>

namespace m6 {

class Sulk
{
public:
    void prepare(float sr)
    {
        sr_ = sr;
        bufLen_ = (int)(sr * 4.2f);
        for (auto& b : buf_) b.assign((size_t)bufLen_, 0.0f);
        verb_.prepare(sr, 2.4f);
        for (auto& d : dl_) d.prepare((int)(sr * 1.05f) + 8);
        wobble_.setHz(0.7f, sr);
        reset();
    }
    void reset()
    {
        for (auto& b : buf_) std::fill(b.begin(), b.end(), 0.0f);
        verb_.reset();
        for (auto& d : dl_) d.reset();
        write_ = 0; pos_ = 0.0f; cycle_ = 1.0f; anchor_ = 0; sliceStart_ = 0; fb_[0] = fb_[1] = 0.0f;
        for (int c = 0; c < 2; ++c) { lp_[c].reset(); hold_[c] = 0.0f; }
        holdN_ = 0;
    }
    void set(int wetMode, float time, float modify, int loopMode, float length, float loopMod,
             float clock, float glue, float mix, bool wetCh, bool loopCh, bool freeze)
    {
        wetMode_ = wetMode; loopMode_ = loopMode;
        time_ = clampf(time, 0.0f, 1.0f); modify_ = clampf(modify, 0.0f, 1.0f);
        loopLen_ = clampf(0.12f + clampf(length, 0.0f, 1.0f) * 3.8f, 0.1f, 3.9f) * sr_;
        loopMod_ = clampf(loopMod, 0.0f, 1.0f);
        downs_ = 1 + (int)((1.0f - clampf(clock, 0.0f, 1.0f)) * 11.0f);
        glue_ = 1.0f + clampf(glue, 0.0f, 1.0f) * 5.0f;
        glueOut_ = 1.0f / (0.55f + 0.45f * glue_);
        mix_ = clampf(mix, 0.0f, 1.0f);
        wetCh_ = wetCh; loopCh_ = loopCh; freeze_ = freeze;
        if (wetMode_ == 0) verb_.set(0.6f + time_ * 1.8f, 0.8f + time_ * 9.0f, 0.5f, 0.2f + modify_ * 0.8f, false);
        dlyTime_ = (0.05f + time_ * 0.95f) * sr_;
        crushBits_ = 12.0f - modify_ * 9.0f; crushEvery_ = 1 + (int)(modify_ * 10.0f);
        crushLv_ = std::pow(2.0f, crushBits_ - 1.0f);
        for (int c = 0; c < 2; ++c) lp_[c].setLP(wetMode_ == 2 ? 3200.0f : 7000.0f, sr_);
    }

    void process(float& l, float& r, float feed, float on, float& wetOutL, float& wetOutR)
    {
        const float inL = l * feed, inR = r * feed;
        // Always-listening buffer.
        if (!freeze_) { buf_[0][(size_t)write_] = inL; buf_[1][(size_t)write_] = inR; if (++write_ >= bufLen_) write_ = 0; }

        float wl = 0.0f, wr = 0.0f;
        if (wetCh_)
        {
            if (wetMode_ == 0) { verb_.process(inL, inR, wl, wr); wl *= 0.5f; wr *= 0.5f; }
            else
            {
                const float wob = Phasor::sine(wobble_.tick());
                const float in[2] = { inL, inR };
                float o[2];
                for (int c = 0; c < 2; ++c)
                {
                    float d = dlyTime_ * (c ? 1.07f : 1.0f);
                    if (wetMode_ == 1) d += wob * modify_ * 0.012f * sr_ * (c ? -1.0f : 1.0f);
                    float y = dl_[c].readLinear(d + 2.0f);
                    if (wetMode_ == 2)
                    {
                        if (c == 0 && ++holdN_ >= crushEvery_) holdN_ = 0;
                        if (holdN_ == 0) hold_[c] = y;
                        y = std::round(hold_[c] * crushLv_) / crushLv_;
                    }
                    y = lp_[c].lp(y);
                    dl_[c].write(in[c] + flushDenormal(fb_[1 - c] * 0.25f + y * 0.45f));
                    fb_[c] = y; o[c] = y;
                }
                wl = o[0]; wr = o[1];
            }
        }
        float ll = 0.0f, lr = 0.0f;
        if (loopCh_) loop(ll, lr);

        float sl = wl + ll * 0.9f, sr = wr + lr * 0.9f;
        // Clock: sample-rate reduction of the wet sum.
        if (downs_ > 1)
        {
            if (++clk_ >= downs_) { clk_ = 0; clkL_ = sl; clkR_ = sr; }
            sl = clkL_; sr = clkR_;
        }
        sl = fastTanh(sl * glue_) * glueOut_;
        sr = fastTanh(sr * glue_) * glueOut_;
        wetOutL = sl; wetOutR = sr;
        const float dryG = 1.0f - on * (mix_ > 0.5f ? 2.0f * (mix_ - 0.5f) : 0.0f);
        const float wetG = (mix_ < 0.5f ? 2.0f * mix_ : 1.0f);
        l = l * dryG + sl * wetG;
        r = r * dryG + sr * wetG;
    }

private:
    float at(int ch, double absPos) const
    {
        long i = (long)std::floor(absPos);
        const float f = (float)(absPos - (double)i);
        i %= bufLen_; if (i < 0) i += bufLen_;
        const long j = (i + 1) % bufLen_;
        const std::vector<float>& b = buf_[ch];
        return b[(size_t)i] + f * (b[(size_t)j] - b[(size_t)i]);
    }
    void loop(float& ol, float& orr)
    {
        // A cycle replays a window ending where the write head was when the cycle began.
        const float speed = loopMode_ == 0 ? (0.5f - loopMod_ * 0.25f) : 1.0f;
        const float playLen = loopMode_ == 0 ? loopLen_ / speed : (loopMode_ == 2 ? slice_ : loopLen_);
        if (pos_ >= playLen || cycle_ > 0.5f)
        {
            pos_ = 0.0f; cycle_ = 0.0f; anchor_ = write_;
            if (loopMode_ == 2)
            {
                const int nSlices = 2 + (int)(loopMod_ * 14.0f);
                slice_ = loopLen_ / (float)nSlices;
                sliceStart_ = (int)(rng_.next01() * (float)nSlices) * slice_;
                if (rng_.next01() < loopMod_ * 0.3f) slice_ *= 0.5f;          // occasional stutter
            }
        }
        double p;
        if (loopMode_ == 0)      p = (double)anchor_ - loopLen_ + pos_ * speed;
        else if (loopMode_ == 1) p = (double)anchor_ - pos_ - 1.0;
        else                     p = (double)anchor_ - loopLen_ + sliceStart_ + pos_;
        // Short fades at both ends of the cycle.
        const float fadeN = 0.008f * sr_;
        const float g = clampf(pos_ / fadeN, 0.0f, 1.0f) * clampf((playLen - pos_) / fadeN, 0.0f, 1.0f);
        ol = at(0, p) * g; orr = at(1, p) * g;
        pos_ += 1.0f;
    }

    float sr_ = 44100.0f, time_ = 0.5f, modify_ = 0.3f, loopLen_ = 44100.0f, loopMod_ = 0.3f, glue_ = 1.0f, glueOut_ = 1.0f;
    float mix_ = 0.5f, dlyTime_ = 10000.0f, crushBits_ = 12.0f, crushLv_ = 2048.0f;
    int   wetMode_ = 0, loopMode_ = 0, downs_ = 1, crushEvery_ = 1, holdN_ = 0, clk_ = 0;
    float clkL_ = 0.0f, clkR_ = 0.0f;
    bool  wetCh_ = true, loopCh_ = false, freeze_ = false;
    std::vector<float> buf_[2];
    int   bufLen_ = 1, write_ = 0, anchor_ = 0;
    float pos_ = 0.0f, cycle_ = 1.0f, slice_ = 4410.0f, sliceStart_ = 0.0f;
    Verb4 verb_;
    mpc::dsp::DelayLine dl_[2];
    OnePole lp_[2];
    float fb_[2] = {0, 0}, hold_[2] = {0, 0};
    Phasor wobble_;
    Rng rng_;
};

} // namespace m6
