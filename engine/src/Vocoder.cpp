#include "Vocoder.h"

#include <algorithm>
#include <cmath>

namespace crossvp {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

// numpy: (p + pi) % (2 pi) - pi, with the modulo taking the sign of the divisor
inline double princarg(double p) {
    double x = std::fmod(p + kPi, kTwoPi);
    if (x < 0) x += kTwoPi;
    return x - kPi;
}

int nfftFor(int window, int fftover) {
    int n = window << fftover;
    int f = 1;
    while (f < n) f <<= 1;
    return f;
}

constexpr double kHannHalfLobeBins = 2.0;   // half-width of the Hann main lobe in unpadded bins [K -ps_fac]
constexpr double kCrossPs = 0.5;            // sync off only for equal weights [I spec 4.5, R:201-224]
constexpr double kTdThresh = 1.4;           // [K -td_thresh]
constexpr double kTdG = 2.5;                // [K -td_G]
constexpr int kTdNument = 10;               // [K -td_nument]
constexpr int kTdFc = 2;                    // [K DAFx03 section 4]

}  // namespace

Vocoder::Vocoder(const Config& cfg)
    : cfg_(cfg), N_(cfg.window), half_(cfg.window / 2), nfft_(nfftFor(cfg.window, cfg.fftover)),
      nb_(nfftFor(cfg.window, cfg.fftover) / 2 + 1), hop_(cfg.window / cfg.overlap), fft_(nfft_) {
    // periodic Hann [M Q1]
    w_.resize(N_);
    wramp_.resize(N_);
    for (int k = 0; k < N_; ++k) {
        w_[k] = 0.5 - 0.5 * std::cos(kTwoPi * k / N_);
        wramp_[k] = w_[k] * (k - half_);            // time ramp with its origin at the frame centre [K DAFx03 eq. 9]
    }
    wk_.resize(nb_);
    for (int k = 0; k < nb_; ++k) wk_[k] = kTwoPi * k / nfft_;

    auto initStream = [&](Stream& s) {
        s.re.assign(nb_, 0.0); s.im.assign(nb_, 0.0); s.a.assign(nb_, 0.0); s.ph.assign(nb_, 0.0);
        s.omBin.assign(nb_, 0.0); s.omR.assign(nb_, 0.0); s.prevPhase.assign(nb_, 0.0);
        s.prevFreq = wk_; s.prevAmp.assign(nb_, 0.0);
        s.peaks.assign(nb_, 0); s.owner.assign(nb_, -1);
    };
    initStream(L_);
    initStream(R_);
    buf_.assign(nfft_, 0.0);
    synthPhase_.assign(nb_, 0.0);
    aOut_.assign(nb_, 0.0);
    omOut_.assign(nb_, 0.0);
    yre_.assign(nb_, 0.0);
    yim_.assign(nb_, 0.0);
    ifftOut_.assign(nfft_, 0.0);
    inset_.assign(nb_, 0);
    lockedMask_.assign(nb_, 0);
    reinit_.assign(nb_, 0);
    kp_.assign(nb_, 0);

    // transient detection constants [K DAFx03 section 2.2, Trans defaults]
    {   // Ce: COG of a linear ramp starting at the window's left edge
        double num = 0, den = 0;
        for (int k = 0; k < N_; ++k) {
            double s = w_[k] * (static_cast<double>(k) / N_);
            double e = s * s;
            num += (k - half_) * e;
            den += e;
        }
        Ce_ = num / den / N_;
        Cs_ = kTdThresh * Ce_;
    }
    peakWidth_ = kHannHalfLobeBins * 2.0 * (static_cast<double>(nfft_) / N_);
    double band = kTdNument * peakWidth_;
    while (band <= nb_) {
        std::vector<int> edges;
        for (int e = 0; e <= nb_; e += static_cast<int>(band)) edges.push_back(e);
        if (edges.back() != nb_) edges.push_back(nb_);
        bands_.push_back(edges);
        band *= 2;
    }
    bands_.push_back({0, nb_});
    tre_.assign(nb_, 0.0); tim_.assign(nb_, 0.0); gd_.assign(nb_, 0.0); e_.assign(nb_, 0.0);
    cogNum_.assign(nb_, 0.0); cogDen_.assign(nb_, 0.0); cogBin_.assign(nb_, 0.0);
    int nslot = static_cast<int>(std::ceil(nb_ / peakWidth_));
    slotNum_.assign(nslot, 0.0); slotDen_.assign(nslot, 0.0);
    slotCentres_.resize(nslot);
    for (int i = 0; i < nslot; ++i)
        slotCentres_[i] = std::min(static_cast<int>(i * peakWidth_ + peakWidth_ / 2), nb_ - 1);
    aboveCs_.assign(nb_, 0); aboveCe_.assign(nb_, 0); hit_.assign(nb_, 0); tdSet_.assign(nb_, 0);
    Fh_ = static_cast<int>(std::lround(cfg.overlap));
    Fc_ = kTdFc;
    tdHistLen_ = Fh_ + Fc_;
    tdHist_.assign(tdHistLen_, std::vector<char>(nb_, 0));
    aMod_.assign(nb_, 0.0); omMod_.assign(nb_, 0.0);
    curCount_.assign(nb_, 0.0); histCount_.assign(nb_, 0.0);
    reset();
}

