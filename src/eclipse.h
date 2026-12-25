// eclipse.h - ECLIPSE: a dark reverb and a light reverb in one box (inspired by dual "dark / light" reverbs).
//
// DARK side (Dark Mode)                          LIGHT side (Light Mode)
//   Pitch  pitch-shifted reverb voice            Tape  wobbling, tape-warped reverb
//          Ctrl 1 = interval, Ctrl 2 = blend      Comb  a swept comb filter on the reverb
//   Delay  a delay feeding the reverb            Pass  a swept band-pass on the reverb
//          Ctrl 1 = time, Ctrl 2 = feedback      Light Rate / Light Depth move the sweep
//   Crush  bit- and rate-crushed reverb
//          Ctrl 1 = bits, Ctrl 2 = rate
// Routing: Series (dark into light), Parallel, or Stereo (dark on the left input / output, light on the right).
// Each side has Decay and Wet; Ecl Dry, Ecl Spread (width) and Ecl Hold (freeze both) are shared.
// The reverbs ring on after the pedal is switched off.
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "blocks.h"
#include "dsp/svf.h"

namespace m6 {

static const float kEclipseIntervals[7] = { -12.0f, -7.0f, -5.0f, 5.0f, 7.0f, 12.0f, 19.0f };

class Eclipse
{
public:
    void prepare(float sr)
    {
        sr_ = sr;
        dark_.prepare(sr, 2.4f); light_.prepare(sr, 2.4f);
        pitch_.prepare(sr);
        for (auto& d : ddl_) d.prepare((int)(sr * 0.82f) + 8);
        for (auto& d : tape_) d.prepare((int)(sr * 0.05f) + 8);
        for (auto& d : comb_) d.prepare((int)(sr * 0.02f) + 8);
        for (auto& f : pass_) f.setSampleRate(sr);
        reset();
    }
    void reset()
    {
        dark_.reset(); light_.reset(); pitch_.reset();
        for (auto& d : ddl_) d.reset(); for (auto& d : tape_) d.reset(); for (auto& d : comb_) d.reset();
        for (auto& f : pass_) f.reset();
        dfb_[0] = dfb_[1] = cfb_[0] = cfb_[1] = 0.0f; ctl_ = 0;
    }
    void set(int darkMode, float c1, float c2, float darkDecay, float darkWet,
             int lightMode, float rateHz, float depth, float lightDecay, float lightWet,
             int routing, float spread, float dry, bool hold)
    {
        dm_ = darkMode; lm_ = lightMode; routing_ = routing;
        c1_ = clampf(c1, 0.0f, 1.0f); c2_ = clampf(c2, 0.0f, 1.0f);
        dark_.set(2.0f, 1.0f + darkDecay * darkDecay * 18.0f, 0.62f, 0.25f, hold);
        light_.set(1.6f, 0.8f + lightDecay * lightDecay * 14.0f, 0.12f, 0.35f, hold);
        dWet_ = clampf(darkWet, 0.0f, 1.0f) * 1.4f; lWet_ = clampf(lightWet, 0.0f, 1.0f) * 1.4f;
        dry_ = clampf(dry, 0.0f, 1.0f); spread_ = clampf(spread, 0.0f, 1.0f);
        if (dm_ == 0) pitch_.setSemis(kEclipseIntervals[(int)(c1_ * 6.99f)]);
        dTime_ = (0.03f + c1_ * 0.77f) * sr_;
        for (auto& cr : crush_) cr.set(14.0f - c1_ * 11.0f, 1 + (int)(c2_ * 12.0f));
        lfo_.setHz(clampf(rateHz, 0.03f, 12.0f), sr_);
        depth_ = clampf(depth, 0.0f, 1.0f);
    }

