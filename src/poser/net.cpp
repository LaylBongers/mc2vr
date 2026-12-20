// EgoPoser forward pass, fp32, AVX2 + FMA — see net.hpp.

#include "poser/net.hpp"

#include <immintrin.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mc2vr::poser {

namespace {

const Tensor *find(const std::vector<Tensor> &ts, const std::string &name)
{
    for (const Tensor &t : ts)
        if (t.name == name) return &t;
    return nullptr;
}

bool pack(const std::vector<Tensor> &ts, const std::string &wname, const std::string &bname, int n, int k,
          Net::Linear &L, std::string *err)
{
    const Tensor *w = find(ts, wname), *b = find(ts, bname);
    if (!w || !b || w->shape != std::vector<uint32_t>{(uint32_t)n, (uint32_t)k} ||
        b->shape != std::vector<uint32_t>{(uint32_t)n}) {
        if (err) *err = "missing or misshaped " + wname;
        return false;
    }
    const int np = (n + 15) / 16;
    L.n = n, L.k = k;
    L.panel.assign((size_t)np * k * 16, 0.0f);
    for (int o = 0; o < n; o++)
        for (int i = 0; i < k; i++) L.panel[((size_t)(o / 16) * k + i) * 16 + o % 16] = w->data[(size_t)o * k + i];
    L.bias.assign((size_t)np * 16, 0.0f);
    std::copy(b->data.begin(), b->data.end(), L.bias.begin());
    return true;
}

bool vec(const std::vector<Tensor> &ts, const std::string &name, std::vector<float> &out, std::string *err)
{
    const Tensor *t = find(ts, name);
    if (!t || t->shape != std::vector<uint32_t>{(uint32_t)kWidth}) {
        if (err) *err = "missing or misshaped " + name;
        return false;
    }
    out = t->data;
    return true;
}

inline void store16(float *y, __m256 a0, __m256 a1, int ncols)
{
    if (ncols == 16) {
        _mm256_storeu_ps(y, a0);
        _mm256_storeu_ps(y + 8, a1);
        return;
    }
    alignas(32) float t[16];
    _mm256_store_ps(t, a0);
    _mm256_store_ps(t + 8, a1);
    memcpy(y, t, sizeof(float) * ncols);
}

// MR rows x 16 columns: Y = X W^T + b over one panel.
template <int MR, bool Relu>
inline void tile(const float *X, int ldx, const float *P, int K, const float *bias, float *Y, int ldy, int ncols)
{
    __m256 a0[MR], a1[MR];
    const __m256 b0 = _mm256_loadu_ps(bias), b1 = _mm256_loadu_ps(bias + 8);
    for (int r = 0; r < MR; r++) a0[r] = b0, a1[r] = b1;
    for (int k = 0; k < K; k++) {
        const __m256 w0 = _mm256_loadu_ps(P + k * 16), w1 = _mm256_loadu_ps(P + k * 16 + 8);
        for (int r = 0; r < MR; r++) {
            const __m256 x = _mm256_broadcast_ss(X + r * ldx + k);
            a0[r] = _mm256_fmadd_ps(x, w0, a0[r]);
            a1[r] = _mm256_fmadd_ps(x, w1, a1[r]);
        }
    }
    for (int r = 0; r < MR; r++) {
        if (Relu) {
            a0[r] = _mm256_max_ps(a0[r], _mm256_setzero_ps());
            a1[r] = _mm256_max_ps(a1[r], _mm256_setzero_ps());
        }
        store16(Y + r * ldy, a0[r], a1[r], ncols);
    }
}

// One row (a single token): four independent accumulator pairs over k, so the
// FMA latency doesn't serialise the dot products.
template <bool Relu>
inline void tile1(const float *X, const float *P, int K, const float *bias, float *Y, int ncols)
{
    __m256 a[4][2];
    for (auto &p : a) p[0] = p[1] = _mm256_setzero_ps();
    int k = 0;
    for (; k + 4 <= K; k += 4) {
        for (int u = 0; u < 4; u++) {
            const __m256 x = _mm256_broadcast_ss(X + k + u);
            a[u][0] = _mm256_fmadd_ps(x, _mm256_loadu_ps(P + (k + u) * 16), a[u][0]);
            a[u][1] = _mm256_fmadd_ps(x, _mm256_loadu_ps(P + (k + u) * 16 + 8), a[u][1]);
        }
    }
    for (; k < K; k++) {
        const __m256 x = _mm256_broadcast_ss(X + k);
        a[0][0] = _mm256_fmadd_ps(x, _mm256_loadu_ps(P + k * 16), a[0][0]);
        a[0][1] = _mm256_fmadd_ps(x, _mm256_loadu_ps(P + k * 16 + 8), a[0][1]);
    }
    __m256 s0 = _mm256_add_ps(_mm256_add_ps(a[0][0], a[1][0]), _mm256_add_ps(a[2][0], a[3][0]));
    __m256 s1 = _mm256_add_ps(_mm256_add_ps(a[0][1], a[1][1]), _mm256_add_ps(a[2][1], a[3][1]));
    s0 = _mm256_add_ps(s0, _mm256_loadu_ps(bias));
    s1 = _mm256_add_ps(s1, _mm256_loadu_ps(bias + 8));
    if (Relu) {
        s0 = _mm256_max_ps(s0, _mm256_setzero_ps());
        s1 = _mm256_max_ps(s1, _mm256_setzero_ps());
    }
    store16(Y, s0, s1, ncols);
}

// Y[r][16p + c] = (X[r] . W[16p + c]) + b for rows r < M and panels [p0, p1).
template <bool Relu = false>
void gemm(const float *X, int ldx, int M, const Net::Linear &L, int p0, int p1, float *Y, int ldy)
{
    for (int p = p0; p < p1; p++) {
        const float *P = L.panel.data() + (size_t)p * L.k * 16;
        const float *b = L.bias.data() + p * 16;
        const int ncols = std::min(16, L.n - p * 16);
        if (M == 1) {
            tile1<Relu>(X, P, L.k, b, Y + p * 16, ncols);
            continue;
        }
        int r = 0;
        for (; r + 5 <= M; r += 5) tile<5, Relu>(X + r * ldx, ldx, P, L.k, b, Y + r * ldy + p * 16, ldy, ncols);
        for (; r < M; r++) tile<1, Relu>(X + r * ldx, ldx, P, L.k, b, Y + r * ldy + p * 16, ldy, ncols);
    }
}

template <bool Relu = false> void gemm(const float *X, int ldx, int M, const Net::Linear &L, float *Y, int ldy)
{
    gemm<Relu>(X, ldx, M, L, 0, (L.n + 15) / 16, Y, ldy);
}

inline float dot32(const float *a, const float *b)
{
    __m256 s = _mm256_mul_ps(_mm256_loadu_ps(a), _mm256_loadu_ps(b));
    s = _mm256_fmadd_ps(_mm256_loadu_ps(a + 8), _mm256_loadu_ps(b + 8), s);
    s = _mm256_fmadd_ps(_mm256_loadu_ps(a + 16), _mm256_loadu_ps(b + 16), s);
    s = _mm256_fmadd_ps(_mm256_loadu_ps(a + 24), _mm256_loadu_ps(b + 24), s);
    __m128 h = _mm_add_ps(_mm256_castps256_ps128(s), _mm256_extractf128_ps(s, 1));
    h = _mm_add_ps(h, _mm_movehl_ps(h, h));
    h = _mm_add_ss(h, _mm_shuffle_ps(h, h, 1));
    return _mm_cvtss_f32(h);
}

// Self-attention for queries [q0, q0 + nq) against all 40 keys/values.
// qkv rows: [q | k | v], 768 wide. out: [nq][256].
void attention(const float *qkv, int q0, int nq, float *out)
{
    constexpr int kHeadDim = kWidth / kHeads;
    const float scale = 1.0f / std::sqrt((float)kHeadDim);
    for (int t = 0; t < nq; t++) {
        for (int h = 0; h < kHeads; h++) {
            const float *q = qkv + (size_t)(q0 + t) * 768 + h * kHeadDim;
            float s[kTokens];
            float mx = -INFINITY;
            for (int j = 0; j < kTokens; j++) {
                s[j] = dot32(q, qkv + (size_t)j * 768 + kWidth + h * kHeadDim) * scale;
                mx = std::max(mx, s[j]);
            }
            float sum = 0;
            for (int j = 0; j < kTokens; j++) sum += (s[j] = std::exp(s[j] - mx));
            const float inv = 1.0f / sum;
            __m256 o[4] = {_mm256_setzero_ps(), _mm256_setzero_ps(), _mm256_setzero_ps(), _mm256_setzero_ps()};
            for (int j = 0; j < kTokens; j++) {
                const float *v = qkv + (size_t)j * 768 + 2 * kWidth + h * kHeadDim;
                const __m256 p = _mm256_set1_ps(s[j] * inv);
                for (int c = 0; c < 4; c++) o[c] = _mm256_fmadd_ps(p, _mm256_loadu_ps(v + 8 * c), o[c]);
            }
            for (int c = 0; c < 4; c++) _mm256_storeu_ps(out + (size_t)t * kWidth + h * kHeadDim + 8 * c, o[c]);
        }
    }
}

// x = LayerNorm(x + r), eps 1e-5 (torch's), statistics in double.
void add_norm(float *x, const float *r, const std::vector<float> &w, const std::vector<float> &b)
{
    double mean = 0;
    for (int i = 0; i < kWidth; i++) mean += (x[i] += r[i]);
    mean /= kWidth;
    double var = 0;
    for (int i = 0; i < kWidth; i++) var += (x[i] - mean) * (x[i] - mean);
    var /= kWidth;
    const double inv = 1.0 / std::sqrt(var + 1e-5);
    for (int i = 0; i < kWidth; i++) x[i] = (float)((x[i] - mean) * inv) * w[i] + b[i];
}

} // namespace

