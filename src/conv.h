// conv.h - zero-latency partitioned convolution for cabinet, mic and reverb impulse responses.
//
// The IR is split three ways so nothing waits and nothing spikes much:
//   taps [0, D)            direct time-domain FIR (D = 64)      -> no latency
//   taps [D, S)            uniform FFT partitions of B1 = 64    -> a block computed every 64 samples
//   taps [S, end)          uniform FFT partitions of B2 = 1024  -> a block computed every 1024 samples
// A partition stage whose IR segment starts at offset >= its block size can be computed at the end of
// each input block and still land in time, so the whole thing is latency-free.
//
// All memory is allocated by build() (worker thread); process() never allocates.
// SPDX-License-Identifier: MIT
#pragma once
#include <cmath>
#include <complex>
#include <cstring>
#include <vector>
#include <memory>

namespace eras {

// Plain complex multiply (std::complex's operator* checks for inf/NaN and is slow without -ffast-math).
inline std::complex<float> cmul(const std::complex<float>& a, const std::complex<float>& b)
{
    return { a.real() * b.real() - a.imag() * b.imag(), a.real() * b.imag() + a.imag() * b.real() };
}

// Iterative radix-2 complex FFT with precomputed twiddles.
class FFT
{
public:
    void init(int n)
    {
        n_ = n; tw_.resize((size_t)n / 2); rev_.resize((size_t)n);
        for (int i = 0; i < n / 2; ++i) tw_[(size_t)i] = std::polar(1.0f, -6.2831853f * (float)i / (float)n);
        int bits = 0; while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b); rev_[(size_t)i] = r; }
    }
    int size() const { return n_; }
    // In place; inverse is unscaled.
    void run(std::complex<float>* x, bool inverse) const
    {
        for (int i = 0; i < n_; ++i) { const int r = rev_[(size_t)i]; if (r > i) std::swap(x[i], x[r]); }
        for (int len = 2; len <= n_; len <<= 1)
        {
            const int half = len >> 1, step = n_ / len;
            for (int i = 0; i < n_; i += len)
                for (int j = 0; j < half; ++j)
                {
                    std::complex<float> w = tw_[(size_t)(j * step)];
                    if (inverse) w = std::conj(w);
                    const std::complex<float> u = x[i + j], v = cmul(x[i + j + half], w);
                    x[i + j] = u + v; x[i + j + half] = u - v;
                }
        }
    }
private:
    int n_ = 0;
    std::vector<std::complex<float>> tw_;
    std::vector<int> rev_;
};

// One uniform-partition stage covering IR taps [offset, offset + parts * B).
class ConvStage
{
public:
    // ir: whole IR, len taps. Builds the partition spectra for [offset, end).
    void build(const float* ir, int len, int offset, int B, int maxParts)
    {
        B_ = B; off_ = offset; fft_.init(2 * B);
        int parts = (len - offset + B - 1) / B;
        if (parts > maxParts) parts = maxParts;
        parts_ = parts < 0 ? 0 : parts;
        H_.assign((size_t)parts_ * (size_t)(2 * B), {0.0f, 0.0f});
        for (int p = 0; p < parts_; ++p)
        {
            std::complex<float>* h = &H_[(size_t)p * (size_t)(2 * B)];
            for (int i = 0; i < B; ++i)
            {
                const int t = offset + p * B + i;
                h[i] = { t < len ? ir[t] : 0.0f, 0.0f };
            }
            fft_.run(h, false);
        }
        X_.assign((size_t)parts_ * (size_t)(2 * B), {0.0f, 0.0f});
        work_.assign((size_t)(2 * B), {0.0f, 0.0f});
        acc_.assign((size_t)(2 * B), {0.0f, 0.0f});
        in_.assign((size_t)(2 * B), 0.0f);
        // Output ring: results for the block that just ended land offset samples later.
        ringLen_ = offset + 2 * B;
        ring_.assign((size_t)ringLen_, 0.0f);
        fill_ = 0; xpos_ = 0; rpos_ = 0;
    }
    bool active() const { return parts_ > 0; }

