// Complete Compressor engine — per-sample building blocks (plain C++, no JUCE)
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(_MSC_VER) && ! defined(__clang__)
 #include <xmmintrin.h>
#endif
#include <vector>

namespace cc
{
inline constexpr double kPi = 3.14159265358979323846;

//==============================================================================
/** Dot product in explicit SIMD: NEON on Apple Silicon and SSE on Intel through the compilers' vector
    types (clang, gcc), SSE intrinsics with MSVC. Four 4-wide partial sums keep the adder busy. Every
    filter runs through this, so it decides most of the CPU. */
#if defined(__GNUC__) || defined(__clang__)
typedef float Vec4 __attribute__ ((vector_size (16)));
inline Vec4 load4 (const float* p) noexcept { Vec4 v; std::memcpy (&v, p, sizeof (v)); return v; }
inline float dot (const float* a, const float* b, int n) noexcept
{
    if (n == 8)   // the half-band phases: no loop, no tail
    {
        const Vec4 s = load4 (a) * load4 (b) + load4 (a + 4) * load4 (b + 4);
        return (s[0] + s[1]) + (s[2] + s[3]);
    }
    if (n == 16)
    {
        const Vec4 s = (load4 (a) * load4 (b) + load4 (a + 4) * load4 (b + 4))
                     + (load4 (a + 8) * load4 (b + 8) + load4 (a + 12) * load4 (b + 12));
        return (s[0] + s[1]) + (s[2] + s[3]);
    }
    Vec4 s0 = {}, s1 = {}, s2 = {}, s3 = {};
    int i = 0;
    for (; i + 16 <= n; i += 16)
    {
        s0 += load4 (a + i) * load4 (b + i);
        s1 += load4 (a + i + 4) * load4 (b + i + 4);
        s2 += load4 (a + i + 8) * load4 (b + i + 8);
        s3 += load4 (a + i + 12) * load4 (b + i + 12);
    }
    for (; i + 4 <= n; i += 4) s0 += load4 (a + i) * load4 (b + i);
    const Vec4 s = (s0 + s1) + (s2 + s3);
    float r = (s[0] + s[1]) + (s[2] + s[3]);
    for (; i < n; ++i) r += a[i] * b[i];
    return r;
}
#elif defined(_MSC_VER)
inline float dot (const float* a, const float* b, int n) noexcept
{
    __m128 s0 = _mm_setzero_ps(), s1 = _mm_setzero_ps(), s2 = _mm_setzero_ps(), s3 = _mm_setzero_ps();
    int i = 0;
    for (; i + 16 <= n; i += 16)
    {
        s0 = _mm_add_ps (s0, _mm_mul_ps (_mm_loadu_ps (a + i), _mm_loadu_ps (b + i)));
        s1 = _mm_add_ps (s1, _mm_mul_ps (_mm_loadu_ps (a + i + 4), _mm_loadu_ps (b + i + 4)));
        s2 = _mm_add_ps (s2, _mm_mul_ps (_mm_loadu_ps (a + i + 8), _mm_loadu_ps (b + i + 8)));
        s3 = _mm_add_ps (s3, _mm_mul_ps (_mm_loadu_ps (a + i + 12), _mm_loadu_ps (b + i + 12)));
    }
    for (; i + 4 <= n; i += 4) s0 = _mm_add_ps (s0, _mm_mul_ps (_mm_loadu_ps (a + i), _mm_loadu_ps (b + i)));
    alignas (16) float t[4];
    _mm_store_ps (t, _mm_add_ps (_mm_add_ps (s0, s1), _mm_add_ps (s2, s3)));
    float r = (t[0] + t[1]) + (t[2] + t[3]);
    for (; i < n; ++i) r += a[i] * b[i];
    return r;
}
#else
inline float dot (const float* a, const float* b, int n) noexcept
{
    float r = 0.0f;
    for (int i = 0; i < n; ++i) r += a[i] * b[i];
    return r;
}
#endif

/** n rounded up to a multiple of 8: filters pad their taps with zeros so dot() never runs a scalar tail. */
inline int padTo8 (int n) noexcept { return (n + 7) & ~7; }

inline float dbToGain (float db) noexcept { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g) noexcept { return 20.0f * std::log10 (std::max (g, 1.0e-12f)); }

//==============================================================================
/** Biquad, transposed direct form II with double state. */
class Biquad
{
public:
    struct Coeffs { double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0; };