bool Net::load(const std::vector<Tensor> &ts, std::string *err)
{
    if (!pack(ts, "linear_embedding.weight", "linear_embedding.bias", kWidth, kFeatures, embed_, err)) return false;
    for (int l = 0; l < 3; l++) {
        const std::string p = "transformer_encoder.layers." + std::to_string(l) + ".";
        Layer &L = layer_[l];
        if (!pack(ts, p + "self_attn.in_proj_weight", p + "self_attn.in_proj_bias", 3 * kWidth, kWidth, L.in_proj,
                  err) ||
            !pack(ts, p + "self_attn.out_proj.weight", p + "self_attn.out_proj.bias", kWidth, kWidth, L.out_proj,
                  err) ||
            !pack(ts, p + "linear1.weight", p + "linear1.bias", kFfn, kWidth, L.ff1, err) ||
            !pack(ts, p + "linear2.weight", p + "linear2.bias", kWidth, kFfn, L.ff2, err) ||
            !vec(ts, p + "norm1.weight", L.ln1_w, err) || !vec(ts, p + "norm1.bias", L.ln1_b, err) ||
            !vec(ts, p + "norm2.weight", L.ln2_w, err) || !vec(ts, p + "norm2.bias", L.ln2_b, err))
            return false;
    }
    if (!pack(ts, "global_orientation_decoder.0.weight", "global_orientation_decoder.0.bias", kWidth, kWidth, root1_,
              err) ||
        !pack(ts, "global_orientation_decoder.2.weight", "global_orientation_decoder.2.bias", 6, kWidth, root2_, err) ||
        !pack(ts, "joint_rotation_decoder.0.weight", "joint_rotation_decoder.0.bias", kWidth, kWidth, pose1_, err) ||
        !pack(ts, "joint_rotation_decoder.2.weight", "joint_rotation_decoder.2.bias", 126, kWidth, pose2_, err))
        return false;
    x_.assign(kTokens * kWidth, 0);
    slow_.assign(kTokens * kFeatures, 0);
    fast_.assign(kTokens * kFeatures, 0);
    qkv_.assign(kTokens * 3 * kWidth, 0);
    att_.assign(kTokens * kWidth, 0);
    tmp_.assign(kTokens * kWidth, 0);
    hid_.assign(kTokens * kFfn, 0);
    return true;
}

