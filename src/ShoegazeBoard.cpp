// Shoegaze Board - eight shoegaze pedals on one MPC insert, by ECHOSCAPE.
//
// Original DSP inspired by a real shoegaze board (no third-party code, samples or names on screen):
//
//   SPECK      a sequenced wavetable synth that plays into the board while the MPC plays   (speck.h)
//   PRISM      three parallel drives with delays and Deviate - "triple tracking"           (prism.h)
//   VIOLET     all-in-one shoegazer: chorus, fuzz, octave reverb, pad reverb, low-pass       (violet.h)
//   QUARK      spectral decomposer: the sound re-sung by a bank of oscillators                (quark.h)
//   OIL SLICK  stereo oil-can delay                                                         (oil.h)
//   SULK       wet channel + always-listening micro-looper, glued and clocked                 (sulk.h)
//   COLLAPSAR  lo-fi pad reverb with two pitch voices, crush, filter and pre-delay loop       (collapsar.h)
//   ECLIPSE    dual dark / light reverb with routing                                         (eclipse.h)
//
// Signal flow:
//   in -> Input -> (+ Speck) -> Prism -> Violet -> Quark -> Oil Slick -> Sulk -> Collapsar -> Eclipse
//      -> Mix with the dry input -> Volume -> out
// RIG (optional, needs the user's own files in Content/): a NAM amp + cab IR at the Rig Position (after Quark by
// default, or first / last), and SPACE, a convolution reverb from Content/IR/Reverb at the end of the board.
// Both are off by default and cost no CPU until switched on with a file picked.
// Footswitches crossfade. The four time-based pedals (Oil Slick, Sulk, Collapsar, Eclipse) keep ringing
// after they are switched off ("trails") and stop computing once silent.
// SPDX-License-Identifier: MIT

#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/tempo.h"

#include "common.h"
#include "blocks.h"
#include "speck.h"
#include "prism.h"
#include "violet.h"
#include "quark.h"
#include "oil.h"
#include "sulk.h"
#include "collapsar.h"
#include "eclipse.h"
#include "files.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace {

// Parameter order is permanent once projects exist: append new ones at the end.
enum P
{
    kVolume = 0, kInput, kMix,
    kSpeckOn, kPrismOn, kVioletOn, kQuarkOn, kOilOn, kSulkOn, kStarOn, kEclOn,      // board order
    // SPECK
    kRoot, kScale, kOctave, kPattern, kSteps, kSpeckRate, kWave, kNoise, kGlide, kSwing, kShape, kLength, kSpeckLevel,
    // PRISM
    kPGain, kPVol, kPTone, kGGain, kGVol, kGTone, kGTime, kGDecay, kBGain, kBVol, kBTone, kBTime, kBDecay, kDeviate,
    // VIOLET
    kHollow, kChorale, kChoraleMode, kLayer, kBloom, kFuzz, kFuzzOn,
    // QUARK
    kAtoms, kQuarkSpeed, kQuarkSync, kQuarkMode, kBlend, kQuarkVol,
    // OIL SLICK
    kOilMode, kOilSync, kOilTime, kOilDiv, kFeedback, kFluid, kOilRate, kOilTone, kOilMix, kOilHold,
    // SULK
    kWetMode, kSulkTime, kModify, kLoopMode, kLength2, kLoopMod, kClock, kGlue, kSulkMix, kWetCh, kLoopCh, kFreeze,
    // COLLAPSAR
    kStarFilter, kPitch1, kPitch2, kCrush, kLag, kMultiply, kDecay, kStarVol, kStarMix, kStarSpread,
    // ECLIPSE
    kDarkMode, kDarkC1, kDarkC2, kDarkDecay, kDarkWet, kLightMode, kLightRate, kLightDepth, kLightDecay, kLightWet,
    kRouting, kEclSpread, kEclDry, kEclHold,
    // RIG + SPACE (added in 1.1)
    kRigOn, kRigAmp, kRigDrive, kRigLevel, kRigCab, kRigLow, kRigHigh, kRigPos, kNamHq,
    kSpaceOn, kSpaceIr, kSpaceMix, kSpaceTone, kSpacePre,
    kNumParams
};

const char* kPatternNames[16] = { "Up", "Down", "Up-Down", "Thirds", "Walk A", "Walk B", "Walk C", "Walk D",
                                  "Walk E", "Walk F", "Walk G", "Walk H", "Walk I", "Walk J", "Walk K", "Walk L" };
