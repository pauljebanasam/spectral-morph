// Double-precision real FFT on top of Apple Accelerate (vDSP), with numpy's rfft / irfft conventions:
//   forward : X[k] = sum_n x[n] e^{-2 pi j k n / N},  k = 0 .. N/2   (unscaled)
//   inverse : x[n] = (1/N) sum_k ...                                 (scaled by 1/N)
#pragma once

#include <Accelerate/Accelerate.h>
#include <vector>

namespace crossvp {

class RealFft {
public:
    explicit RealFft(int n);
    ~RealFft();
    RealFft(const RealFft&) = delete;
    RealFft& operator=(const RealFft&) = delete;

    int size() const { return n_; }
    int bins() const { return n_ / 2 + 1; }

    // in: n real samples; outRe/outIm: n/2 + 1 bins.
    void forward(const double* in, double* outRe, double* outIm);
    // inRe/inIm: n/2 + 1 bins (imaginary parts of DC and Nyquist are ignored); out: n real samples.
    void inverse(const double* inRe, const double* inIm, double* out);

private:
    int n_;
    int log2n_;
    FFTSetupD setup_;
    std::vector<double> re_, im_;
};

}  // namespace crossvp
