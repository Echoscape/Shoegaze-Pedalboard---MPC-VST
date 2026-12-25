// speck.h - SPECK: a tiny sequenced synth that plays into the board (inspired by pedal-format tone generators).
//
// While the MPC is playing, a step sequencer locked to the song position picks notes from a scale
// (Root, Scale, Octave) in a pattern (Pattern, Steps) at a tempo division (Rate, Swing).
// Each note: a wavetable oscillator morphing sine -> triangle -> saw -> square (Wave), plus white noise
// band-passed at the note's pitch (Noise), with Glide between notes and an envelope whose Shape goes from
// pluck to swell over a Length of a quarter, half or the whole step. Silent while the MPC is stopped.
// SPDX-License-Identifier: MIT
#pragma once
#include "common.h"
#include "dsp/svf.h"

namespace m6 {

static const int kScaleSteps[8][7] = {
    {0, 2, 4, 5, 7, 9, 11},   // Major
    {0, 2, 3, 5, 7, 8, 10},   // Minor
    {0, 2, 4, 7, 9, 12, 14},  // Penta Maj
    {0, 3, 5, 7, 10, 12, 15}, // Penta Min
    {0, 2, 3, 5, 7, 9, 10},   // Dorian
    {0, 2, 4, 6, 7, 9, 11},   // Lydian
    {0, 1, 3, 5, 7, 8, 10},   // Phrygian
    {0, 7, 12, 7, 0, 12, 19}, // Fifths (drone-ish)
};
static const float kSpeckRate[5] = { 1.0f, 0.5f, 0.25f, 0.33333f, 0.16667f };   // 1/4, 1/8, 1/16, 1/8T, 1/16T

class Speck
{
public:
    void prepare(float sr) { sr_ = sr; noiseF_.setSampleRate(sr); glide_.setTime(1.0f, sr); reset(); }
    void reset() { phase_ = 0.0f; env_ = 0.0f; lastStep_ = -1; gateLeft_ = 0; noiseF_.reset(); }

    void set(int root, int scale, int octave, int pattern, int steps, int rate, float wave, float noise,
             float glide, float swing, float shape, int length, float levelDb)
    {
        root_ = root; scale_ = scale < 0 ? 0 : (scale > 7 ? 7 : scale); octave_ = octave;
        steps_ = steps < 2 ? 2 : (steps > 16 ? 16 : steps);
        rate_ = rate < 0 ? 0 : (rate > 4 ? 4 : rate);
        wave_ = clampf(wave, 0.0f, 1.0f); noise_ = clampf(noise, 0.0f, 1.0f);
        swing_ = clampf(swing, 0.0f, 1.0f) * 0.33f; shape_ = clampf(shape, 0.0f, 1.0f);
        lenFrac_ = length == 0 ? 0.25f : (length == 1 ? 0.5f : 0.95f);
        level_ = dbToGain(levelDb) * 0.5f;
        glide_.setTime(1.0f + clampf(glide, 0.0f, 1.0f) * 280.0f, sr_);
        if (pattern != pattern_) { pattern_ = pattern; buildPattern(); }
    }