const float kQuarkSyncBeats[5] = { 0.0f, 1.0f, 0.5f, 0.25f, 0.125f };

} // namespace

class ShoegazeBoard : public mpc::Plugin
{
public:
    ShoegazeBoard() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        auto pct = [this](const char* id, const char* name, float def) { addParam(floatParam(id, name, 0.0f, 100.0f, def, "%", 0)); };
        // --- Global ---------------------------------------------------------------------
        addParam(floatParam("volume", "Volume", -24.0f, 12.0f, 0.0f, "dB", 1));
        addParam(floatParam("input", "Input", -12.0f, 12.0f, 0.0f, "dB", 1));
        pct("mix", "Mix", 100.0f);
        addParam(boolParam("speck_on", "Speck On", false));
        addParam(boolParam("prism_on", "Prism On", false));
        addParam(boolParam("violet_on", "Violet On", true));
        addParam(boolParam("quark_on", "Quark On", false));
        addParam(boolParam("oil_on", "Oil On", true));
        addParam(boolParam("sulk_on", "Sulk On", false));
        addParam(boolParam("star_on", "Collapsar On", true));
        addParam(boolParam("ecl_on", "Eclipse On", false));
        // --- SPECK ----------------------------------------------------------------------
        addParam(choiceParam("root", "Root", {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}, 9));
        addParam(choiceParam("scale", "Scale", {"Major", "Minor", "Penta Maj", "Penta Min", "Dorian", "Lydian", "Phrygian", "Fifths"}, 1));
        addParam(intParam("octave", "Octave", 1, 5, 3));
        addParam(intParam("pattern", "Pattern", 0, 15, 0));
        addParam(intParam("steps", "Steps", 2, 16, 8));
        addParam(choiceParam("speck_rate", "Speck Rate", {"1/4", "1/8", "1/16", "1/8T", "1/16T"}, 1));
        pct("wave", "Wave", 35.0f);
        pct("noise", "Noise", 0.0f);
        pct("glide", "Glide", 10.0f);
        pct("swing", "Swing", 0.0f);
        pct("shape", "Shape", 20.0f);
        addParam(choiceParam("length", "Length", {"Quarter", "Half", "Full"}, 1));
        addParam(floatParam("speck_level", "Speck Level", -36.0f, 6.0f, -6.0f, "dB", 1));
        // --- PRISM ----------------------------------------------------------------------
        pct("p_gain", "Purple Gain", 50.0f); pct("p_vol", "Purple Vol", 60.0f); pct("p_tone", "Purple Tone", 55.0f);
        pct("g_gain", "Green Gain", 45.0f);  pct("g_vol", "Green Vol", 55.0f);  pct("g_tone", "Green Tone", 50.0f);
        pct("g_time", "Green Time", 15.0f);  pct("g_decay", "Green Decay", 10.0f);
        pct("b_gain", "Blue Gain", 55.0f);   pct("b_vol", "Blue Vol", 55.0f);   pct("b_tone", "Blue Tone", 65.0f);
        pct("b_time", "Blue Time", 22.0f);   pct("b_decay", "Blue Decay", 10.0f);
        pct("deviate", "Deviate", 25.0f);
        // --- VIOLET ---------------------------------------------------------------------
        pct("hollow", "Hollow", 20.0f);
        pct("chorale", "Chorale", 40.0f);
        addParam(choiceParam("chorale_mode", "Chorale Mode", {"Detune", "Classic"}, 0));
        pct("layer", "Layer", 30.0f);
        pct("bloom", "Bloom", 60.0f);
        pct("fuzz", "Fuzz", 50.0f);
        addParam(boolParam("fuzz_on", "Fuzz On", false));
        // --- QUARK ----------------------------------------------------------------------
        pct("atoms", "Atoms", 50.0f);
        addParam(logParam("quark_speed", "Quark Speed", 0.5f, 30.0f, 6.0f, "Hz", 2));
        addParam(choiceParam("quark_sync", "Quark Sync", {"Free", "1/4", "1/8", "1/16", "1/32"}, 0));
        addParam(choiceParam("quark_mode", "Quark Mode", {"Sharp", "Smooth"}, 0));
        pct("blend", "Blend", 60.0f);
        addParam(floatParam("quark_vol", "Quark Vol", -24.0f, 12.0f, 0.0f, "dB", 1));
        // --- OIL SLICK ------------------------------------------------------------------
        addParam(choiceParam("oil_mode", "Oil Mode", {"Modern", "Organ", "Vintage"}, 0));
        addParam(choiceParam("oil_sync", "Oil Sync", {"Free", "Sync"}, 0));
        addParam(logParam("oil_time", "Oil Time", 20.0f, 1000.0f, 380.0f, "ms", 0));
        addParam(choiceParam("oil_div", "Oil Div", mpc::dsp::divisionNames(), 9));
        pct("feedback", "Feedback", 40.0f);
        pct("fluid", "Fluid", 35.0f);
        addParam(logParam("oil_rate", "Oil Rate", 0.1f, 8.0f, 0.6f, "Hz", 2));
        pct("oil_tone", "Oil Tone", 55.0f);
        pct("oil_mix", "Oil Mix", 35.0f);
        addParam(boolParam("oil_hold", "Oil Hold", false));
        // --- SULK -----------------------------------------------------------------------
        addParam(choiceParam("wet_mode", "Wet Mode", {"Smear", "Warp", "Rot"}, 0));
        pct("sulk_time", "Sulk Time", 50.0f);
        pct("modify", "Modify", 30.0f);
        addParam(choiceParam("loop_mode", "Loop Mode", {"Stretch", "Reverse", "Slip"}, 0));
        pct("loop_length", "Loop Length", 35.0f);
        pct("loop_mod", "Loop Mod", 40.0f);
        pct("clock", "Clock", 100.0f);
        pct("glue", "Glue", 25.0f);
        pct("sulk_mix", "Sulk Mix", 45.0f);
        addParam(boolParam("wet_ch", "Wet Ch", true));
        addParam(boolParam("loop_ch", "Loop Ch", true));
        addParam(boolParam("freeze", "Freeze", false));
        // --- COLLAPSAR ------------------------------------------------------------------
        addParam(floatParam("star_filter", "Star Filter", -100.0f, 100.0f, -20.0f, "%", 0));
        addParam(intParam("pitch1", "Pitch 1", -24, 24, 12, "st"));
        addParam(intParam("pitch2", "Pitch 2", -24, 24, -12, "st"));
        addParam(floatParam("crush", "Crush", -100.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam("lag", "Lag", 0.0f, 1000.0f, 120.0f, "ms", 0));
        pct("multiply", "Multiply", 20.0f);
        pct("decay", "Decay", 70.0f);
        addParam(floatParam("star_vol", "Star Vol", -24.0f, 12.0f, 0.0f, "dB", 1));
        pct("star_mix", "Star Mix", 45.0f);
        pct("star_spread", "Star Spread", 70.0f);
        // --- ECLIPSE --------------------------------------------------------------------
        addParam(choiceParam("dark_mode", "Dark Mode", {"Pitch", "Delay", "Crush"}, 0));
        pct("dark_c1", "Dark Ctrl 1", 70.0f);
        pct("dark_c2", "Dark Ctrl 2", 40.0f);
        pct("dark_decay", "Dark Decay", 60.0f);
        pct("dark_wet", "Dark Wet", 50.0f);
        addParam(choiceParam("light_mode", "Light Mode", {"Tape", "Comb", "Pass"}, 0));
        addParam(logParam("light_rate", "Light Rate", 0.05f, 8.0f, 0.4f, "Hz", 2));
        pct("light_depth", "Light Depth", 40.0f);
        pct("light_decay", "Light Decay", 50.0f);
        pct("light_wet", "Light Wet", 50.0f);
        addParam(choiceParam("routing", "Routing", {"Series", "Parallel", "Stereo"}, 1));
        pct("ecl_spread", "Ecl Spread", 70.0f);
        pct("ecl_dry", "Ecl Dry", 100.0f);
        addParam(boolParam("ecl_hold", "Ecl Hold", false));

        addParam(boolParam("rig_on", "Rig On", false));
        addParam(intParam("rig_amp", "Rig Amp", 0, eras::kMaxFiles, 0));
        addParam(floatParam("rig_drive", "Rig Drive", -24.0f, 12.0f, -6.0f, "dB", 1));
        addParam(floatParam("rig_level", "Rig Level", -24.0f, 12.0f, 0.0f, "dB", 1));
        addParam(intParam("rig_cab", "Rig Cab", 0, eras::kMaxFiles, 0));
        addParam(logParam("rig_low", "Low Cut", 20.0f, 400.0f, 70.0f, "Hz", 0));
        addParam(logParam("rig_high", "High Cut", 1500.0f, 20000.0f, 11000.0f, "Hz", 0));
        addParam(choiceParam("rig_pos", "Rig Position", {"Mid", "First", "Last"}, 0));
        addParam(boolParam("nam_hq", "NAM HQ", false));
        addParam(boolParam("space_on", "Space On", false));
        addParam(intParam("space_ir", "Space IR", 0, eras::kMaxFiles, 0));
        pct("space_mix", "Space Mix", 35.0f);
        addParam(logParam("space_tone", "Space Tone", 1000.0f, 20000.0f, 9000.0f, "Hz", 0));
        addParam(floatParam("space_pre", "Space Pre", 0.0f, 250.0f, 20.0f, "ms", 0));

        // The user's files: scanned once, loaded on a worker thread as they are picked.
        banks_[kBAmp].scan("NAM/Amp", ".nam");
        banks_[kBCab].scan("IR/Cab", ".wav");
        banks_[kBRev].scan("IR/Reverb", ".wav");
        slots_[kBAmp].init(eras::AssetSlot::Nam, &banks_[kBAmp], 1, 0);
        slots_[kBCab].init(eras::AssetSlot::Ir, &banks_[kBCab], 2, 2048);
        slots_[kBRev].init(eras::AssetSlot::Ir, &banks_[kBRev], 2, 44100 * 3);
        players_[kBAmp].init(&slots_[kBAmp], 1);
        players_[kBCab].init(&slots_[kBCab], 2);
        players_[kBRev].init(&slots_[kBRev], 2);
        loader_.start({ &slots_[0], &slots_[1], &slots_[2] });
        // Presets ship as MPC preset files (presets/presets.json -> Presets/*.xpl), not built-in programs.
    }

