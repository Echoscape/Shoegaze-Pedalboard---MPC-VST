// files.h - the user's own IR (.wav) and NAM (.nam) files, found in the plugin's Content folder.
//
//   <plugin folder>/Content/NAM/Preamp/   Input page preamps          (NAM)
//   <plugin folder>/Content/NAM/Drive/    Distortion page pedals      (NAM)
//   <plugin folder>/Content/NAM/Amp/      Amp page heads              (NAM)
//   <plugin folder>/Content/NAM/Master/   Master page tape / consoles (NAM)
//   <plugin folder>/Content/IR/Mic/       Input page mic IRs          (WAV)
//   <plugin folder>/Content/IR/Cab/       Cab page speaker IRs        (WAV)
//   <plugin folder>/Content/IR/Reverb/    Reverb page room IRs        (WAV)
//
// Folders are scanned once when the plugin loads (sorted by name, up to kMaxFiles each). Each page's
// Model knob lists the built-in models first, then these files. Files are read, parsed and prepared
// on a worker thread; the audio thread only swaps finished objects in and crossfades to them.
// SPDX-License-Identifier: MIT
#pragma once
#include "mpc_plugin.h"
#include "dsp/wav.h"
#include "conv.h"
#include "nam.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
#else
  #include <dirent.h>
#endif

namespace eras {

constexpr int kMaxFiles = 48;

inline std::vector<std::string> listFiles(const std::string& dir, const char* ext)
{
    std::vector<std::string> out;
    auto hasExt = [&](const std::string& n) {
        const size_t e = std::strlen(ext);
        if (n.size() <= e || n[0] == '.') return false;
        for (size_t i = 0; i < e; ++i) if (std::tolower((unsigned char)n[n.size() - e + i]) != ext[i]) return false;
        return true;
    };
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "/*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do { std::string n = fd.cFileName; if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && hasExt(n)) out.push_back(n); }
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    if (DIR* d = opendir(dir.c_str()))
    {
        while (dirent* e = readdir(d)) { std::string n = e->d_name; if (hasExt(n)) out.push_back(n); }
        closedir(d);
    }
#endif
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        std::string x = a, y = b;
        for (auto& c : x) c = (char)std::tolower((unsigned char)c);
        for (auto& c : y) c = (char)std::tolower((unsigned char)c);
        return x < y;
    });
    if ((int)out.size() > kMaxFiles) out.resize(kMaxFiles);
    return out;
}

// Display name: file name without extension, shortened for the MPC screen.
inline std::string displayName(const std::string& file)
{
    std::string n = file.substr(0, file.find_last_of('.'));
    for (auto& c : n) if (c == '_') c = ' ';
    if (n.size() > 22) n = n.substr(0, 21) + "~";
    return n;
}

struct FileBank
{
    std::string dir;
    std::vector<std::string> files, names;
    void scan(const std::string& sub, const char* ext)
    {
        dir = mpc::contentPath(sub);
        files = listFiles(dir, ext);
        names.clear();
        for (const auto& f : files) names.push_back(displayName(f));
    }
    int count() const { return (int)files.size(); }
    std::string path(int i) const { return dir + "/" + files[(size_t)i]; }
};

// A prepared asset, built on the worker and handed to the audio thread.
struct Asset
{
    int index = -1;               // file index it was built from (-1 = none)
    bool hq = false;
    bool ok = false;
    // NAM: one network per channel (stereo pages run two).
    std::unique_ptr<NamModel> nam[2];
    // IR: one convolver per channel.
    Convolver conv[2];
    float irGain = 1.0f;
};

// One loadable slot (e.g. "the Amp page's NAM"). Audio thread: request(), poll(). Worker: service().
class AssetSlot
{
public:
    enum Kind { Nam, Ir };
    void init(Kind k, const FileBank* bank, int channels, int maxIrLen)
    { kind_ = k; bank_ = bank; channels_ = channels; maxIr_ = maxIrLen; }

    // Audio thread: ask for file i (or -1).
    void request(int i, bool hq) { want_.store(i, std::memory_order_relaxed); hq_.store(hq, std::memory_order_relaxed); }

