#pragma once

#include <cmath>
#include <complex>
#include <vector>

namespace sillage
{

// Small radix-2 complex FFT, used offline (analysis and rendering).
class Fft
{
public:
    explicit Fft (int order) : size (1 << order), twiddles ((size_t) size / 2), reversed ((size_t) size)
    {
        const double twoPi = 6.283185307179586476925286766559;
        for (int i = 0; i < size / 2; ++i)
            twiddles[(size_t) i] = std::polar (1.0, -twoPi * i / size);

        for (int i = 0; i < size; ++i)
        {
            int r = 0;
            for (int bit = 1, rbit = size >> 1; bit < size; bit <<= 1, rbit >>= 1)
                if (i & bit) r |= rbit;
            reversed[(size_t) i] = r;
        }
    }

    int getSize() const { return size; }

    // In place, unscaled.
    void forward (std::vector<std::complex<double>>& data) const { transform (data, false); }

    // In place, scaled by 1 / size so that inverse (forward (x)) == x.
    void inverse (std::vector<std::complex<double>>& data) const
    {
        transform (data, true);
        const double scale = 1.0 / size;
        for (auto& v : data) v *= scale;
    }

private:
    void transform (std::vector<std::complex<double>>& data, bool inv) const
    {
        for (int i = 0; i < size; ++i)
        {
            const int r = reversed[(size_t) i];
            if (i < r) std::swap (data[(size_t) i], data[(size_t) r]);
        }

        for (int len = 2; len <= size; len <<= 1)
        {
            const int half = len >> 1, step = size / len;
            for (int i = 0; i < size; i += len)
            {
                for (int k = 0; k < half; ++k)
                {
                    auto w = twiddles[(size_t) (k * step)];
                    if (inv) w = std::conj (w);
                    const auto t = data[(size_t) (i + k + half)] * w;
                    data[(size_t) (i + k + half)] = data[(size_t) (i + k)] - t;
                    data[(size_t) (i + k)] += t;
                }
            }
        }
    }

    int size;
    std::vector<std::complex<double>> twiddles;
    std::vector<int> reversed;
};

} // namespace sillage
