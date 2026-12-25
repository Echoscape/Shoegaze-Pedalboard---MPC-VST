// nam.h - a small, dependency-free runner for Neural Amp Modeler (.nam) WaveNet captures.
//
// Supports the WaveNet family as written by the NAM trainer:
//   - "A1" files (kernel_size, head_size / head_bias, Tanh, optional gated layers, several layer arrays)
//   - "A2" files (version 0.7: kernel_sizes, bottleneck, per-layer activations, a head conv with a kernel)
//   - "SlimmableContainer" files holding several sizes of the same capture: ERAs runs the smallest one
//     by default (light on the MPC's CPU) and the largest one when HQ is on.
// Not supported (the file is skipped and shows "(unsupported)"): LSTM / ConvNet / Linear models,
// grouped convolutions, FiLM conditioning, post-stack heads, head1x1.
//
// Written from the public NAM file format and the MIT-licensed NeuralAmpModelerCore as a reference;
// no code copied. Loading happens on a worker thread; process() never allocates.
// SPDX-License-Identifier: MIT
#pragma once
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace eras {

// ---------------------------------------------------------------------------------------------- JSON
struct Json
{
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    double num = 0.0; bool b = false; std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;
    std::vector<float> fnums;          // numeric arrays are kept flat here (the weights)

    const Json* get(const char* key) const
    {
        if (type != Obj) return nullptr;
        for (const auto& kv : obj) if (kv.first == key) return &kv.second;
        return nullptr;
    }
    double n(const char* key, double def) const { const Json* j = get(key); return (j && j->type == Num) ? j->num : (j && j->type == Bool ? (j->b ? 1.0 : 0.0) : def); }
    bool has(const char* key) const { const Json* j = get(key); return j && j->type != Null; }
};

class JsonParser
{
public:
    explicit JsonParser(const char* p, const char* end) : p_(p), e_(end) {}
    bool parse(Json& out) { ws(); return value(out); }
private:
    const char* p_; const char* e_;
    void ws() { while (p_ < e_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t')) ++p_; }
    bool value(Json& j)
    {
        if (p_ >= e_) return false;
        const char c = *p_;
        if (c == '{') return object(j);
        if (c == '[') return array(j);
        if (c == '"') { j.type = Json::Str; return string(j.str); }
        if (!std::strncmp(p_, "true", 4)) { j.type = Json::Bool; j.b = true; p_ += 4; return true; }
        if (!std::strncmp(p_, "false", 5)) { j.type = Json::Bool; j.b = false; p_ += 5; return true; }
        if (!std::strncmp(p_, "null", 4)) { j.type = Json::Null; p_ += 4; return true; }
        if (!std::strncmp(p_, "NaN", 3)) { j.type = Json::Num; j.num = 0.0; p_ += 3; return true; }
        char* end = nullptr;
        j.num = std::strtod(p_, &end);
        if (end == p_) return false;
        j.type = Json::Num; p_ = end; return true;
    }
    bool string(std::string& s)
    {
        ++p_;
        while (p_ < e_ && *p_ != '"')
        {
            if (*p_ == '\\' && p_ + 1 < e_) { ++p_; s += (*p_ == 'n') ? '\n' : *p_; ++p_; continue; }
            s += *p_++;
        }
        if (p_ >= e_) return false;
        ++p_; return true;
    }
    bool array(Json& j)
    {
        j.type = Json::Arr; ++p_; ws();
        if (p_ < e_ && *p_ == ']') { ++p_; return true; }
        bool allNum = true;
        for (;;)
        {
            ws();
            if (allNum && p_ < e_ && (*p_ == '-' || (*p_ >= '0' && *p_ <= '9')))
            {
                char* end = nullptr;
                const double v = std::strtod(p_, &end);
                if (end == p_) return false;
                p_ = end; j.fnums.push_back((float)v);
            }
            else
            {
                if (allNum && !j.fnums.empty())
                    for (float v : j.fnums) { Json k; k.type = Json::Num; k.num = v; j.arr.push_back(k); }
                if (allNum) j.fnums.clear();
                allNum = false;
                Json v; if (!value(v)) return false;
                j.arr.push_back(std::move(v));
            }
            ws();
            if (p_ < e_ && *p_ == ',') { ++p_; continue; }
            if (p_ < e_ && *p_ == ']') { ++p_; break; }
            return false;
        }
        if (allNum) for (float v : j.fnums) { Json k; k.type = Json::Num; k.num = v; if (j.fnums.size() <= 64) j.arr.push_back(k); }
        return true;
    }
    bool object(Json& j)
    {
        j.type = Json::Obj; ++p_; ws();
        if (p_ < e_ && *p_ == '}') { ++p_; return true; }
        for (;;)
        {
            ws(); std::string key;
            if (p_ >= e_ || *p_ != '"' || !string(key)) return false;
            ws(); if (p_ >= e_ || *p_ != ':') return false;
            ++p_; ws();
            Json v; if (!value(v)) return false;
            j.obj.emplace_back(std::move(key), std::move(v));
            ws();
            if (p_ < e_ && *p_ == ',') { ++p_; continue; }
            if (p_ < e_ && *p_ == '}') { ++p_; break; }
            return false;
        }
        return true;
    }
};

// ---------------------------------------------------------------------------------------- activations
enum class Act { Tanh, ReLU, Leaky, Sigmoid, SiLU, Hardtanh, Softsign, Identity };
inline float applyAct(Act a, float x, float slope)
{
    switch (a)
    {
        case Act::Tanh:     return std::tanh(x);
        case Act::ReLU:     return x > 0.0f ? x : 0.0f;   // (fixed kernels use slope 0)
        case Act::Leaky:    return x > 0.0f ? x : x * slope;
        case Act::Sigmoid:  return 1.0f / (1.0f + std::exp(-x));
        case Act::SiLU:     return x / (1.0f + std::exp(-x));
        case Act::Hardtanh: return x > 1.0f ? 1.0f : (x < -1.0f ? -1.0f : x);
        case Act::Softsign: return x / (1.0f + std::fabs(x));
        default:            return x;
    }
}
inline bool parseAct(const Json* j, Act& a, float& slope)
{
    slope = 0.01f;
    std::string name;
    if (!j) return false;
    if (j->type == Json::Str) name = j->str;
    else if (j->type == Json::Obj)
    {
        const Json* t = j->get("type"); if (!t) t = j->get("name");
        if (!t || t->type != Json::Str) return false;
        name = t->str; slope = (float)j->n("negative_slope", 0.01);
    }
    else return false;
    if (name == "Tanh" || name == "Fasttanh") a = Act::Tanh;
    else if (name == "ReLU") { a = Act::ReLU; slope = 0.0f; }
    else if (name == "LeakyReLU") a = Act::Leaky;
    else if (name == "Sigmoid") a = Act::Sigmoid;
    else if (name == "SiLU" || name == "Swish") a = Act::SiLU;
    else if (name == "Hardtanh") a = Act::Hardtanh;
    else if (name == "Softsign") a = Act::Softsign;
    else return false;
    return true;
}

// ------------------------------------------------------------------------------------------- WaveNet
// One sample at a time; each layer keeps a ring of its input history (time-major, channels contiguous).
class WaveNet
{
public:
    struct Layer
    {
        int K = 3, dil = 1;
        Act act = Act::Tanh; float slope = 0.01f;
        bool gated = false, has1x1 = true;
        std::vector<float> convW;   // [k][out z][in c]
        std::vector<float> convB;   // [z]
        std::vector<float> mixW;    // [z][cond]
        std::vector<float> w1;      // [c][b]
        std::vector<float> b1;      // [c]
        std::vector<float> ring;    // [ringLen][C]
        using Fn = void (*)(Layer&, int, int, int, int, int, const float*, int, const float*, float*, float*, float*);
        Fn fn = nullptr;            // size-specialised kernel when one exists
    };
    struct Array
    {
        int in = 1, cond = 1, C = 8, Bn = 8, headOut = 1, headK = 1;
        bool headBias = false;
        std::vector<float> rech;    // [C][in]
        std::vector<Layer> layers;
        std::vector<float> headW;   // [k][out][Bn]
        std::vector<float> headB;
        std::vector<float> headRing; // [ringLen][Bn]
    };

    bool build(const Json& cfg, const std::vector<float>& w, std::string& err)
    {
        const Json* layers = cfg.get("layers");
        if (!layers || layers->type != Json::Arr || layers->arr.empty()) { err = "no layers"; return false; }
        if (cfg.has("head")) { err = "post-stack head"; return false; }
        size_t wi = 0;
        auto take = [&](std::vector<float>& dst, size_t n) -> bool {
            if (wi + n > w.size()) return false;
            dst.assign(w.begin() + (long)wi, w.begin() + (long)(wi + n)); wi += n; return true;
        };
        int maxLook = 1;
        for (const Json& L : layers->arr)
        {
            Array A;
            A.in = (int)L.n("input_size", 1); A.cond = (int)L.n("condition_size", 1);
            A.C = (int)L.n("channels", 8); A.Bn = (int)L.n("bottleneck", A.C);
            if (L.n("groups_input", 1) != 1 || L.n("groups_input_mixin", 1) != 1) { err = "groups"; return false; }
            bool l1x1 = true;
            if (const Json* j = L.get("layer1x1")) { l1x1 = j->n("active", 1) != 0; if (j->n("groups", 1) != 1) { err = "groups"; return false; } }
            if (const Json* j = L.get("head1x1")) if (j->n("active", 0) != 0) { err = "head1x1"; return false; }
            for (const char* f : { "conv_pre_film", "conv_post_film", "input_mixin_pre_film", "input_mixin_post_film",
                                   "activation_pre_film", "activation_post_film", "layer1x1_post_film", "head1x1_post_film" })
                if (const Json* j = L.get(f)) if (j->n("active", 0) != 0) { err = "FiLM"; return false; }
            if (const Json* h = L.get("head"); h && h->type == Json::Obj)
            { A.headOut = (int)h->n("out_channels", 1); A.headK = (int)h->n("kernel_size", 1); A.headBias = h->n("bias", 0) != 0;
              if (h->n("head_dilation", 1) != 1) { err = "head dilation"; return false; } }
            else { A.headOut = (int)L.n("head_size", 1); A.headK = 1; A.headBias = L.n("head_bias", 0) != 0; }
            const Json* dil = L.get("dilations");
            if (!dil || dil->type != Json::Arr) { err = "dilations"; return false; }
            const int nL = (int)dil->arr.size();
            std::vector<int> ks((size_t)nL, (int)L.n("kernel_size", 3));
            if (const Json* k = L.get("kernel_sizes"); k && k->type == Json::Arr && (int)k->arr.size() == nL)
                for (int i = 0; i < nL; ++i) ks[(size_t)i] = (int)k->arr[(size_t)i].num;
            const Json* act = L.get("activation");
            const Json* gm = L.get("gating_mode");
            const bool gatedAll = L.n("gated", 0) != 0;
            // Rechannel (no bias).
            if (!take(A.rech, (size_t)(A.C * A.in))) { err = "weights short"; return false; }
            for (int i = 0; i < nL; ++i)
            {
                Layer ly; ly.K = ks[(size_t)i]; ly.dil = (int)dil->arr[(size_t)i].num; ly.has1x1 = l1x1;
                const Json* a = (act && act->type == Json::Arr) ? &act->arr[(size_t)i] : act;
                if (!parseAct(a, ly.act, ly.slope)) { err = "activation"; return false; }
                ly.gated = gatedAll;
                if (gm && gm->type == Json::Arr && i < (int)gm->arr.size())
                {
                    const Json& g = gm->arr[(size_t)i];
                    if (g.type == Json::Str && g.str != "none") { if (g.str == "gated") ly.gated = true; else { err = "gating " + g.str; return false; } }
                }
                const int Z = ly.gated ? 2 * A.Bn : A.Bn;
                // Conv: flattened [out][in][k]; store as [k][out][in].
                std::vector<float> tmp;
                if (!take(tmp, (size_t)(Z * A.C * ly.K))) { err = "weights short"; return false; }
                ly.convW.assign((size_t)(ly.K * Z * A.C), 0.0f);
                for (int o = 0; o < Z; ++o) for (int c = 0; c < A.C; ++c) for (int k = 0; k < ly.K; ++k)
                    ly.convW[(size_t)((k * Z + o) * A.C + c)] = tmp[(size_t)((o * A.C + c) * ly.K + k)];
                if (!take(ly.convB, (size_t)Z)) { err = "weights short"; return false; }
                if (!take(ly.mixW, (size_t)(Z * A.cond))) { err = "weights short"; return false; }
                if (l1x1) { if (!take(ly.w1, (size_t)(A.C * A.Bn)) || !take(ly.b1, (size_t)A.C)) { err = "weights short"; return false; } }
                const int look = ly.dil * (ly.K - 1);
                if (look > maxLook) maxLook = look;
                A.layers.push_back(std::move(ly));
            }
            std::vector<float> tmp;
            if (!take(tmp, (size_t)(A.headOut * A.Bn * A.headK))) { err = "weights short"; return false; }
            A.headW.assign(tmp.size(), 0.0f);
            for (int o = 0; o < A.headOut; ++o) for (int c = 0; c < A.Bn; ++c) for (int k = 0; k < A.headK; ++k)
                A.headW[(size_t)((k * A.headOut + o) * A.Bn + c)] = tmp[(size_t)((o * A.Bn + c) * A.headK + k)];
            if (A.headBias && !take(A.headB, (size_t)A.headOut)) { err = "weights short"; return false; }
            if (A.headK - 1 > maxLook) maxLook = A.headK - 1;
            arrays_.push_back(std::move(A));
        }
        if (wi + 1 > w.size()) { err = "weights short"; return false; }
        headScale_ = w[wi++];
        if (wi != w.size()) { err = "weights mismatch"; return false; }
        // Check chaining.
        for (size_t i = 1; i < arrays_.size(); ++i)
            if (arrays_[i].in != arrays_[i - 1].C || arrays_[i].Bn != arrays_[i - 1].headOut) { err = "array chain"; return false; }
        if (arrays_.back().headOut != 1) { err = "multi output"; return false; }
        ringLen_ = 1; while (ringLen_ <= maxLook + kMaxBlock + 1) ringLen_ <<= 1;
        int maxC = 1;
        for (Array& A : arrays_)
        {
            for (Layer& ly : A.layers) { ly.ring.assign((size_t)((ringLen_ + kMaxBlock) * A.C), 0.0f); ly.fn = pickKernel(ly, A.C, A.Bn, A.cond); }
            A.headRing.assign((size_t)((ringLen_ + kMaxBlock) * A.Bn), 0.0f);
            maxC = std::max(maxC, std::max(A.C, std::max(2 * A.Bn, A.headOut)));
        }
        const size_t nb = (size_t)(maxC * kMaxBlock); bufA_.assign(nb, 0.0f); bufB_.assign(nb, 0.0f);
        prev_.assign(nb, 0.0f); z_.assign(nb, 0.0f); head_.assign(nb, 0.0f); headOut_.assign(nb, 0.0f);
        pos_ = 0;
        return true;
    }

    int receptiveField() const
    {
        int r = 0;
        for (const Array& A : arrays_) { for (const Layer& l : A.layers) r += l.dil * (l.K - 1); r += A.headK - 1; }
        return r;
    }

    static constexpr int kMaxBlock = 64;
    // Layout: every buffer is channel-major, [channel][time]. Rings are [channel][ringLen + kMaxBlock]
    // with the first kMaxBlock samples mirrored past the end, so any block-long read is contiguous.

    void processBlock(const float* x, float* y, int n)
    {
        const int mask = ringLen_ - 1;
        const int stride = ringLen_ + kMaxBlock;
        float* cur = bufA_.data();
        float* nxt = bufB_.data();
        for (size_t ai = 0; ai < arrays_.size(); ++ai)
        {
            Array& A = arrays_[ai];
            float* headAcc = head_.data();                         // [Bn][kMaxBlock]
            if (ai == 0)
            {
                for (int b = 0; b < A.Bn; ++b) std::fill(headAcc + b * kMaxBlock, headAcc + b * kMaxBlock + n, 0.0f);
                for (int c = 0; c < A.C; ++c) { const float w = A.rech[(size_t)c]; float* d = cur + c * kMaxBlock; for (int t = 0; t < n; ++t) d[t] = w * x[t]; }
            }
            else
            {
                const int Cp = arrays_[ai - 1].C;
                for (int b = 0; b < A.Bn; ++b) std::copy(headOut_.data() + b * kMaxBlock, headOut_.data() + b * kMaxBlock + n, headAcc + b * kMaxBlock);
                for (int c = 0; c < A.C; ++c)
                {
                    float* d = cur + c * kMaxBlock;
                    std::fill(d, d + n, 0.0f);
                    for (int i = 0; i < Cp; ++i)
                    {
                        const float w = A.rech[(size_t)(c * A.in + i)];
                        const float* sp = prev_.data() + i * kMaxBlock;
                        for (int t = 0; t < n; ++t) d[t] += w * sp[t];
                    }
                }
            }
            for (Layer& ly : A.layers)
            {
                for (int c = 0; c < A.C; ++c) writeRing(ly.ring.data() + c * stride, cur + c * kMaxBlock, n, mask);
                if (ly.fn) ly.fn(ly, A.C, A.Bn, A.cond, pos_, mask, x, n, cur, nxt, z_.data(), headAcc);
                else layerGeneric(ly, A.C, A.Bn, A.cond, pos_, mask, x, n, cur, nxt, z_.data(), headAcc);
                std::swap(cur, nxt);
            }
            // Head conv over the accumulated head history.
            for (int b = 0; b < A.Bn; ++b) writeRing(A.headRing.data() + b * stride, headAcc + b * kMaxBlock, n, mask);
            for (int o = 0; o < A.headOut; ++o)
            {
                float* d = headOut_.data() + o * kMaxBlock;
                const float bias = A.headBias ? A.headB[(size_t)o] : 0.0f;
                for (int t = 0; t < n; ++t) d[t] = bias;
                for (int k = 0; k < A.headK; ++k)
                {
                    const int st = (pos_ - (A.headK - 1 - k)) & mask;
                    for (int b = 0; b < A.Bn; ++b)
                    {
                        const float w = A.headW[(size_t)((k * A.headOut + o) * A.Bn + b)];
                        const float* h = A.headRing.data() + b * stride + st;
                        for (int t = 0; t < n; ++t) d[t] += w * h[t];
                    }
                }
            }
            for (int c = 0; c < A.C; ++c) std::copy(cur + c * kMaxBlock, cur + c * kMaxBlock + n, prev_.data() + c * kMaxBlock);
        }
        pos_ = (pos_ + n) & mask;
        for (int t = 0; t < n; ++t) y[t] = headOut_[(size_t)t] * headScale_;
    }

    float process(float x) { float y; processBlock(&x, &y, 1); return y; }

    // Write n samples at pos_ into a mirrored ring channel.
    void writeRing(float* r, const float* src, int n, int mask) const
    {
        for (int t = 0; t < n; ++t)
        {
            const int i = (pos_ + t) & mask;
            r[i] = src[t];
            if (i < kMaxBlock) r[i + ringLen_] = src[t];
        }
    }

    // Generic layer: any sizes (slower).
    static void layerGeneric(Layer& ly, int C, int Bn, int cond, int pos, int mask, const float* x, int n,
                             const float* cur, float* nxt, float* zbuf, float* headAcc)
    {
        const int Z = ly.gated ? 2 * Bn : Bn;
        const int stride = mask + 1 + kMaxBlock;
        for (int o = 0; o < Z; ++o)
        {
            float* z = zbuf + o * kMaxBlock;
            const float b = ly.convB[(size_t)o], m = ly.mixW[(size_t)(o * cond)];
            for (int t = 0; t < n; ++t) z[t] = b + m * x[t];
        }
        for (int k = 0; k < ly.K; ++k)
        {
            const int st = (pos - ly.dil * (ly.K - 1 - k)) & mask;
            for (int o = 0; o < Z; ++o)
            {
                float* z = zbuf + o * kMaxBlock;
                for (int c = 0; c < C; ++c)
                {
                    const float w = ly.convW[(size_t)((k * Z + o) * C + c)];
                    const float* h = ly.ring.data() + c * stride + st;
                    for (int t = 0; t < n; ++t) z[t] += w * h[t];
                }
            }
        }
        for (int b = 0; b < Bn; ++b)
        {
            float* z = zbuf + b * kMaxBlock;
            for (int t = 0; t < n; ++t)
            {
                float v = applyAct(ly.act, z[t], ly.slope);
                if (ly.gated) v *= 1.0f / (1.0f + std::exp(-zbuf[(b + Bn) * kMaxBlock + t]));
                z[t] = v; headAcc[b * kMaxBlock + t] += v;
            }
        }
        for (int c = 0; c < C; ++c)
        {
            float* d = nxt + c * kMaxBlock; const float* s0 = cur + c * kMaxBlock;
            if (!ly.has1x1) { std::copy(s0, s0 + n, d); continue; }
            const float bb = ly.b1[(size_t)c];
            for (int t = 0; t < n; ++t) d[t] = s0[t] + bb;
            for (int b = 0; b < Bn; ++b)
            {
                const float w = ly.w1[(size_t)(c * Bn + b)];
                const float* z = zbuf + b * kMaxBlock;
                for (int t = 0; t < n; ++t) d[t] += w * z[t];
            }
        }
    }

    // Fixed-size kernel (ungated, condition size 1, layer1x1 on). Inner loops run over time: they vectorise.
    template <int C, int B, int ACT>
    static void layerFixed(Layer& ly, int, int, int, int pos, int mask, const float* x, int n,
                           const float* cur, float* nxt, float* zbuf, float* headAcc)
    {
        const int stride = mask + 1 + kMaxBlock;
        const float* ring = ly.ring.data();
        for (int o = 0; o < B; ++o)
        {
            float* z = zbuf + o * kMaxBlock;
            const float b = ly.convB[(size_t)o], m = ly.mixW[(size_t)o];
            for (int t = 0; t < kMaxBlock; ++t) z[t] = b + m * x[t < n ? t : 0];
        }
        const int K = ly.K, d = ly.dil;
        const float* Wk = ly.convW.data();
        for (int k = 0; k < K; ++k, Wk += B * C)
        {
            const int st = (pos - d * (K - 1 - k)) & mask;
            for (int c = 0; c < C; ++c)
            {
                const float* h = ring + c * stride + st;
                for (int o = 0; o < B; ++o)
                {
                    const float w = Wk[o * C + c];
                    float* z = zbuf + o * kMaxBlock;
                    for (int t = 0; t < n; ++t) z[t] += w * h[t];
                }
            }
        }
        const float slope = ly.slope;
        for (int b = 0; b < B; ++b)
        {
            float* z = zbuf + b * kMaxBlock;
            float* ha = headAcc + b * kMaxBlock;
            for (int t = 0; t < n; ++t)
            {
                float v = z[t];
                if (ACT == 0) v = v > 0.0f ? v : v * slope;
                else v = fastTanhNam(v);
                z[t] = v; ha[t] += v;
            }
        }
        for (int c = 0; c < C; ++c)
        {
            float* dd = nxt + c * kMaxBlock; const float* s0 = cur + c * kMaxBlock;
            const float bb = ly.b1[(size_t)c];
            for (int t = 0; t < n; ++t) dd[t] = s0[t] + bb;
            for (int b = 0; b < B; ++b)
            {
                const float w = ly.w1[(size_t)(c * B + b)];
                const float* z = zbuf + b * kMaxBlock;
                for (int t = 0; t < n; ++t) dd[t] += w * z[t];
            }
        }
    }
    static inline float fastTanhNam(float x)
    {
        x = x > 4.97f ? 4.97f : (x < -4.97f ? -4.97f : x);
        const float x2 = x * x;
        const float a = x * (135135.0f + x2 * (17325.0f + x2 * (378.0f + x2)));
        const float b = 135135.0f + x2 * (62370.0f + x2 * (3150.0f + x2 * 28.0f));
        return a / b;
    }
    template <int C, int B>
    static Layer::Fn pickAct(const Layer& ly)
    {
        if (ly.act == Act::Leaky || ly.act == Act::ReLU) return &layerFixed<C, B, 0>;
        if (ly.act == Act::Tanh) return &layerFixed<C, B, 1>;
        return nullptr;
    }
    static Layer::Fn pickKernel(const Layer& ly, int C, int Bn, int cond)
    {
        if (ly.gated || cond != 1 || !ly.has1x1) return nullptr;
        if (C != Bn) return nullptr;
        switch (C)
        {
            case 2: return pickAct<2, 2>(ly);
            case 3: return pickAct<3, 3>(ly);
            case 4: return pickAct<4, 4>(ly);
            case 6: return pickAct<6, 6>(ly);
            case 8: return pickAct<8, 8>(ly);
            case 12: return pickAct<12, 12>(ly);
            case 16: return pickAct<16, 16>(ly);
            default: return nullptr;
        }
    }

private:
    std::vector<Array> arrays_;
    std::vector<float> bufA_, bufB_, z_, head_, headOut_, prev_;
    float headScale_ = 1.0f;
    int ringLen_ = 2, pos_ = 0;
};

// A loaded .nam file ready to run: the chosen WaveNet, its loudness trim and sample-rate info.
struct NamModel
{
    WaveNet net;
    float outGain = 1.0f;          // normalises the capture to about -18 dB loudness
    double sampleRate = 48000.0;
    std::string error;
};

// Parse a .nam file's text. hq picks the largest submodel of a slimmable file, else the smallest.
inline std::unique_ptr<NamModel> loadNam(const std::vector<uint8_t>& bytes, bool hq)
{
    auto m = std::make_unique<NamModel>();
    Json root;
    JsonParser jp((const char*)bytes.data(), (const char*)bytes.data() + bytes.size());
    if (!jp.parse(root) || root.type != Json::Obj) { m->error = "not JSON"; return m; }
    const Json* node = &root;
    const Json* a = node->get("architecture");
    if (a && a->type == Json::Str && a->str == "SlimmableContainer")
    {
        const Json* cfg = node->get("config");
        const Json* subs = cfg ? cfg->get("submodels") : nullptr;
        if (!subs || subs->type != Json::Arr || subs->arr.empty()) { m->error = "empty container"; return m; }
        const Json& pick = hq ? subs->arr.back() : subs->arr.front();
        node = pick.get("model");
        if (!node) { m->error = "bad container"; return m; }
        a = node->get("architecture");
    }
    if (!a || a->type != Json::Str || a->str != "WaveNet") { m->error = "unsupported"; return m; }
    const Json* cfg = node->get("config");
    const Json* w = node->get("weights");
    if (!cfg || !w || w->type != Json::Arr) { m->error = "no weights"; return m; }
    std::vector<float> weights = w->fnums;
    if (weights.empty()) for (const Json& v : w->arr) weights.push_back((float)v.num);
    if (!m->net.build(*cfg, weights, m->error)) return m;
    m->sampleRate = node->n("sample_rate", root.n("sample_rate", 48000.0));
    double loud = -18.0;
    if (const Json* md = node->get("metadata")) loud = md->n("loudness", -18.0);
    else if (const Json* md2 = root.get("metadata")) loud = md2->n("loudness", -18.0);
    m->outGain = (float)std::pow(10.0, (-18.0 - loud) / 20.0);
    // Prewarm: settle the network on silence so it starts without a thump.
    const int warm = m->net.receptiveField() + 64;
    for (int i = 0; i < warm; ++i) m->net.process(0.0f);
    m->error.clear();
    return m;
}

} // namespace eras