void Vocoder::reset() {
    for (Stream* s : {&L_, &R_}) {
        std::fill(s->prevPhase.begin(), s->prevPhase.end(), 0.0);
        s->prevFreq = wk_;
        std::fill(s->prevAmp.begin(), s->prevAmp.end(), 0.0);
    }
    std::fill(synthPhase_.begin(), synthPhase_.end(), 0.0);
    first_ = true;
    for (auto& h : tdHist_) std::fill(h.begin(), h.end(), 0);
    tdHistPos_ = 0;
    tdHistCount_ = 0;
    std::fill(tdSet_.begin(), tdSet_.end(), 0);
    tdInAttack_ = false;
    tdFrames_ = 0;
    tdDetections_ = tdReinits_ = 0;
}

// Zero-phase windowed FFT: the window is centred at the FFT origin so phases refer to the frame centre [K].
void Vocoder::spectrum(const double* frame, const double* win, std::vector<double>& re, std::vector<double>& im) {
    std::fill(buf_.begin(), buf_.end(), 0.0);
    for (int i = 0; i < N_; ++i) {
        int j = i - half_;
        if (j < 0) j += nfft_;
        buf_[j] = frame[i] * win[i];
    }
    fft_.forward(buf_.data(), re.data(), im.data());
}

// Local maxima and the region of each (bins between the surrounding magnitude minima) [K DAFx03 eq. 4].
void Vocoder::peaksAndRegions(Stream& s) {
    const std::vector<double>& a = s.a;
    // a numerical tie is not a peak (relative tolerance, identical to the Python model's PEAK_TOL)
    constexpr double kPeakTol = 1e-9;
    int np = 0;
    if (nb_ > 1 && a[0] - a[1] > kPeakTol * a[0]) s.peaks[np++] = 0;
    for (int k = 1; k < nb_ - 1; ++k) {
        double tol = kPeakTol * a[k];
        if (a[k] - a[k - 1] > tol && a[k] - a[k + 1] >= -tol) s.peaks[np++] = k;
    }
    if (nb_ > 1 && a[nb_ - 1] - a[nb_ - 2] > kPeakTol * a[nb_ - 1]) s.peaks[np++] = nb_ - 1;
    s.npeaks = np;
    std::fill(s.owner.begin(), s.owner.end(), -1);
    if (np == 0) return;
    int lo = 0;
    for (int i = 0; i < np; ++i) {
        int hi;
        if (i == np - 1) {
            hi = nb_;
        } else {
            int p0 = s.peaks[i], p1 = s.peaks[i + 1];
            int m = p0;
            for (int k = p0 + 1; k <= p1; ++k)
                if (a[k] < a[m]) m = k;      // first minimum, as numpy argmin
            hi = m;
        }
        for (int k = lo; k < hi; ++k) s.owner[k] = i;
        lo = hi;
    }
}