    // Audio thread, once per block: take a finished asset if one is waiting.
    // Returns true when the active asset changed (old one goes to *fading for a crossfade).
    bool poll(Asset*& active, Asset*& fading)
    {
        if (fading != nullptr) return false;                          // let the current fade finish first
        Asset* p = pending_.load(std::memory_order_acquire);
        if (p == nullptr || retired_.load(std::memory_order_acquire) != nullptr) return false;
        pending_.store(nullptr, std::memory_order_release);
        fading = active;
        active = p;
        return true;
    }
    // Audio thread: the fade is over; hand the old asset back for deleting.
    void retire(Asset*& fading)
    {
        if (fading == nullptr || retired_.load(std::memory_order_acquire) != nullptr) return;
        retired_.store(fading, std::memory_order_release);
        fading = nullptr;
    }

    // Worker thread (and prepare(), outside audio): builds the wanted asset if it changed.
    void service(float sr)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (Asset* r = retired_.exchange(nullptr, std::memory_order_acq_rel)) delete r;
        if (pending_.load(std::memory_order_acquire) != nullptr) return;
        const int w = want_.load(std::memory_order_relaxed);
        const bool hq = hq_.load(std::memory_order_relaxed);
        if (w == built_ && (kind_ == Ir || hq == builtHq_) && sr == builtSr_) return;
        built_ = w; builtHq_ = hq; builtSr_ = sr;
        Asset* a = new Asset();
        a->index = w; a->hq = hq;
        if (w >= 0 && bank_ && w < bank_->count())
        {
            std::vector<uint8_t> bytes;
            if (mpc::readFile(bank_->path(w), bytes))
            {
                if (kind_ == Nam)
                {
                    a->ok = true;
                    for (int c = 0; c < channels_; ++c)
                    {
                        a->nam[c] = loadNam(bytes, hq);
                        if (!a->nam[c] || !a->nam[c]->error.empty()) { a->ok = false; break; }
                    }
                }
                else
                {
                    ::dsp::WavData wav;
                    if (::dsp::parseWav(bytes, wav) && wav.numFrames() > 0) { buildIr(*a, wav, sr); a->ok = true; }
                }
            }
        }
        failed_.store(w >= 0 && !a->ok, std::memory_order_relaxed);
        pending_.store(a, std::memory_order_release);
    }
    bool failed() const { return failed_.load(std::memory_order_relaxed); }
    void destroy(Asset*& active, Asset*& fading)
    {
        delete active; active = nullptr; delete fading; fading = nullptr;
        delete pending_.exchange(nullptr); delete retired_.exchange(nullptr);
    }

private:
    void buildIr(Asset& a, const ::dsp::WavData& wav, float sr)
    {
        const double ratio = wav.sampleRate / (double)sr;
        int len = (int)((double)wav.numFrames() / ratio);
        if (len > maxIr_) len = maxIr_;
        if (len < 1) len = 1;
        std::vector<float> ir[2];
        double energy = 0.0;
        for (int c = 0; c < channels_; ++c)
        {
            const std::vector<float>& src = wav.channels[(size_t)std::min(c, wav.numChannels() - 1)];
            ir[c].resize((size_t)len);
            for (int i = 0; i < len; ++i)
            {
                const double p = (double)i * ratio;
                const size_t i0 = (size_t)p;
                const float f = (float)(p - (double)i0);
                const float s0 = i0 < src.size() ? src[i0] : 0.0f, s1 = i0 + 1 < src.size() ? src[i0 + 1] : 0.0f;
                ir[c][(size_t)i] = (s0 + (s1 - s0) * f) * (float)(ratio < 1.0 ? ratio : 1.0);
            }
            // Fade out the last 5 % so a cut-off IR does not click.
            const int fade = std::max(1, len / 20);
            for (int i = 0; i < fade; ++i) ir[c][(size_t)(len - 1 - i)] *= (float)i / (float)fade;
            for (float v : ir[c]) energy += (double)v * v;
        }
        // Normalise to unity energy per channel: IRs from different packs arrive at very different levels.
        a.irGain = energy > 1e-12 ? (float)(1.0 / std::sqrt(energy / channels_)) : 1.0f;
        for (int c = 0; c < channels_; ++c)
        {
            for (float& v : ir[c]) v *= a.irGain;
            a.conv[c].build(ir[c].data(), len);
        }
    }

    Kind kind_ = Nam;
    const FileBank* bank_ = nullptr;
    int channels_ = 1, maxIr_ = 4096;
    std::atomic<int> want_{-1};
    std::atomic<bool> hq_{false}, failed_{false};
    std::atomic<Asset*> pending_{nullptr}, retired_{nullptr};
    int built_ = -1; bool builtHq_ = false; float builtSr_ = 0.0f;
    std::mutex mutex_;
};

