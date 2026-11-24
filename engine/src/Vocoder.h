// Per-hop cross-synthesis core: a one-to-one port of model/crossvp.py::CrossVocoder (spec.md section 9).
// All state is allocated in the constructor; analyse()/synthesise() do no allocation.
#pragma once

#include <vector>

#include "Fft.h"
#include "crossvp/Engine.h"

namespace crossvp {

class Vocoder {
public:
    Vocoder(const Config& cfg);

    void reset();
    void setParams(const Params& p) { p_ = p; }

    int window() const { return N_; }
    int half() const { return half_; }
    int nfft() const { return nfft_; }
    double hop() const { return hop_; }
    const std::vector<double>& windowFn() const { return w_; }

    // frameL/frameR: N un-windowed samples centred on the frame centre; hopUsed: samples since the previous
    // frame centre (ignored on the first frame).
    void analyse(const double* frameL, const double* frameR, double hopUsed);
    // out: N windowed samples to overlap-add at (centre - N/2).
    void synthesise(double* out);

    // diagnostics
    int detections() const { return tdDetections_; }
    int reinits() const { return tdReinits_; }

private:
    struct Stream {
        std::vector<double> re, im, a, ph, omBin, omR, prevPhase, prevFreq, prevAmp;
        std::vector<int> peaks, owner;
        int npeaks = 0;
    };

    void spectrum(const double* frame, const double* win, std::vector<double>& re, std::vector<double>& im);
    void estimate(Stream& s, double hopUsed);
    void peaksAndRegions(Stream& s);
    void transients(Stream& s, const double* frame);

    Config cfg_;
    Params p_;
    int N_, half_, nfft_, nb_;
    double hop_;
    std::vector<double> w_, wramp_, wk_;
    RealFft fft_;
    Stream L_, R_;
    std::vector<double> buf_, synthPhase_, aOut_, omOut_, yre_, yim_, ifftOut_;
    std::vector<char> inset_, lockedMask_, reinit_;
    std::vector<int> kp_;
    bool first_ = true;

    // transient detection [K DAFx03, Trans]
    double Ce_, Cs_, peakWidth_;
    std::vector<std::vector<int>> bands_;             // each: band edges
    std::vector<double> tre_, tim_, gd_, e_, cogNum_, cogDen_, cogBin_, slotNum_, slotDen_;
    std::vector<char> aboveCs_, aboveCe_, hit_, tdSet_;
    std::vector<std::vector<char>> tdHist_;           // ring of hit vectors (Fh + Fc frames)
    int tdHistLen_ = 0, tdHistPos_ = 0, tdHistCount_ = 0;
    bool tdInAttack_ = false;
    int tdFrames_ = 0;
    int tdDetections_ = 0, tdReinits_ = 0;
    std::vector<double> aMod_, omMod_;
    std::vector<int> slotCentres_;
    std::vector<double> curCount_, histCount_;
    int Fh_, Fc_;
};

}  // namespace crossvp