    // Adds the synth to l / r. Call per sample with the current song position (quarter notes).
    void process(float& l, float& r, bool playing, double ppq, double bpm)
    {
        if (playing)
        {
            const double stepBeats = kSpeckRate[rate_];
            long step = (long)std::floor(ppq / stepBeats);
            const double frac = ppq / stepBeats - (double)step;
            // Swing: odd steps start late.
            const bool odd = (step & 1) != 0;
            const bool started = !odd || frac >= swing_;
            if (step != lastStep_ && started)
            {
                lastStep_ = step;
                const int idx = (int)(((step % steps_) + steps_) % steps_);
                const int deg = seq_[idx];
                const int oct = deg / 7, d = deg % 7;
                const float midi = 12.0f * (float)(octave_ + 1) + (float)root_ + (float)kScaleSteps[scale_][d] + 12.0f * (float)oct;
                targetHz_ = 440.0f * std::pow(2.0f, (midi - 69.0f) / 12.0f);
                const float stepSec = (float)(stepBeats * 60.0 / (bpm > 1.0 ? bpm : 120.0));
                gateLen_ = (int)(stepSec * lenFrac_ * sr_);
                gateLeft_ = gateLen_;
                attackInc_ = 1.0f / (1.0f + shape_ * (float)gateLen_ * 0.8f);
                const float tau = 0.02f + (1.0f - shape_) * 0.35f * stepSec;          // decay time constant, s
                decayC_ = 1.0f - std::exp(-1.0f / (tau * sr_));
                noiseF_.set(clampf(targetHz_ * 2.0f, 60.0f, 9000.0f), 0.85f);
                attacking_ = true;
            }
        }
        else lastStep_ = -1;

        // Envelope: attack while the gate is open, then a fast release.
        if (gateLeft_ > 0)
        {
            --gateLeft_;
            if (attacking_) { env_ += attackInc_; if (env_ >= 1.0f) { env_ = 1.0f; attacking_ = false; } }
            else env_ -= env_ * decayC_;
        }
        else env_ -= env_ * 0.0025f;
        if (env_ < 1.0e-5f) { env_ = 0.0f; return; }

        const float hz = glide_.next(targetHz_);
        const float inc = hz / sr_;
        phase_ += inc; if (phase_ >= 1.0f) phase_ -= 1.0f;
        const float s = osc(phase_, inc);
        float lp, bp, hp; noiseF_.processAll(rng_.bipolar(), lp, bp, hp);
        const float y = (s * (1.0f - noise_) + bp * 2.5f * noise_) * env_ * level_;
        l += y; r += y;
    }

private:
    static float blep(float t, float dt)
    {
        if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
        if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
        return 0.0f;
    }
    float osc(float p, float dt) const
    {
        const float w = wave_ * 3.0f;
        const int   seg = w >= 3.0f ? 2 : (int)w;
        const float t = w - (float)seg;
        float a, b;
        const float sine = fastSin01(p);
        const float tri  = 1.0f - 4.0f * std::fabs(p - 0.5f) * 1.0f;
        float saw = 2.0f * p - 1.0f; saw -= blep(p, dt);
        float p2 = p + 0.5f; if (p2 >= 1.0f) p2 -= 1.0f;
        float sq = p < 0.5f ? 1.0f : -1.0f; sq += blep(p, dt); sq -= blep(p2, dt);
        if (seg == 0) { a = sine; b = tri; } else if (seg == 1) { a = tri; b = saw; } else { a = saw; b = sq * 0.8f; }
        return a + (b - a) * t;
    }
    void buildPattern()
    {
        // 0 up, 1 down, 2 up-down, 3 thirds; 4.. seeded random walks.
        Rng r; r.s = 0x9E3779B9u ^ (uint32_t)(pattern_ * 2654435761u);
        int walk = 3;
        for (int i = 0; i < 16; ++i)
        {
            int v;
            switch (pattern_)
            {
                case 0: v = i % 8; break;
                case 1: v = 7 - (i % 8); break;
                case 2: { int k = i % 14; v = k < 8 ? k : 14 - k; break; }
                case 3: v = (i * 2) % 9; break;
                default:
                    walk += (int)(r.next01() * 5.0f) - 2;
                    if (walk < 0) walk = 1; if (walk > 13) walk = 12;
                    v = walk;
                    if (r.next01() < 0.15f) v = 0;
                    break;
            }
            seq_[i] = v < 0 ? 0 : (v > 13 ? 13 : v);
        }
    }

    float sr_ = 44100.0f;
    int   root_ = 0, scale_ = 0, octave_ = 3, pattern_ = -1, steps_ = 8, rate_ = 1;
    float wave_ = 0.3f, noise_ = 0.0f, swing_ = 0.0f, shape_ = 0.2f, lenFrac_ = 0.5f, level_ = 0.3f;
    int   seq_[16] = {};
    long  lastStep_ = -1;
    float phase_ = 0.0f, env_ = 0.0f, targetHz_ = 220.0f, attackInc_ = 0.01f, decayC_ = 0.001f;
    bool  attacking_ = false;
    int   gateLen_ = 0, gateLeft_ = 0;
    Smooth glide_;
    mpc::dsp::SVF noiseF_;
    Rng rng_;
};

} // namespace m6