// The worker thread that services every slot.
class Loader
{
public:
    void start(std::vector<AssetSlot*> slots)
    {
        slots_ = std::move(slots);
        run_.store(true);
        thread_ = std::thread([this] {
            while (run_.load())
            {
                const float sr = sr_.load();
                if (sr > 0.0f) for (AssetSlot* s : slots_) s->service(sr);
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
        });
    }
    void setSampleRate(float sr) { sr_.store(sr); }
    void stop() { run_.store(false); if (thread_.joinable()) thread_.join(); }
    ~Loader() { stop(); }
private:
    std::vector<AssetSlot*> slots_;
    std::thread thread_;
    std::atomic<bool> run_{false};
    std::atomic<float> sr_{0.0f};
};

// Runs a slot's asset on audio with a short crossfade when it changes. Mono or stereo.
class AssetPlayer
{
public:
    void init(AssetSlot* slot, int channels) { slot_ = slot; ch_ = channels; }
    void prepare(float sr) { fadeInc_ = 1.0f / (0.03f * sr); }
    bool ready() const { return active_ && active_->ok; }
    bool busy() const { return fading_ != nullptr; }
    int index() const { return active_ ? active_->index : -1; }

    // Call once per block before processing.
    void update()
    {
        if (slot_->poll(active_, fading_)) fade_ = 0.0f;
    }
    void release() { slot_->destroy(active_, fading_); }
    // Outside audio: skip the crossfade (used when preparing).
    void finishFade() { fade_ = 1.0f; slot_->retire(fading_); }

    // Process a block in place (NAM runs in chunks of up to 64).
    void processNam(float* l, float* r, int n)
    {
        float tmpA[WaveNet::kMaxBlock], tmpB[WaveNet::kMaxBlock], tmpC[WaveNet::kMaxBlock];
        for (int s = 0; s < n; s += WaveNet::kMaxBlock)
        {
            const int m = std::min(WaveNet::kMaxBlock, n - s);
            for (int c = 0; c < ch_; ++c)
            {
                float* io = (c == 0 ? l : r) + s;
                float* outNew = tmpA; float* outOld = tmpB;
                runNam(active_, c, io, outNew, m);
                if (fading_ != nullptr)
                {
                    runNam(fading_, c, io, outOld, m);
                    float f = fade_;
                    for (int i = 0; i < m; ++i) { f = std::min(1.0f, f + fadeInc_); tmpC[i] = outOld[i] + (outNew[i] - outOld[i]) * f; }
                    std::copy(tmpC, tmpC + m, io);
                }
                else std::copy(outNew, outNew + m, io);
            }
            if (fading_ != nullptr) { fade_ = std::min(1.0f, fade_ + fadeInc_ * (float)m); if (fade_ >= 1.0f) slot_->retire(fading_); }
        }
    }
    // One IR sample per channel.
    inline float convSample(float x, int c)
    {
        float y = runIr(active_, c, x);
        if (fading_ != nullptr)
        {
            const float o = runIr(fading_, c, x);
            y = o + (y - o) * fade_;
            if (c == ch_ - 1) { fade_ += fadeInc_; if (fade_ >= 1.0f) { fade_ = 1.0f; slot_->retire(fading_); } }
        }
        return y;
    }

private:
    static void runNam(Asset* a, int c, const float* in, float* out, int n)
    {
        if (a == nullptr || !a->ok || !a->nam[c]) { std::copy(in, in + n, out); return; }
        a->nam[c]->net.processBlock(in, out, n);
        const float g = a->nam[c]->outGain;
        for (int i = 0; i < n; ++i) out[i] *= g;
    }
    static inline float runIr(Asset* a, int c, float x)
    {
        if (a == nullptr || !a->ok) return x;
        return a->conv[c].process(x);
    }
    AssetSlot* slot_ = nullptr;
    Asset* active_ = nullptr;
    Asset* fading_ = nullptr;
    int ch_ = 1;
    float fade_ = 1.0f, fadeInc_ = 0.001f;
};

} // namespace eras