    void process(float& l, float& r, float feed, float on, float& wetOutL, float& wetOutR)
    {
        const float inL = l * feed, inR = r * feed;
        const float mono = 0.5f * (inL + inR);
        const float p = lfo_.tick();
        const float s = Phasor::sine(p);

        // ---- DARK input shaping
        float dInL, dInR;
        if (routing_ == 2) { dInL = inL; dInR = inL; } else { dInL = inL; dInR = inR; }
        if (dm_ == 0)
        {
            const float ps = pitch_.process(routing_ == 2 ? inL : mono);
            dInL = dInL * (1.0f - c2_) + ps * c2_ * 1.2f;
            dInR = dInR * (1.0f - c2_) + ps * c2_ * 1.2f;
        }
        else if (dm_ == 1)
        {
            const float in[2] = { dInL, dInR };
            float o[2];
            for (int c = 0; c < 2; ++c)
            {
                const float y = ddl_[c].readLinear(dTime_ * (c ? 1.04f : 1.0f));
                ddl_[c].write(in[c] + flushDenormal(y) * c2_ * 0.9f);
                o[c] = in[c] * 0.4f + y;
            }
            dInL = o[0]; dInR = o[1];
        }
        float dl, dr;
        dark_.process(dInL, dInR, dl, dr);
        if (dm_ == 2) { dl = crush_[0].process(dl); dr = crush_[1].process(dr); }

        // ---- LIGHT input
        float lInL, lInR;
        if (routing_ == 0)      { lInL = dl * 0.5f; lInR = dr * 0.5f; } // series
        else if (routing_ == 2) { lInL = inR; lInR = inR; }             // stereo: light gets the right input
        else                    { lInL = inL; lInR = inR; }             // parallel
        if (lm_ == 0)
        {
            const float wob = (1.0f + s) * depth_ * 0.006f * sr_ + 8.0f;
            tape_[0].write(lInL); tape_[1].write(lInR);
            lInL = tape_[0].readLinear(wob); lInR = tape_[1].readLinear(wob * 1.1f);
        }
        float ll, lr;
        light_.process(lInL, lInR, ll, lr);
        if (lm_ == 1)
        {
            const float ct = (0.002f + (0.5f + 0.5f * s) * depth_ * 0.012f) * sr_;
            const float in[2] = { ll, lr };
            float o[2];
            for (int c = 0; c < 2; ++c)
            {
                const float y = comb_[c].readLinear(ct + 1.0f);
                comb_[c].write(in[c] + flushDenormal(y) * 0.7f);
                o[c] = (in[c] + y) * 0.38f;
            }
            ll = o[0]; lr = o[1];
        }
        else if (lm_ == 2)
        {
            if (--ctl_ <= 0)
            {
                ctl_ = 16;
                const float hz = 700.0f * std::pow(2.0f, s * (0.5f + 2.5f * depth_));
                pass_[0].set(hz, 0.7f); pass_[1].set(hz, 0.7f);
            }
            float lp, bp, hp;
            pass_[0].processAll(ll, lp, bp, hp); ll = bp * 1.8f;
            pass_[1].processAll(lr, lp, bp, hp); lr = bp * 1.8f;
        }

        float wl, wr;
        if (routing_ == 2) { wl = dl * dWet_; wr = lr * lWet_ + ll * lWet_ * 0.3f; }
        else if (routing_ == 0) { wl = dl * dWet_ * 0.5f + ll * lWet_; wr = dr * dWet_ * 0.5f + lr * lWet_; }
        else { wl = dl * dWet_ + ll * lWet_; wr = dr * dWet_ + lr * lWet_; }
        const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * spread_ * 2.0f;
        wl = mid + side; wr = mid - side;
        wetOutL = wl; wetOutR = wr;
        const float dryG = 1.0f - on * (1.0f - dry_);
        l = l * dryG + wl * 0.6f;
        r = r * dryG + wr * 0.6f;
    }
private:
    float sr_ = 44100.0f, c1_ = 0.5f, c2_ = 0.5f, dWet_ = 0.5f, lWet_ = 0.5f, dry_ = 1.0f, spread_ = 0.5f;
    float dTime_ = 10000.0f, depth_ = 0.5f;
    int   dm_ = 0, lm_ = 0, routing_ = 1, ctl_ = 0;
    Verb4 dark_, light_;
    Pitch pitch_;
    mpc::dsp::DelayLine ddl_[2], tape_[2], comb_[2];
    mpc::dsp::SVF pass_[2];
    Crusher crush_[2];
    Phasor lfo_;
    float dfb_[2] = {0, 0}, cfb_[2] = {0, 0};
};

} // namespace m6
