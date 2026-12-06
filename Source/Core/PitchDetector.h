#pragma once
// YIN pitch detector (de Cheveigne & Kawahara, 2002), FFT-accelerated.
#include "FFT.h"
#include <algorithm>

namespace voca
{
class PitchDetector
{
public:
    void prepare (double sampleRate, int maxSamples, double fMin = 70.0, double fMax = 1100.0)
    {
        sr = sampleRate; fmin = fMin; fmax = fMax; maxN = maxSamples;
        int size = 1;
        while (size < 2 * maxN) size <<= 1;
        fft.init (size);
        A.assign ((size_t) size, FFT::cd (0, 0));
        B.assign ((size_t) size, FFT::cd (0, 0));
        xs.assign ((size_t) maxN, 0.0);
        cs.assign ((size_t) maxN + 1, 0.0);
        const int tauCap = maxN / 2 + 2;
        d.assign ((size_t) tauCap, 0.0);
        cm.assign ((size_t) tauCap, 1.0);
    }

    // Returns frequency in Hz, or 0 if unvoiced. confidence in 0..1.
    float detect (const float* x, int n, float* confidence = nullptr, double fminOverride = 0.0)
    {
        if (confidence) *confidence = 0.f;
        if (n > maxN || n < 64) return 0.f;
        const double lo = fminOverride > 0.0 ? fminOverride : fmin;

        double mean = 0.0;
        for (int i = 0; i < n; ++i) mean += x[i];
        mean /= n;
        cs[0] = 0.0;
        for (int i = 0; i < n; ++i)
        {
            xs[(size_t) i] = x[i] - mean;
            cs[(size_t) i + 1] = cs[(size_t) i] + xs[(size_t) i] * xs[(size_t) i];
        }
        if (cs[(size_t) n] < 1e-9) return 0.f;   // silence

        const int tauMax = std::min ((int) (sr / lo), n / 2);
        const int tauMin = std::max (2, (int) (sr / fmax));
        const int W = n - tauMax;
        if (W < 16 || tauMax >= (int) d.size()) return 0.f;

        std::fill (A.begin(), A.end(), FFT::cd (0, 0));
        std::fill (B.begin(), B.end(), FFT::cd (0, 0));
        for (int i = 0; i < W; ++i) A[(size_t) i] = xs[(size_t) i];
        for (int i = 0; i < n; ++i) B[(size_t) i] = xs[(size_t) i];
        fft.transform (A.data(), false);
        fft.transform (B.data(), false);
        for (size_t i = 0; i < A.size(); ++i) A[i] = std::conj (A[i]) * B[i];
        fft.transform (A.data(), true);

        const double e1 = cs[(size_t) W];
        d[0] = 0.0;
        for (int t = 1; t <= tauMax; ++t)
        {
            const double e2 = cs[(size_t) (W + t)] - cs[(size_t) t];
            d[(size_t) t] = e1 + e2 - 2.0 * A[(size_t) t].real();
        }
        cm[0] = 1.0;
        double run = 0.0;
        for (int t = 1; t <= tauMax; ++t)
        {
            run += d[(size_t) t];
            cm[(size_t) t] = run > 1e-12 ? d[(size_t) t] * t / run : 1.0;
        }

        int t = tauMin;
        bool found = false;
        for (; t < tauMax; ++t)
            if (cm[(size_t) t] < thresh)
            {
                while (t + 1 < tauMax && cm[(size_t) t + 1] < cm[(size_t) t]) ++t;
                found = true;
                break;
            }
        if (! found) return 0.f;

        double tau = t;
        if (t >= 1 && t < tauMax)
        {
            const double a = cm[(size_t) t - 1], b = cm[(size_t) t], c = cm[(size_t) t + 1];
            const double den = a - 2 * b + c;
            if (den != 0.0) tau = t + 0.5 * (a - c) / den;
        }
        if (confidence) *confidence = (float) (1.0 - cm[(size_t) t]);
        return (float) (sr / tau);
    }

    double thresh = 0.15;

private:
    double sr = 44100, fmin = 70, fmax = 1100;
    int maxN = 2048;
    FFT fft;
    std::vector<FFT::cd> A, B;
    std::vector<double> xs, cs, d, cm;
};
} // namespace voca