void Net::forward(const float *feat, float root[6], float pose[126])
{
    // SlowFast: fast = frames 40..79, slow = frames 0, 2, ..., 78; one shared
    // embedding, added (as AvatarNet.forward does it: E(fast) + E(slow)).
    for (int i = 0; i < kTokens; i++) {
        memcpy(&fast_[i * kFeatures], feat + (kTokens + i) * kFeatures, sizeof(float) * kFeatures);
        memcpy(&slow_[i * kFeatures], feat + (2 * i) * kFeatures, sizeof(float) * kFeatures);
    }
    gemm(fast_.data(), kFeatures, kTokens, embed_, x_.data(), kWidth);
    gemm(slow_.data(), kFeatures, kTokens, embed_, tmp_.data(), kWidth);
    for (int i = 0; i < kTokens * kWidth; i++) x_[i] += tmp_[i];

    for (int l = 0; l < 3; l++) {
        const Layer &L = layer_[l];
        const bool last = l == 2;
        const int q0 = last ? kTokens - 1 : 0, nq = last ? 1 : kTokens;
        if (!last) {
            gemm(x_.data(), kWidth, kTokens, L.in_proj, qkv_.data(), 3 * kWidth);
        } else {
            // keys and values of every token (panels 16..47), the newest token's query (panels 0..15)
            gemm(x_.data(), kWidth, kTokens, L.in_proj, kWidth / 16, 3 * kWidth / 16, qkv_.data(), 3 * kWidth);
            gemm(x_.data() + q0 * kWidth, kWidth, 1, L.in_proj, 0, kWidth / 16, qkv_.data() + q0 * 3 * kWidth,
                 3 * kWidth);
        }
        attention(qkv_.data(), q0, nq, att_.data());
        float *xr = x_.data() + q0 * kWidth;
        gemm(att_.data(), kWidth, nq, L.out_proj, tmp_.data(), kWidth);
        for (int t = 0; t < nq; t++) add_norm(xr + t * kWidth, tmp_.data() + t * kWidth, L.ln1_w, L.ln1_b);
        gemm<true>(xr, kWidth, nq, L.ff1, hid_.data(), kFfn);
        gemm(hid_.data(), kFfn, nq, L.ff2, tmp_.data(), kWidth);
        for (int t = 0; t < nq; t++) add_norm(xr + t * kWidth, tmp_.data() + t * kWidth, L.ln2_w, L.ln2_b);
    }

    const float *h = x_.data() + (kTokens - 1) * kWidth;
    gemm<true>(h, kWidth, 1, root1_, hid_.data(), kWidth);
    gemm(hid_.data(), kWidth, 1, root2_, root, 6);
    gemm<true>(h, kWidth, 1, pose1_, hid_.data(), kWidth);
    gemm(hid_.data(), kWidth, 1, pose2_, pose, 126);
}

} // namespace mc2vr::poser