    void set (const Coeffs& c) noexcept { k = c; }
    void reset() noexcept { z1 = z2 = 0.0; }
    float process (float xf) noexcept
    {
        const double x = xf;
        const double y = k.b0 * x + z1;
        z1 = k.b1 * x - k.a1 * y + z2;
        z2 = k.b2 * x - k.a2 * y;
        return (float) y;
    }
    double processD (double x) noexcept
    {
        const double y = k.b0 * x + z1;
        z1 = k.b1 * x - k.a1 * y + z2;
        z2 = k.b2 * x - k.a2 * y;
        return y;
    }

    // RBJ cookbook designs
    static Coeffs lowPass (double fc, double fs, double q = 0.7071067811865476) noexcept
    {
        const double w0 = 2.0 * kPi * std::min (fc, 0.49 * fs) / fs, cw = std::cos (w0), al = std::sin (w0) / (2.0 * q), a0 = 1.0 + al;
        return { (1.0 - cw) / 2.0 / a0, (1.0 - cw) / a0, (1.0 - cw) / 2.0 / a0, -2.0 * cw / a0, (1.0 - al) / a0 };
    }
    static Coeffs highPass (double fc, double fs, double q = 0.7071067811865476) noexcept
    {
        const double w0 = 2.0 * kPi * std::min (fc, 0.49 * fs) / fs, cw = std::cos (w0), al = std::sin (w0) / (2.0 * q), a0 = 1.0 + al;
        return { (1.0 + cw) / 2.0 / a0, -(1.0 + cw) / a0, (1.0 + cw) / 2.0 / a0, -2.0 * cw / a0, (1.0 - al) / a0 };
    }
    /** High shelf (RBJ, shelf slope S = 1). */
    static Coeffs highShelf (double fc, double fs, double gainDb) noexcept
    {
        const double A = std::pow (10.0, gainDb / 40.0), w0 = 2.0 * kPi * std::min (fc, 0.49 * fs) / fs;
        const double cw = std::cos (w0), al = std::sin (w0) / 2.0 * std::sqrt (2.0), sa = 2.0 * std::sqrt (A) * al;
        const double a0 = (A + 1.0) - (A - 1.0) * cw + sa;
        return { A * ((A + 1.0) + (A - 1.0) * cw + sa) / a0, -2.0 * A * ((A - 1.0) + (A + 1.0) * cw) / a0,
                 A * ((A + 1.0) + (A - 1.0) * cw - sa) / a0, 2.0 * ((A - 1.0) - (A + 1.0) * cw) / a0,
                 ((A + 1.0) - (A - 1.0) * cw - sa) / a0 };
    }
    /** ITU-R BS.1770 K-weighting, stage 1 (high shelf) and stage 2 (high-pass), at any rate. */
    static Coeffs kShelf (double fs) noexcept
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (kPi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        return { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
    static Coeffs kHighPass (double fs) noexcept
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773, K = std::tan (kPi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        return { 1.0 / a0 * 1.0, -2.0 / a0 * 1.0, 1.0 / a0 * 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }

private:
    Coeffs k;
    double z1 = 0.0, z2 = 0.0;
};

/** First-order sections (bilinear). */
class OnePole
{
public:
    void setLowPass (double fc, double fs) noexcept
    {
        const double K = std::tan (kPi * std::min (fc, 0.49 * fs) / fs);
        b0 = K / (1.0 + K); b1 = b0; a1 = (K - 1.0) / (K + 1.0);
    }
    void setHighPass (double fc, double fs) noexcept
    {
        const double K = std::tan (kPi * std::min (fc, 0.49 * fs) / fs);
        b0 = 1.0 / (1.0 + K); b1 = -b0; a1 = (K - 1.0) / (K + 1.0);
    }
    /** First-order high shelf: unity at DC, `gainDb` well above fc. */
    void setHighShelf (double fc, double fs, double gainDb) noexcept
    {
        const double G = std::pow (10.0, gainDb / 20.0), K = std::tan (kPi * std::min (fc, 0.49 * fs) / fs);
        // H(s) = (s*G + wc) / (s + wc), bilinear
        const double a0 = K + 1.0;
        b0 = (K + G) / a0; b1 = (K - G) / a0; a1 = (K - 1.0) / a0;
    }
    void reset() noexcept { z = 0.0; }
    float process (float xf) noexcept
    {
        const double x = xf, y = b0 * x + z;
        z = b1 * x - a1 * y;
        return (float) y;
    }
    double processD (double x) noexcept
    {
        const double y = b0 * x + z;
        z = b1 * x - a1 * y;
        return y;
    }
    /** Scales the filter's memory, as if all the input it has seen had been scaled by r. */
    void scaleState (double r) noexcept { z *= r; }

private:
    double b0 = 1.0, b1 = 0.0, a1 = 0.0, z = 0.0;
};

//==============================================================================
/** The sidechain high-pass every model shares: 12 dB/oct Butterworth, as a trapezoidal state-variable filter
    (its state stays continuous when the cutoff moves). The cutoff glides in log-frequency and switching it in
    or out crossfades (it starts from rest when switched in), so moving or switching it never makes the
    detector jump.
    process() runs at the filter's own rate (a model's sidechain rate); step() once per model sample. */
class ScHighPass
{
public:
    /** fsFilter: the rate process() runs at; stepsPerSecond: how often step() is called. */
    void prepare (double fsFilter, double stepsPerSecond) noexcept
    {
        fs = fsFilter;
        glideK = 1.0 - std::exp (-1.0 / (stepsPerSecond * 0.02));   // cutoff: 20 ms
        fadeStep = 1.0 / std::max (1.0, stepsPerSecond * 0.02);      // in/out: 20 ms
        logFc = logTarget;
        updateCoefficients();
    }
    void reset() noexcept
    {
        ic1 = ic2 = 0.0;
        logFc = logTarget;
        amount = on ? 1.0 : 0.0;
        updateCoefficients();
    }
    /** 0 = out. */
    void setCutoff (double hz) noexcept
    {
        if (! isActive() && hz > 0.0) ic1 = ic2 = 0.0;   // nothing remembered from before it was out
        on = hz > 0.0;
        if (on) logTarget = std::log (std::clamp (hz, 5.0, 0.45 * fs));
    }
    bool isActive() const noexcept { return on || amount > 0.0; }
    void step() noexcept
    {
        const double target = on ? 1.0 : 0.0;
        if (amount != target)
            amount = amount < target ? std::min (target, amount + fadeStep) : std::max (target, amount - fadeStep);
        if (std::abs (logTarget - logFc) > 1.0e-5)
        {
            logFc += glideK * (logTarget - logFc);
            updateCoefficients();
        }
    }
    double process (double x) noexcept
    {
        const double v3 = x - ic2;
        const double v1 = a1 * ic1 + a2 * v3;
        const double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0 * v1 - ic1;
        ic2 = 2.0 * v2 - ic2;
        const double hp = x - kSqrt2 * v1 - v2;
        return x + amount * (hp - x);
    }

private:
    static constexpr double kSqrt2 = 1.4142135623730951;   // 1/Q for Butterworth
    void updateCoefficients() noexcept
    {
        const double g = std::tan (kPi * std::min (std::exp (logFc), 0.45 * fs) / fs);
        a1 = 1.0 / (1.0 + g * (g + kSqrt2));
        a2 = g * a1;
        a3 = g * a2;
    }
    double fs = 48000.0, glideK = 0.001, fadeStep = 0.001;
    double logTarget = std::log (100.0), logFc = std::log (100.0), amount = 0.0;
    bool on = false;
    double a1 = 1.0, a2 = 0.0, a3 = 0.0, ic1 = 0.0, ic2 = 0.0;
};

//==============================================================================
/** Direct-form FIR with its history kept twice, so the dot product never wraps. */
class Fir
{
public:
    void setTaps (const std::vector<float>& taps)
    {
        h = taps;
        h.resize ((size_t) padTo8 ((int) std::max<size_t> (1, h.size())), 0.0f);   // trailing zeros: same filter
        hist.assign (2 * h.size(), 0.0f);
        pos = 0;
    }
    /** New coefficients of the same length, keeping the history (a voice change mid-play). */
    void updateTaps (const std::vector<float>& taps)
    {
        if (padTo8 ((int) std::max<size_t> (1, taps.size())) != (int) h.size()) { setTaps (taps); return; }
        std::copy (taps.begin(), taps.end(), h.begin());
    }
    void reset() { std::fill (hist.begin(), hist.end(), 0.0f); pos = 0; }
    float process (float x) noexcept
    {
        const size_t n = h.size();
        if (n == 0) return x;
        pos = (pos == 0 ? n : pos) - 1;
        hist[pos] = hist[pos + n] = x;
        return dot (h.data(), hist.data() + pos, (int) n);
    }
    size_t size() const noexcept { return h.size(); }

private:
    std::vector<float> h, hist;
    size_t pos = 0;
};

/** A linear-phase FIR of 2 * delay + 1 taps whose magnitude follows mag(f) (f in Hz), at rate fs:
    frequency sampling, then a Kaiser window. Used for the transformers' high-frequency roll-off, so a
    model's tone matches the hardware without any phase shift against the dry signal. */
template <typename MagFn>
std::vector<float> linearPhaseFir (MagFn&& mag, int delay, double fs, double beta = 7.0)
{
    const int n = 2 * delay + 1, grid = 4096;
    std::vector<double> amp ((size_t) grid + 1);
    for (int k = 0; k <= grid; ++k) amp[(size_t) k] = mag (0.5 * fs * k / grid);
    auto bessel0 = [] (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 30; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
        return sum;
    };
    std::vector<float> h ((size_t) n);
    double dc = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i - delay;
        double v = amp[0];
        for (int k = 1; k < grid; ++k) v += 2.0 * amp[(size_t) k] * std::cos (kPi * k * t / grid);
        v += amp[(size_t) grid] * std::cos (kPi * t);
        v /= 2.0 * grid;
        const double r = delay > 0 ? t / delay : 0.0;
        v *= bessel0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / bessel0 (beta);
        h[(size_t) i] = (float) v;
        dc += v;
    }
    // exact unity at DC
    if (std::abs (dc) > 1.0e-9) for (auto& v : h) v = (float) (v / dc * amp[0]);
    return h;
}

//==============================================================================
/** Integer delay line with fixed capacity. */
class Delay
{
public:
    /** Allocates only when the line grows past anything it has held (so a later change on the audio thread
        to a length it has had before allocates nothing). */
    void setLength (int samples)
    {
        len = std::max (0, samples);
        ring = (size_t) len + 1;
        if (buf.size() < ring) buf.assign (ring, 0.0f);
        reset();
    }
    void reset() { std::fill (buf.begin(), buf.begin() + (std::ptrdiff_t) std::min (ring, buf.size()), 0.0f); pos = 0; }
    /** Every stored sample set to v (a delayed control value that starts where it is). */
    void fill (float v) { std::fill (buf.begin(), buf.begin() + (std::ptrdiff_t) std::min (ring, buf.size()), v); pos = 0; }
    float process (float x) noexcept
    {
        if (len == 0) return x;
        buf[pos] = x;
        pos = pos + 1 == ring ? 0 : pos + 1;
        return buf[pos];
    }
    int length() const noexcept { return len; }
    void process (float* io, int n) noexcept
    {
        if (len == 0) return;
        for (int i = 0; i < n; ++i) io[i] = process (io[i]);
    }

private:
    std::vector<float> buf;
    size_t pos = 0, ring = 1;
    int len = 0;
};

//==============================================================================
/** Linear ramp towards a target over a fixed time (parameter smoothing, bypass and fades). */
class Ramp
{
public:
    void prepare (double fs, double seconds) noexcept { steps = std::max (1, (int) std::lround (fs * seconds)); }
    void setImmediate (float v) noexcept { cur = target = v; left = 0; }
    void setTarget (float v) noexcept
    {
        if (v == target) return;
        target = v;
        left = steps;
        inc = (target - cur) / (float) steps;
    }
    float next() noexcept
    {
        if (left > 0) { cur += inc; if (--left == 0) cur = target; }
        return cur;
    }
    float current() const noexcept { return cur; }
    float getTarget() const noexcept { return target; }
    bool isRamping() const noexcept { return left > 0; }

private:
    float cur = 0.0f, target = 0.0f, inc = 0.0f;
    int steps = 1, left = 0;
};

//==============================================================================
/** x2 interpolation stage: zero-stuff then 2 * FIR. Polyphase. */
class UpStage
{
public:
    void setTaps (const double* taps, int numTaps)
    {
        // each phase keeps only the span of its non-zero taps (a half-band's odd phase is its centre tap
        // alone), padded with zeros to a multiple of 8
        int lo = 1 << 30, hi = 0;
        std::vector<float> c[2];
        for (int q = 0; q < 2; ++q)
        {
            for (int i = q; i < numTaps; i += 2) c[q].push_back ((float) (2.0 * taps[i]));
            int a = 0, b = (int) c[q].size();
            while (a < b && std::fpclassify (c[q][(size_t) a]) == FP_ZERO) ++a;
            while (b > a && std::fpclassify (c[q][(size_t) b - 1]) == FP_ZERO) --b;
            off[q] = a;
            ph[q].assign (c[q].begin() + a, c[q].begin() + b);
            if (ph[q].empty()) ph[q].push_back (0.0f);
            single[q] = ph[q].size() == 1;
            if (! single[q]) ph[q].resize ((size_t) padTo8 ((int) ph[q].size()), 0.0f);
            lo = std::min (lo, off[q]);
            hi = std::max (hi, off[q] + (int) ph[q].size());
        }
        (void) lo;
        cap = std::max (1, hi);
        hist.assign (2 * (size_t) cap, 0.0f);
        pos = 0;
    }
    void reset() { std::fill (hist.begin(), hist.end(), 0.0f); pos = 0; }

    /** One input sample in, two output samples out. */
    void process (float x, float* out2) noexcept
    {
        pos = (pos == 0 ? (size_t) cap : pos) - 1;
        hist[pos] = hist[pos + (size_t) cap] = x;
        const float* s = hist.data() + pos;
        for (int q = 0; q < 2; ++q)
            out2[q] = single[q] ? ph[q][0] * s[off[q]] : dot (ph[q].data(), s + off[q], (int) ph[q].size());
    }

private:
    std::vector<float> ph[2], hist;
    size_t pos = 0;
    int off[2] = {}, cap = 1;
    bool single[2] = { false, false };
};

/** /2 decimation stage: FIR then keep even samples, polyphase. Each phase keeps only the span of its
    non-zero taps (a half-band's odd phase is its centre tap alone). */
class DownStage
{
public:
    void setTaps (const double* taps, int numTaps)
    {
        for (int q = 0; q < 2; ++q)
        {
            std::vector<float> c;
            for (int i = q; i < numTaps; i += 2) c.push_back ((float) taps[i]);
            int a = 0, b = (int) c.size();
            while (a < b && std::fpclassify (c[(size_t) a]) == FP_ZERO) ++a;
            while (b > a && std::fpclassify (c[(size_t) b - 1]) == FP_ZERO) --b;
            off[q] = a;
            ph[q].assign (c.begin() + a, c.begin() + b);
            if (ph[q].empty()) ph[q].push_back (0.0f);
            if (ph[q].size() > 1) ph[q].resize ((size_t) padTo8 ((int) ph[q].size()), 0.0f);
            len[q] = (int) ph[q].size();
            cap[q] = std::max (1, off[q] + len[q]);
            hist[q].assign (2 * (size_t) cap[q], 0.0f);
            pos[q] = 0;
        }
    }
    void reset() { for (int q = 0; q < 2; ++q) { std::fill (hist[q].begin(), hist[q].end(), 0.0f); pos[q] = 0; } }

    /** Two input samples in (the even one first), one output sample out. */
    float process (float even, float odd) noexcept
    {
        push (0, even);
        auto branch = [this] (int q)
        {
            const float* h = hist[q].data() + pos[q] + off[q];
            return len[q] == 1 ? ph[q][0] * h[0] : dot (ph[q].data(), h, len[q]);
        };
        const float y = branch (0) + branch (1);
        push (1, odd);
        return y;
    }

private:
    void push (int q, float x) noexcept
    {
        pos[q] = (pos[q] == 0 ? (size_t) cap[q] : pos[q]) - 1;
        hist[q][pos[q]] = hist[q][pos[q] + (size_t) cap[q]] = x;
    }
    std::vector<float> ph[2], hist[2];
    size_t pos[2] = {};
    int off[2] = {}, len[2] = {}, cap[2] = { 1, 1 };
};

//==============================================================================
// Block filters: a linear buffer holds the history followed by the block, and each tap is applied to the
// whole block at once (an axpy the compiler vectorises), so short filters cost one multiply-add per tap
// per sample with no per-sample call or horizontal sum. Same responses as UpStage / DownStage / Fir.

/** y[i] = sum_j c[j] * x[i - off - j] over a block (x points at the block, its history before it).
    Taps are taken four at a time, so the output is read and written once per four taps. */
inline void blockFir (const float* c, int len, int off, const float* xAtBlock, int n, float* y) noexcept
{
    const float* x0 = xAtBlock - off;
    int j = 0;
    if (len >= 4)
    {
        const float c0 = c[0], c1 = c[1], c2 = c[2], c3 = c[3];
        for (int i = 0; i < n; ++i) y[i] = c0 * x0[i] + c1 * x0[i - 1] + c2 * x0[i - 2] + c3 * x0[i - 3];
        j = 4;
    }
    else
    {
        const float c0 = c[0];
        for (int i = 0; i < n; ++i) y[i] = c0 * x0[i];
        j = 1;
    }
    for (; j + 4 <= len; j += 4)
    {
        const float c0 = c[j], c1 = c[j + 1], c2 = c[j + 2], c3 = c[j + 3];
        const float* x = x0 - j;
        for (int i = 0; i < n; ++i) y[i] += c0 * x[i] + c1 * x[i - 1] + c2 * x[i - 2] + c3 * x[i - 3];
    }
    for (; j < len; ++j)
    {
        const float cj = c[j];
        const float* x = x0 - j;
        for (int i = 0; i < n; ++i) y[i] += cj * x[i];
    }
}

/** x2 interpolation by a half-band (or any) FIR, a block at a time. */
class BlockUp
{
public:
    void setTaps (const double* taps, int numTaps, int maxBlock)
    {
        hlen = 1;
        for (int q = 0; q < 2; ++q)
        {
            std::vector<float> c;
            for (int i = q; i < numTaps; i += 2) c.push_back ((float) (2.0 * taps[i]));
            int a = 0, b = (int) c.size();
            while (a < b && std::fpclassify (c[(size_t) a]) == FP_ZERO) ++a;
            while (b > a && std::fpclassify (c[(size_t) b - 1]) == FP_ZERO) --b;
            off[q] = a;
            ph[q].assign (c.begin() + a, c.begin() + b);
            if (ph[q].empty()) ph[q].push_back (0.0f);
            hlen = std::max (hlen, off[q] + (int) ph[q].size());
        }
        buf.assign ((size_t) (hlen + maxBlock), 0.0f);
        tmp.assign ((size_t) maxBlock, 0.0f);
        tmp2.assign ((size_t) maxBlock, 0.0f);
    }
    void reset() { std::fill (buf.begin(), buf.end(), 0.0f); }

    /** n samples in, 2n out. */
    void process (const float* in, int n, float* out) noexcept
    {
        float* x = buf.data() + hlen;
        std::copy (in, in + n, x);
        blockFir (ph[0].data(), (int) ph[0].size(), off[0], x, n, tmp.data());
        blockFir (ph[1].data(), (int) ph[1].size(), off[1], x, n, tmp2.data());
        for (int i = 0; i < n; ++i) { out[2 * i] = tmp[(size_t) i]; out[2 * i + 1] = tmp2[(size_t) i]; }
        std::copy (buf.begin() + n, buf.begin() + n + hlen, buf.begin());
    }

private:
    std::vector<float> ph[2], buf, tmp, tmp2;
    int off[2] = {}, hlen = 1;
};

/** /2 decimation, a block at a time: 2n samples in, n out. */
class BlockDown
{
public:
    void setTaps (const double* taps, int numTaps, int maxBlock)
    {
        for (int q = 0; q < 2; ++q)
        {
            std::vector<float> c;
            for (int i = q; i < numTaps; i += 2) c.push_back ((float) taps[i]);
            int a = 0, b = (int) c.size();
            while (a < b && std::fpclassify (c[(size_t) a]) == FP_ZERO) ++a;
            while (b > a && std::fpclassify (c[(size_t) b - 1]) == FP_ZERO) --b;
            off[q] = a;
            ph[q].assign (c.begin() + a, c.begin() + b);
            if (ph[q].empty()) ph[q].push_back (0.0f);
            // the odd branch sees the odd sample before the current even one: one more step back
            hl[q] = std::max (1, off[q] + (int) ph[q].size() + q);
            buf[q].assign ((size_t) (hl[q] + maxBlock), 0.0f);
        }
        tmp.assign ((size_t) maxBlock, 0.0f);
    }
    void reset() { for (auto& b : buf) std::fill (b.begin(), b.end(), 0.0f); }

    void process (const float* in, int n, float* out) noexcept
    {
        float* e = buf[0].data() + hl[0];
        float* o = buf[1].data() + hl[1];
        for (int i = 0; i < n; ++i) { e[i] = in[2 * i]; o[i] = in[2 * i + 1]; }
        blockFir (ph[0].data(), (int) ph[0].size(), off[0], e, n, out);
        blockFir (ph[1].data(), (int) ph[1].size(), off[1] + 1, o, n, tmp.data());
        for (int i = 0; i < n; ++i) out[i] += tmp[(size_t) i];
        for (int q = 0; q < 2; ++q) std::copy (buf[q].begin() + n, buf[q].begin() + n + hl[q], buf[q].begin());
    }

private:
    std::vector<float> ph[2], buf[2], tmp;
    int off[2] = {}, hl[2] = { 1, 1 };
};

/** A plain FIR, a block at a time. */
class BlockFirFilter
{
public:
    /** Reuses its storage when the new filter fits in what it has held (no allocation then). */
    void setTaps (const std::vector<float>& taps, int maxBlock)
    {
        h.assign (taps.begin(), taps.end());
        if (h.empty()) h.push_back (1.0f);
        hlen = (int) h.size();
        const size_t need = (size_t) (hlen + maxBlock);
        if (buf.size() < need) buf.assign (need, 0.0f);
        reset();
    }
    /** New coefficients of the same length, keeping the history. */
    void updateTaps (const std::vector<float>& taps)
    {
        if (taps.size() == h.size()) std::copy (taps.begin(), taps.end(), h.begin());
    }
    void reset() { std::fill (buf.begin(), buf.end(), 0.0f); }
    void process (float* io, int n) noexcept
    {
        float* x = buf.data() + hlen;
        std::copy (io, io + n, x);
        blockFir (h.data(), hlen, 0, x, n, io);
        std::copy (buf.begin() + n, buf.begin() + n + hlen, buf.begin());
    }

private:
    std::vector<float> h, buf;
    int hlen = 1;
};

//==============================================================================
/** A memoryless curve f(x) evaluated with first-order antiderivative anti-aliasing (ADAA1):
    y = (F(x1) - F(x0)) / (x1 - x0), falling back to f at the midpoint when the step is tiny.
    f and F come from tables built once (linear interpolation of f, F integrated exactly from the
    interpolated f), so any curve works, and past the table's ends f continues linearly. */
class AdaaCurve
{
public:
    template <typename Fn>
    void build (Fn&& fn, double lo, double hi, int points)
    {
        x0 = lo; x1 = hi; n = std::max (16, points);
        dx = (hi - lo) / (n - 1);
        invDx = 1.0 / dx;
        f.resize ((size_t) n); F.resize ((size_t) n); sl.assign ((size_t) n, 0.0);
        for (int i = 0; i < n; ++i) f[(size_t) i] = fn (lo + dx * i);
        for (int i = 0; i + 1 < n; ++i) sl[(size_t) i] = 0.5 * (f[(size_t) i + 1] - f[(size_t) i]) * invDx;
        F[0] = 0.0;
        for (int i = 1; i < n; ++i) F[(size_t) i] = F[(size_t) i - 1] + 0.5 * dx * (f[(size_t) i - 1] + f[(size_t) i]);
        slopeLo = (f[1] - f[0]) / dx;
        slopeHi = (f[(size_t) n - 1] - f[(size_t) n - 2]) / dx;
    }

    double value (double x) const noexcept
    {
        if (x <= x0) return f[0] + slopeLo * (x - x0);
        if (x >= x1) return f[(size_t) n - 1] + slopeHi * (x - x1);
        const double t = (x - x0) * invDx;
        const int i = std::min (n - 2, (int) t);
        const double u = t - i;
        return f[(size_t) i] + u * (f[(size_t) i + 1] - f[(size_t) i]);
    }

    double integral (double x) const noexcept
    {
        if (x <= x0)
        {
            const double d = x - x0;
            return f[0] * d + 0.5 * slopeLo * d * d;
        }
        if (x >= x1)
        {
            const double d = x - x1;
            return F[(size_t) n - 1] + f[(size_t) n - 1] * d + 0.5 * slopeHi * d * d;
        }
        const double t = (x - x0) * invDx;
        const int i = std::min (n - 2, (int) t);
        const double u = (t - i) * dx;
        return F[(size_t) i] + u * (f[(size_t) i] + sl[(size_t) i] * u);
    }

    /** Where x falls on the grid, so several curves built on the same grid can be read with one lookup. */
    struct Pos { int i = 0, edge = 0; double u = 0.0; };   // edge: -1 below, +1 above, else segment i at offset u
    Pos locate (double x) const noexcept
    {
        if (x <= x0) return { 0, -1, x - x0 };
        if (x >= x1) return { n - 1, 1, x - x1 };
        const double t = (x - x0) * invDx;
        const int i = std::min (n - 2, (int) t);
        return { i, 0, (t - i) * dx };
    }
    double integralAt (const Pos& p) const noexcept
    {
        if (p.edge == 0) return F[(size_t) p.i] + p.u * (f[(size_t) p.i] + sl[(size_t) p.i] * p.u);
        if (p.edge < 0) return f[0] * p.u + 0.5 * slopeLo * p.u * p.u;
        return F[(size_t) n - 1] + f[(size_t) n - 1] * p.u + 0.5 * slopeHi * p.u * p.u;
    }
    double valueAt (const Pos& p) const noexcept
    {
        if (p.edge == 0) return f[(size_t) p.i] + p.u * invDx * (f[(size_t) p.i + 1] - f[(size_t) p.i]);
        if (p.edge < 0) return f[0] + slopeLo * p.u;
        return f[(size_t) n - 1] + slopeHi * p.u;
    }

    /** One ADAA1 step; `state` holds the previous input and F(previous input). */
    struct State { double x = 0.0, Fx = 0.0; bool primed = false; };
    float process (float xf, State& s) const noexcept
    {
        const double x = xf;
        const double Fx = integral (x);
        double y;
        if (! s.primed) { y = value (x); s.primed = true; }
        else
        {
            const double d = x - s.x;
            y = std::abs (d) > 1.0e-6 ? (Fx - s.Fx) / d : value (0.5 * (x + s.x));
        }
        s.x = x; s.Fx = Fx;
        return (float) y;
    }

private:
    std::vector<double> f, F, sl;   // sl: half each segment's slope
    double x0 = -1.0, x1 = 1.0, dx = 1.0, invDx = 1.0, slopeLo = 1.0, slopeHi = 1.0;
    int n = 0;
};

} // namespace cc
