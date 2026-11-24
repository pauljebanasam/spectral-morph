#include "Fft.h"

#include <cmath>

namespace crossvp {

RealFft::RealFft(int n) : n_(n), re_(n / 2), im_(n / 2) {
    log2n_ = 0;
    while ((1 << log2n_) < n) ++log2n_;
    setup_ = vDSP_create_fftsetupD(log2n_, kFFTRadix2);
}

RealFft::~RealFft() { vDSP_destroy_fftsetupD(setup_); }

void RealFft::forward(const double* in, double* outRe, double* outIm) {
    DSPDoubleSplitComplex split{re_.data(), im_.data()};
    vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(in), 2, &split, 1, n_ / 2);
    vDSP_fft_zripD(setup_, &split, 1, log2n_, kFFTDirection_Forward);
    // vDSP's packed real FFT is scaled by 2 and stores the Nyquist real part in im[0].
    const int half = n_ / 2;
    outRe[0] = 0.5 * re_[0];
    outIm[0] = 0.0;
    outRe[half] = 0.5 * im_[0];
    outIm[half] = 0.0;
    for (int k = 1; k < half; ++k) {
        outRe[k] = 0.5 * re_[k];
        outIm[k] = 0.5 * im_[k];
    }
}

void RealFft::inverse(const double* inRe, const double* inIm, double* out) {
    const int half = n_ / 2;
    re_[0] = inRe[0];
    im_[0] = inRe[half];
    for (int k = 1; k < half; ++k) {
        re_[k] = inRe[k];
        im_[k] = inIm[k];
    }
    DSPDoubleSplitComplex split{re_.data(), im_.data()};
    vDSP_fft_zripD(setup_, &split, 1, log2n_, kFFTDirection_Inverse);
    vDSP_ztocD(&split, 1, reinterpret_cast<DSPDoubleComplex*>(out), 2, n_ / 2);
    // The packed inverse of an unscaled spectrum returns N * x[n]; scale to numpy irfft.
    const double scale = 1.0 / n_;
    for (int i = 0; i < n_; ++i) out[i] *= scale;
}

}  // namespace crossvp