    // Push one input sample, return this stage's output sample for the same time.
    inline float tick(float x)
    {
        if (parts_ == 0) return 0.0f;
        in_[(size_t)(B_ + fill_)] = x;
        const float y = ring_[(size_t)rpos_];
        ring_[(size_t)rpos_] = 0.0f;
        if (++rpos_ >= ringLen_) rpos_ = 0;
        if (++fill_ == B_) { block(); fill_ = 0; }
        return y;
    }

private:
    void block()
    {
        const int N = 2 * B_;
        // Spectrum of the last 2B input samples (previous block + this one).
        std::complex<float>* X = &X_[(size_t)xpos_ * (size_t)N];
        for (int i = 0; i < N; ++i) X[i] = { in_[(size_t)i], 0.0f };
        fft_.run(X, false);
        std::memmove(in_.data(), in_.data() + B_, sizeof(float) * (size_t)B_);
        // Frequency-domain delay line: sum X[n - p] * H[p].
        std::fill(acc_.begin(), acc_.end(), std::complex<float>(0.0f, 0.0f));
        int xi = xpos_;
        for (int p = 0; p < parts_; ++p)
        {
            const std::complex<float>* Xp = &X_[(size_t)xi * (size_t)N];
            const std::complex<float>* Hp = &H_[(size_t)p * (size_t)N];
            for (int k = 0; k < N; ++k) acc_[(size_t)k] += cmul(Xp[k], Hp[k]);
            if (--xi < 0) xi = parts_ - 1;
        }
        if (++xpos_ >= parts_) xpos_ = 0;
        fft_.run(acc_.data(), true);
        // The last B outputs belong to the block that just ended, shifted by the stage offset.
        // That block started B samples ago; its output starts at (blockStart + offset).
        // rpos_ currently points at "now" (= blockStart + B), so write at rpos_ + offset - B.
        const float scale = 1.0f / (float)N;
        int w = rpos_ + off_ - B_;
        while (w >= ringLen_) w -= ringLen_;
        while (w < 0) w += ringLen_;
        for (int i = 0; i < B_; ++i)
        {
            ring_[(size_t)w] += acc_[(size_t)(B_ + i)].real() * scale;
            if (++w >= ringLen_) w = 0;
        }
    }

    int B_ = 0, off_ = 0, parts_ = 0, fill_ = 0, xpos_ = 0, rpos_ = 0, ringLen_ = 0;
    FFT fft_;
    std::vector<std::complex<float>> H_, X_, work_, acc_;
    std::vector<float> in_, ring_;
};

// A mono IR convolver with no latency. Build on a worker thread, run on the audio thread.
class Convolver
{
public:
    static constexpr int kDirect = 128, kB1 = 128, kSplit = 2048, kB2 = 1024;

    void build(const float* ir, int len)
    {
        len_ = len;
        const int d = len < kDirect ? len : kDirect;
        direct_.assign(ir, ir + d);
        direct_.resize(kDirect, 0.0f);
        hist_.assign(kDirect * 2, 0.0f); hpos_ = 0;
        s1_.build(ir, len < kSplit ? len : kSplit, kDirect, kB1, (kSplit - kDirect) / kB1);
        s2_.build(ir, len, kSplit, kB2, 1 << 20);
    }
    int length() const { return len_; }

    inline float process(float x)
    {
        // Direct part: history kept twice so the dot product reads one contiguous run.
        hist_[(size_t)hpos_] = x; hist_[(size_t)(hpos_ + kDirect)] = x;
        const float* h = &hist_[(size_t)(hpos_ + 1)];        // oldest .. newest
        float y = 0.0f;
        for (int i = 0; i < kDirect; ++i) y += direct_[(size_t)(kDirect - 1 - i)] * h[i];
        if (++hpos_ >= kDirect) hpos_ = 0;
        y += s1_.tick(x);
        if (s2_.active()) y += s2_.tick(x);
        return y;
    }

private:
    int len_ = 0, hpos_ = 0;
    std::vector<float> direct_, hist_;
    ConvStage s1_, s2_;
};

} // namespace eras