// Amplitude, phase, per-bin and per-region instantaneous frequency of one stream [K DAFx10 eq. 5; I spec 4.3].
void Vocoder::estimate(Stream& s, double hopUsed) {
    for (int k = 0; k < nb_; ++k) {
        double re = s.re[k], im = s.im[k];
        double a = std::sqrt(re * re + im * im);
        s.a[k] = a;
        s.ph[k] = a > 0 ? std::atan2(im, re) : 0.0;       // silent-bin phase is 0 [I spec 4.9]
    }
    for (int k = 0; k < nb_; ++k) {
        double om = first_ ? wk_[k] : wk_[k] + princarg(s.ph[k] - s.prevPhase[k] - hopUsed * wk_[k]) / hopUsed;
        s.prevPhase[k] = s.ph[k];
        s.omBin[k] = s.a[k] > 0 ? om : 0.0;              // silent bin -> frequency 0 [I R:063]
    }
    peaksAndRegions(s);
    for (int k = 0; k < nb_; ++k)
        s.omR[k] = (s.owner[k] >= 0) ? s.omBin[s.peaks[s.owner[k]]] : 0.0;   // region frequency [I R:054]
}

// Roebel's transient detection and preservation on the sync stream [K DAFx03 sections 2-3; Trans defaults].
void Vocoder::transients(Stream& s, const double* frame) {
    std::fill(reinit_.begin(), reinit_.end(), 0);
    std::vector<char>& histSlot = tdHist_[tdHistPos_];
    std::fill(histSlot.begin(), histSlot.end(), 0);
    aMod_ = s.a;
    omMod_ = s.omR;
    if (s.npeaks == 0) {
        tdHistPos_ = (tdHistPos_ + 1) % tdHistLen_;
        if (tdHistCount_ < tdHistLen_) ++tdHistCount_;
        return;
    }
    // group delay per bin (time reassignment) and per-region COG as a fraction of the window
    spectrum(frame, wramp_.data(), tre_, tim_);
    std::fill(cogNum_.begin(), cogNum_.begin() + s.npeaks, 0.0);
    std::fill(cogDen_.begin(), cogDen_.begin() + s.npeaks, 0.0);
    for (int k = 0; k < nb_; ++k) {
        double e = s.a[k] * s.a[k];
        e_[k] = e;
        gd_[k] = (tre_[k] * s.re[k] + tim_[k] * s.im[k]) / std::max(e, 1e-30);
        if (s.owner[k] >= 0) {
            cogNum_[s.owner[k]] += gd_[k] * e;
            cogDen_[s.owner[k]] += e;
        }
    }
    for (int k = 0; k < nb_; ++k) {
        int o = s.owner[k];
        cogBin_[k] = o >= 0 ? cogNum_[o] / std::max(cogDen_[o], 1e-30) / N_ : 0.0;
        aboveCs_[k] = cogBin_[k] > Cs_;
        aboveCe_[k] = cogBin_[k] > Ce_;
    }
    // slot statistic: slots one peak wide, hit when the COG of the slot's bins exceeds Cs [DAFx03 section 3; fit]
    const int nslot = static_cast<int>(slotNum_.size());
    std::fill(slotNum_.begin(), slotNum_.end(), 0.0);
    std::fill(slotDen_.begin(), slotDen_.end(), 0.0);
    for (int k = 0; k < nb_; ++k) {
        int sl = std::min(static_cast<int>(k / peakWidth_), nslot - 1);
        slotNum_[sl] += gd_[k] * e_[k];
        slotDen_[sl] += e_[k];
    }
    for (int i = 0; i < nslot; ++i) {
        double scog = slotNum_[i] / std::max(slotDen_[i], 1e-30) / N_;
        if (scog > Cs_) histSlot[slotCentres_[i]] = 1;
    }
    // binomial band statistics [K DAFx03 eqs. 5-8]: the last Fc frames against the Fh frames before them
    int available = tdHistCount_ + 1;                      // frames in the ring including this one
    int ncur = std::min(Fc_, available);
    int nhist = std::max(0, std::min(Fh_, available - Fc_));
    bool detected = false;
    if (nhist >= 1) {
        std::fill(curCount_.begin(), curCount_.end(), 0.0);
        std::fill(histCount_.begin(), histCount_.end(), 0.0);
        for (int f = 0; f < ncur; ++f) {
            const auto& h = tdHist_[(tdHistPos_ - f + tdHistLen_) % tdHistLen_];
            for (int k = 0; k < nb_; ++k) curCount_[k] += h[k];
        }
        for (int f = 0; f < nhist; ++f) {
            const auto& h = tdHist_[(tdHistPos_ - Fc_ - f + 2 * tdHistLen_) % tdHistLen_];
            for (int k = 0; k < nb_; ++k) histCount_[k] += h[k];
        }
        const double G = kTdG;
        for (const auto& edges : bands_) {
            for (size_t b = 0; b + 1 < edges.size() && !detected; ++b) {
                double nc = 0, nh = 0;
                for (int k = edges[b]; k < edges[b + 1]; ++k) { nc += curCount_[k]; nh += histCount_[k]; }
                double width = edges[b + 1] - edges[b];
                double Nc = width / peakWidth_ * ncur;
                double Nh = width / peakWidth_ * nhist;
                double pc = (G * G * Nc + 2 * nc * Nc - G * std::sqrt(std::max(Nc * (G * G * Nc + 4 * nc * Nc - 4 * nc * nc), 0.0))) / (2 * Nc * (G * G + Nc));
                double ph = (G * G * Nh + 2 * nh * Nh + G * std::sqrt(std::max(Nh * (G * G * Nh + 4 * nh * Nh - 4 * nh * nh), 0.0))) / (2 * Nh * (G * G + Nh));
                if (pc > ph) detected = true;
            }
            if (detected) break;
        }
    }
    tdHistPos_ = (tdHistPos_ + 1) % tdHistLen_;
    if (tdHistCount_ < tdHistLen_) ++tdHistCount_;

    if (detected && !tdInAttack_) {
        tdInAttack_ = true;
        tdFrames_ = 0;
    }
    bool anyReinit = false;
    if (tdInAttack_) {
        ++tdFrames_;
        double eAbove = 0, eSet = 0;
        for (int k = 0; k < nb_; ++k) {
            if (aboveCs_[k]) tdSet_[k] = 1;               // non-contracting set [K DAFx03 section 3]
            if (aboveCe_[k]) eAbove += e_[k];
            if (tdSet_[k]) eSet += e_[k];
        }
        if (eAbove < 0.5 * eSet) {                        // attack finished: reinitialise the whole set
            for (int k = 0; k < nb_; ++k) { reinit_[k] = tdSet_[k]; if (tdSet_[k]) anyReinit = true; }
            std::fill(tdSet_.begin(), tdSet_.end(), 0);
            tdInAttack_ = false;
        } else if (tdFrames_ > Fh_) {                     // longer than a window: not a transient [K -td_int 5]
            std::fill(tdSet_.begin(), tdSet_.end(), 0);
            tdInAttack_ = false;
        }
    }
    tdDetections_ += detected ? 1 : 0;
    tdReinits_ += anyReinit ? 1 : 0;
    // pre-attack rule inside a detected attack: reuse the previous frame's amplitude and frequency [K DAFx03 2.1]
    for (int k = 0; k < nb_; ++k) {
        if (tdInAttack_ && tdSet_[k] && aboveCe_[k] && !reinit_[k]) {
            aMod_[k] = s.prevAmp[k];
            omMod_[k] = s.prevFreq[k];
        }
    }
    s.prevAmp = s.a;
    s.prevFreq = s.omR;
}

