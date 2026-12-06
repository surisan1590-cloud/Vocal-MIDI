#pragma once
// Minimal radix-2 complex FFT (double precision). No external dependencies.
#include <complex>
#include <cmath>
#include <vector>
#include <utility>

namespace voca
{
constexpr double kPi = 3.14159265358979323846;

class FFT
{
public:
    using cd = std::complex<double>;

    void init (int n)
    {
        N = n;
        tw.resize ((size_t) n / 2);
        for (int k = 0; k < n / 2; ++k)
            tw[(size_t) k] = std::polar (1.0, -2.0 * kPi * k / n);
    }

    int size() const { return N; }

    void transform (cd* a, bool inverse) const
    {
        for (int i = 1, j = 0; i < N; ++i)
        {
            int bit = N >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap (a[i], a[j]);
        }
        for (int len = 2; len <= N; len <<= 1)
        {
            const int half = len / 2, step = N / len;
            for (int i = 0; i < N; i += len)
                for (int k = 0; k < half; ++k)
                {
                    cd w = tw[(size_t) (k * step)];
                    if (inverse) w = std::conj (w);
                    const cd u = a[i + k], v = a[i + k + half] * w;
                    a[i + k] = u + v;
                    a[i + k + half] = u - v;
                }
        }
        if (inverse)
            for (int i = 0; i < N; ++i) a[i] /= (double) N;
    }

private:
    int N = 0;
    std::vector<cd> tw;
};
} // namespace voca