    ~ShoegazeBoard() override
    {
        loader_.stop();
        for (auto& p : players_) p.release();
    }

    void prepare(double sampleRate, int maxBlockSize) override
    {
        (void)maxBlockSize;
        sr_ = (float)sampleRate;
        speck_.prepare(sr_); prism_.prepare(sr_); violet_.prepare(sr_); quark_.prepare(sr_);
        oil_.prepare(sr_); sulk_.prepare(sr_); star_.prepare(sr_); ecl_.prepare(sr_);
        for (auto& t : tail_) t.prepare(sr_);
        volS_.setTime(20.0f, sr_); inS_.setTime(20.0f, sr_); mixS_.setTime(20.0f, sr_);
        for (auto& s : onS_) s.setTime(10.0f, sr_);
        spaceS_.setTime(12.0f, sr_);
        dcOutL_.setLP(8.0f, sr_); dcOutR_.setLP(8.0f, sr_);
        maxBlock_ = std::max(64, maxBlockSize);
        for (auto& b : buf_) b.assign((size_t)maxBlock_, 0.0f);
        pre_.assign((size_t)(0.26f * sr_) + 2, 0.0f);
        for (auto& p : players_) p.prepare(sr_);
        spaceTail_.prepare(sr_);
        loader_.setSampleRate(sr_);
        reset();
        // Not on the audio thread: load the files the current settings use now, so a project or bounce starts ready.
        for (int pass = 0; pass < 2; ++pass)
        {
            for (auto& sl : slots_) sl.service(sr_);
            for (auto& p : players_) { p.update(); p.finishFade(); }
        }
    }