void Vocoder::analyse(const double* frameL, const double* frameR, double hopUsed) {
    const Params& p = p_;
    if (first_) hopUsed = hop_;
    spectrum(frameL, w_.data(), L_.re, L_.im);
    spectrum(frameR, w_.data(), R_.re, R_.im);
    estimate(L_, hopUsed);
    estimate(R_, hopUsed);
    const int ref = (p.Y >= p.y) ? 0 : 1;
    Stream& S = ref == 0 ? L_ : R_;
    const double* aL = L_.a.data();
    const double* aR = R_.a.data();
    const double* omL = L_.omR.data();
    const double* omR = R_.omR.data();
    std::fill(reinit_.begin(), reinit_.end(), 0);
    if (cfg_.transients && p.phasesync > 0) {
        transients(S, ref == 0 ? frameL : frameR);        // on the sync track [I spec 4.6]
        if (ref == 0) { aL = aMod_.data(); omL = omMod_.data(); }
        else          { aR = aMod_.data(); omR = omMod_.data(); }
    }
    // mixing [K -G]
    for (int k = 0; k < nb_; ++k) {
        aOut_[k] = p.X * aL[k] + p.x * aR[k] + p.q * std::pow(aL[k] * aR[k], p.e);
        omOut_[k] = p.Y * omL[k] + p.y * omR[k];
    }
    // synchronisation sets [K -P, -ps_fac, -cross_ps]
    bool syncOn = (p.Y + p.y) > 0;
    double r = syncOn ? std::max(p.Y, p.y) / (p.Y + p.y) : 1.0;
    if (r < 1 - kCrossPs + 1e-12) syncOn = false;
    std::fill(inset_.begin(), inset_.end(), 0);
    if (syncOn && S.npeaks > 0) {
        for (int k = 0; k < nb_; ++k) {
            int o = S.owner[k];
            kp_[k] = S.peaks[std::max(o, 0)];
            // set = magnitude region of an interior peak (fit); the region of an edge maximum (DC, Nyquist)
            // is not a sinusoidal peak's set and propagates per bin [fit R:017, R:027]
            inset_[k] = o >= 0 && kp_[k] > 0 && kp_[k] < nb_ - 1;
        }
    }
    // bins outside every set use per-bin estimates for both streams [I R:217]
    for (int k = 0; k < nb_; ++k)
        if (!inset_[k]) omOut_[k] = p.Y * L_.omBin[k] + p.y * R_.omBin[k];
    // horizontal phase propagation [K DAFx10 eq. 6], frozen for silent output bins [M spec 4.9]
    if (first_) {
        synthPhase_ = S.ph;
        first_ = false;
    } else {
        for (int k = 0; k < nb_; ++k)
            if (aOut_[k] > 0) synthPhase_[k] += hopUsed * omOut_[k];
    }
    // vertical synchronisation: identity locking of set bins to their master [K Laroche-Dolson]
    if (syncOn && S.npeaks > 0) {
        // set bins lock to their master; the masters themselves keep their propagated phase
        for (int k = 0; k < nb_; ++k) lockedMask_[k] = inset_[k];
        for (int i = 0; i < S.npeaks; ++i) lockedMask_[S.peaks[i]] = 0;
        for (int k = 0; k < nb_; ++k)
            if (lockedMask_[k]) synthPhase_[k] = synthPhase_[kp_[k]] + (S.ph[k] - S.ph[kp_[k]]);
    }
    // transient reinitialisation: phases restart from the analysis, amplitude compensated [K DAFx03 2.1, 3]
    const double restart = 1.18 + 0.56 / cfg_.overlap;    // fit on R:295-305
    for (int k = 0; k < nb_; ++k) {
        if (reinit_[k]) {
            synthPhase_[k] = S.ph[k];
            aOut_[k] *= restart;
        }
    }
}

void Vocoder::synthesise(double* out) {
    for (int k = 0; k < nb_; ++k) {
        yre_[k] = aOut_[k] * std::cos(synthPhase_[k]);
        yim_[k] = aOut_[k] * std::sin(synthPhase_[k]);
    }
    fft_.inverse(yre_.data(), yim_.data(), ifftOut_.data());
    for (int i = 0; i < N_; ++i) {
        int j = i - half_;
        if (j < 0) j += nfft_;
        out[i] = ifftOut_[j] * w_[i];                    // synthesis window = analysis window [K -J]
    }
}

}  // namespace crossvp