    void reset() override
    {
        speck_.reset(); prism_.reset(); violet_.reset(); quark_.reset();
        oil_.reset(); sulk_.reset(); star_.reset(); ecl_.reset();
        for (auto& t : tail_) { t.active = false; t.quiet = 0; }
        spaceTail_.active = false; spaceTail_.quiet = 0;
        for (auto& f : rigF_) f.reset();
        for (auto& f : spaceF_) f.reset();
        std::fill(pre_.begin(), pre_.end(), 0.0f); preW_ = 0;
        mpc::Transport t;
        update(t);
        volS_.snap(m6::dbToGain(get(kVolume))); inS_.snap(m6::dbToGain(get(kInput))); mixS_.snap(get(kMix) * 0.01f);
        for (int i = 0; i < 8; ++i) onS_[i].snap(getBool(kSpeckOn + i) ? 1.0f : 0.0f);
        rigG_ = getBool(kRigOn) ? 1.0f : 0.0f;
        spaceS_.snap(getBool(kSpaceOn) ? 1.0f : 0.0f);
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        if (index == kPattern) { out = kPatternNames[(int)std::lround(plain) & 15]; return true; }
        if (index == kRigAmp) return fileName(kBAmp, (int)std::lround(plain), out);
        if (index == kRigCab) return fileName(kBCab, (int)std::lround(plain), out);
        if (index == kSpaceIr) return fileName(kBRev, (int)std::lround(plain), out);
        return false;
    }

    // Files are remembered by name as well as position, so presets and projects find the same capture even
    // after files are added or removed. Format: "SGF1", u8 count, { u8 bank, u16 length, file name }.
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        std::vector<std::pair<int, std::string>> refs;
        for (const auto& fp : kFileParams)
        {
            const int f = fileIndex(fp.bank, getInt(fp.param));
            if (f >= 0) refs.emplace_back(fp.bank, banks_[fp.bank].files[(size_t)f]);
        }
        if (refs.empty()) return;
        out.insert(out.end(), { 'S', 'G', 'F', '1', (uint8_t)refs.size() });
        for (const auto& r : refs)
        {
            const size_t len = std::min<size_t>(r.second.size(), 65535);
            out.push_back((uint8_t)r.first); out.push_back((uint8_t)(len & 255)); out.push_back((uint8_t)(len >> 8));
            out.insert(out.end(), r.second.begin(), r.second.begin() + (long)len);
        }
    }
    void loadExtraState(const uint8_t* data, size_t size) override
    {
        if (data == nullptr || size < 5 || std::memcmp(data, "SGF1", 4) != 0) return;
        size_t pos = 5;
        const int count = data[4];
        for (int k = 0; k < count && pos + 3 <= size; ++k)
        {
            const int bank = data[pos];
            const size_t len = (size_t)data[pos + 1] | ((size_t)data[pos + 2] << 8);
            pos += 3;
            if (pos + len > size) return;
            const std::string name(reinterpret_cast<const char*>(data + pos), len);
            pos += len;
            if (bank < 0 || bank >= kNumBanks) continue;
            const int f = findFile(bank, name);
            if (f < 0) continue;                                     // not installed: keep the stored position
            for (const auto& fp : kFileParams)
                if (fp.bank == bank) set(fp.param, (float)(f + 1));
        }
    }

    void process(mpc::ProcessContext& ctx) override
    {
        if (ctx.numOutputs < 1 || ctx.outputs == nullptr) return;
        update(ctx.transport);
        for (auto& p : players_) p.update();
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        const float* inL = (ctx.inputs && ctx.numInputs > 0) ? ctx.inputs[0] : nullptr;
        const float* inR = (ctx.inputs && ctx.numInputs > 1) ? ctx.inputs[1] : inL;
        for (int s0 = 0; s0 < ctx.numFrames; s0 += maxBlock_)
        {
            const int n = std::min(maxBlock_, ctx.numFrames - s0);
            processChunk(ctx.transport, s0, n, inL ? inL + s0 : nullptr, inR ? inR + s0 : nullptr,
                         outL + s0, outR ? outR + s0 : nullptr);
        }
    }

private:
    enum Bank { kBAmp = 0, kBCab, kBRev, kNumBanks };
    struct FileParam { int param; int bank; };
    static constexpr FileParam kFileParams[3] = { { kRigAmp, kBAmp }, { kRigCab, kBCab }, { kSpaceIr, kBRev } };

    int findFile(int bank, const std::string& name) const
    {
        const auto& files = banks_[bank].files;
        for (size_t i = 0; i < files.size(); ++i) if (files[i] == name) return (int)i;
        auto lower = [](std::string x) { for (auto& c : x) c = (char)std::tolower((unsigned char)c); return x; };
        const std::string ln = lower(name);
        for (size_t i = 0; i < files.size(); ++i) if (lower(files[i]) == ln) return (int)i;
        return -1;
    }
    // File index for a file knob value (0 = Off, 1.. = files), or -1.
    int fileIndex(int bank, int v) const { const int f = v - 1; return (f >= 0 && f < banks_[bank].count()) ? f : -1; }
    bool fileName(int bank, int v, std::string& out) const
    {
        if (v <= 0) { out = "Off"; return true; }
        const int f = v - 1;
        if (f >= banks_[bank].count()) { out = "(no file)"; return true; }
        out = banks_[bank].names[(size_t)f];
        if (slots_[bank].failed() && players_[bank].index() == f) out += " (unsupported)";
        return true;
    }

    void processChunk(const mpc::Transport& tr, int offset, int n, const float* inL, const float* inR, float* outL, float* outR)
    {
        const float volT = m6::dbToGain(get(kVolume)), inT = m6::dbToGain(get(kInput)), mixT = get(kMix) * 0.01f;
        float onT[8];
        for (int i = 0; i < 8; ++i) onT[i] = getBool(kSpeckOn + i) ? 1.0f : 0.0f;
        const bool playing = tr.playing && tr.ppqValid;
        const double bpm = tr.tempoValid ? tr.bpm : 120.0;
        const double ppqPerSample = bpm / 60.0 / (double)sr_;
        float* L = buf_[0].data(); float* R = buf_[1].data();
        const int pos = getInt(kRigPos);

        for (int i = 0; i < n; ++i)
        {
            const float dl = inL ? inL[i] : 0.0f, dr = inR ? inR[i] : dl;
            const float g = inS_.next(inT);
            L[i] = dl * g; R[i] = dr * g;
        }
        if (pos == 1) rig(L, R, n);

        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];
            for (int k = 0; k < 4; ++k) on_[k] = onS_[k].next(onT[k]);
            if (on_[0] > 0.0f)
            {
                float sl = 0.0f, sr = 0.0f;
                speck_.process(sl, sr, playing, tr.ppqPos + (double)(offset + i) * ppqPerSample, bpm);
                l += sl * on_[0]; r += sr * on_[0];
            }
            if (on_[1] > 0.0f) { float a = l, b = r; prism_.process(a, b);  l += (a - l) * on_[1]; r += (b - r) * on_[1]; }
            if (on_[2] > 0.0f) { float a = l, b = r; violet_.process(a, b); l += (a - l) * on_[2]; r += (b - r) * on_[2]; }
            if (on_[3] > 0.0f) { float a = l, b = r; quark_.process(a, b);  l += (a - l) * on_[3]; r += (b - r) * on_[3]; }
            L[i] = l; R[i] = r;
        }
        if (pos == 0) rig(L, R, n);

        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];
            for (int k = 4; k < 8; ++k) on_[k] = onS_[k].next(onT[k]);
            float wl, wr;
            if (tail_[0].running(onT[4] > 0.0f)) { oil_.process(l, r, on_[4], on_[4], wl, wr); tail_[0].track(onT[4] > 0.0f, wl, wr); }
            if (tail_[1].running(onT[5] > 0.0f)) { sulk_.process(l, r, on_[5], on_[5], wl, wr); tail_[1].track(onT[5] > 0.0f, wl, wr); }
            if (tail_[2].running(onT[6] > 0.0f)) { star_.process(l, r, on_[6], on_[6], wl, wr); tail_[2].track(onT[6] > 0.0f, wl, wr); }
            if (tail_[3].running(onT[7] > 0.0f)) { ecl_.process(l, r, on_[7], on_[7], wl, wr); tail_[3].track(onT[7] > 0.0f, wl, wr); }
            L[i] = l; R[i] = r;
        }
        if (pos == 2) rig(L, R, n);
        space(L, R, n);

        for (int i = 0; i < n; ++i)
        {
            const float dl = inL ? inL[i] : 0.0f, dr = inR ? inR[i] : dl;
            const float l = dcOutL_.hp(L[i]), r = dcOutR_.hp(R[i]);    // keep any offset out of the MPC mix
            const float mix = mixS_.next(mixT), vol = volS_.next(volT);
            outL[i] = safety(mpc::dsp::sanitize((dl + (l - dl) * mix) * vol));
            if (outR) outR[i] = safety(mpc::dsp::sanitize((dr + (r - dr) * mix) * vol));
        }
    }

    // RIG: NAM amp (mono, like a real amp) -> cab IR -> low / high cut, crossfaded in and out by Rig On.
    void rig(float* L, float* R, int n)
    {
        const float target = getBool(kRigOn) ? 1.0f : 0.0f;
        if (target == 0.0f && rigG_ <= 0.0f) return;
        eras::AssetPlayer& amp = players_[kBAmp];
        eras::AssetPlayer& cab = players_[kBCab];
        const bool useAmp = fileIndex(kBAmp, getInt(kRigAmp)) >= 0 && (amp.ready() || amp.busy());
        const bool useCab = fileIndex(kBCab, getInt(kRigCab)) >= 0 && (cab.ready() || cab.busy());
        float* wl = buf_[2].data(); float* wr = buf_[3].data();
        const float drive = m6::dbToGain(get(kRigDrive)), level = m6::dbToGain(get(kRigLevel));
        if (useAmp)
        {
            for (int i = 0; i < n; ++i) wl[i] = 0.5f * (L[i] + R[i]) * drive;
            amp.processNam(wl, wr, n);
            for (int i = 0; i < n; ++i) wr[i] = wl[i];
        }
        else { std::copy(L, L + n, wl); std::copy(R, R + n, wr); }
        const float step = 1.0f / (0.02f * sr_);
        for (int i = 0; i < n; ++i)
        {
            float a = wl[i], b = wr[i];
            if (useCab) { a = cab.convSample(a, 0); b = cab.convSample(b, 1); }
            a = rigF_[0].hp(rigF_[1].hp(a)); b = rigF_[2].hp(rigF_[3].hp(b));
            a = rigF_[4].lp(rigF_[5].lp(a)); b = rigF_[6].lp(rigF_[7].lp(b));
            a *= level; b *= level;
            rigG_ = target > rigG_ ? std::min(target, rigG_ + step) : std::max(target, rigG_ - step);
            L[i] += (a - L[i]) * rigG_; R[i] += (b - R[i]) * rigG_;
        }
    }

    // SPACE: convolution reverb from the user's IR, after everything else. Tails ring out when switched off.
    void space(float* L, float* R, int n)
    {
        const bool onNow = getBool(kSpaceOn);
        eras::AssetPlayer& ir = players_[kBRev];
        const bool useIr = fileIndex(kBRev, getInt(kSpaceIr)) >= 0 && (ir.ready() || ir.busy());
        if (!useIr || !spaceTail_.running(onNow)) { for (int i = 0; i < n; ++i) spaceS_.next(onNow ? 1.0f : 0.0f); return; }
        const float mix = pc(kSpaceMix);
        const float dryG = 1.0f - 0.5f * mix;
        const int size = (int)pre_.size();
        const int d = std::min(size - 1, (int)(get(kSpacePre) * 0.001f * sr_));
        for (int i = 0; i < n; ++i)
        {
            const float on = spaceS_.next(onNow ? 1.0f : 0.0f);
            pre_[(size_t)preW_] = 0.5f * (L[i] + R[i]) * on;
            int rd = preW_ - d; if (rd < 0) rd += size;
            const float x = pre_[(size_t)rd];
            if (++preW_ >= size) preW_ = 0;
            float a = ir.convSample(x, 0), b = ir.convSample(x, 1);
            a = spaceF_[0].lp(a); b = spaceF_[1].lp(b);
            spaceTail_.track(onNow, a, b);
            const float dg = 1.0f + (dryG - 1.0f) * on;
            L[i] = L[i] * dg + a * mix; R[i] = R[i] * dg + b * mix;
        }
    }

    float pc(int i) const { return get(i) * 0.01f; }
    // Soft safety limiter: transparent below -2 dBFS, rounds peaks off above it so stacked pedals never hard-clip.
    static float safety(float x)
    {
        const float t = 0.8f, a = std::fabs(x);
        if (a <= t) return x;
        const float y = t + (1.0f - t) * m6::fastTanh((a - t) / (1.0f - t));
        return x < 0.0f ? -y : y;
    }

    void update(const mpc::Transport& tr)
    {
        const double bpm = tr.tempoValid ? tr.bpm : 120.0;
        speck_.set(getInt(kRoot), getInt(kScale), getInt(kOctave), getInt(kPattern), getInt(kSteps), getInt(kSpeckRate),
                   pc(kWave), pc(kNoise), pc(kGlide), pc(kSwing), pc(kShape), getInt(kLength), get(kSpeckLevel));
        float pk[14];
        for (int k = 0; k < 14; ++k) pk[k] = pc(kPGain + k);
        prism_.set(pk);
        violet_.set(pc(kHollow), pc(kChorale), getInt(kChoraleMode), pc(kLayer), pc(kBloom), pc(kFuzz), getBool(kFuzzOn));
        float frame = get(kQuarkSpeed);
        const int qs = getInt(kQuarkSync);
        if (qs > 0 && qs < 5) frame = mpc::dsp::beatsToHz(kQuarkSyncBeats[qs], bpm);
        quark_.set(pc(kAtoms), frame, getInt(kQuarkMode) == 1, pc(kBlend), get(kQuarkVol));
        float oilT = get(kOilTime) * 0.001f * sr_;
        if (getInt(kOilSync) == 1) oilT = mpc::dsp::beatsToSamples(mpc::dsp::divisionBeats(getInt(kOilDiv)), bpm, sr_);
        oil_.set(getInt(kOilMode), oilT, pc(kFeedback), pc(kFluid), get(kOilRate), pc(kOilTone), pc(kOilMix), getBool(kOilHold));
        sulk_.set(getInt(kWetMode), pc(kSulkTime), pc(kModify), getInt(kLoopMode), pc(kLength2), pc(kLoopMod),
                  pc(kClock), pc(kGlue), pc(kSulkMix), getBool(kWetCh), getBool(kLoopCh), getBool(kFreeze));
        star_.set(pc(kStarFilter), (float)getInt(kPitch1), (float)getInt(kPitch2), pc(kCrush), get(kLag), pc(kMultiply),
                  pc(kDecay), get(kStarVol), pc(kStarMix), pc(kStarSpread));
        ecl_.set(getInt(kDarkMode), pc(kDarkC1), pc(kDarkC2), pc(kDarkDecay), pc(kDarkWet),
                 getInt(kLightMode), get(kLightRate), pc(kLightDepth), pc(kLightDecay), pc(kLightWet),
                 getInt(kRouting), pc(kEclSpread), pc(kEclDry), getBool(kEclHold));
        const bool hq = getBool(kNamHq);
        // Only load what is switched on, so an unused rig costs nothing.
        slots_[kBAmp].request(getBool(kRigOn) || rigG_ > 0.0f ? fileIndex(kBAmp, getInt(kRigAmp)) : -1, hq);
        slots_[kBCab].request(getBool(kRigOn) || rigG_ > 0.0f ? fileIndex(kBCab, getInt(kRigCab)) : -1, hq);
        slots_[kBRev].request(getBool(kSpaceOn) || spaceTail_.active ? fileIndex(kBRev, getInt(kSpaceIr)) : -1, hq);
        for (int k = 0; k < 4; ++k) rigF_[k].setLP(get(kRigLow), sr_);
        for (int k = 4; k < 8; ++k) rigF_[k].setLP(get(kRigHigh), sr_);
        for (auto& f : spaceF_) f.setLP(get(kSpaceTone), sr_);
    }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name = "Shoegaze Board";
        info.vendor = "ECHOSCAPE";
        info.uniqueId = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);
        info.version = 1100;
        info.isInstrument = false;
        info.numInputs = 2;
        info.numOutputs = 2;
        info.tailSamples = 48000 * 30;   // long reverbs, holds and loops
        return info;
    }
    static constexpr char kUid[5] = "Eo6Z";

    float sr_ = 44100.0f;
    m6::Speck speck_;
    m6::Prism prism_;
    m6::Violet violet_;
    m6::Quark quark_;
    m6::OilSlick oil_;
    m6::Sulk sulk_;
    m6::Collapsar star_;
    m6::Eclipse ecl_;
    m6::Tail tail_[4];
    m6::Smooth volS_, inS_, mixS_, onS_[8];
    m6::OnePole dcOutL_, dcOutR_;
    float on_[8] = {};
    int maxBlock_ = 512;
    std::vector<float> buf_[4];
    m6::OnePole rigF_[8], spaceF_[2];
    float rigG_ = 0.0f;
    m6::Smooth spaceS_;
    m6::Tail spaceTail_;
    std::vector<float> pre_;
    int preW_ = 0;
    eras::FileBank banks_[kNumBanks];
    eras::AssetSlot slots_[kNumBanks];
    eras::AssetPlayer players_[kNumBanks];
    eras::Loader loader_;
};

MPC_PLUGIN_ENTRY(ShoegazeBoard)
