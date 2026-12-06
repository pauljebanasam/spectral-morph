// Envelope follower for the v1.1 dry-signal shaping (docs/features/dry-wet-envelope.md section 4).
//
// Deliberately free of JUCE so it can be unit-tested on its own (plugin/tests/envelope_test.cpp, feature spec T3),
// and written here rather than using juce::dsp::BallisticsFilter because that class uses a different time-constant
// convention (feature spec 4.5).
//
// Definition (feature spec 4.1), per channel c:
//   r_c[n] = |w_c[n]|                                   w = wet signal before the Wet Level fader
//   e_c[n] = r_c[n] > e_c[n-1] ? aA * e_c[n-1] + (1 - aA) * r_c[n]     attack branch
//                              : aR * e_c[n-1] + (1 - aR) * r_c[n]     release branch
//   a = exp(-1 / (tau * fs))
//   e_lnk  = max(e_L, e_R);  e^_c = (1 - k) * e_c + k * e_lnk;  G_c = min(e^_c, 1)
//
// Time-constant convention (DECISION, PROVENANCE.md): tau is the time a step takes to cover 1 - 1/e ~ 63.2 % of
// the distance to its final value.
#pragma once

#include <algorithm>
#include <cmath>

namespace sm {

// One channel: a peak detector (rectify, then smooth) with separate attack and release branches. State in double.
class EnvelopeFollower {
public:
    static double coefficient(double tauSeconds, double sampleRate) { return std::exp(-1.0 / (tauSeconds * sampleRate)); }

    void setTimes(double attackSeconds, double releaseSeconds, double sampleRate) {
        attack_ = coefficient(attackSeconds, sampleRate);
        release_ = coefficient(releaseSeconds, sampleRate);
    }

    void reset(double value = 0.0) { e_ = value; }

    // r must already be rectified (>= 0). Returns the new envelope value.
    double process(double r) {
        const double a = r > e_ ? attack_ : release_;
        e_ = a * e_ + (1.0 - a) * r;
        return e_;
    }

    double value() const { return e_; }

private:
    double e_ = 0.0;
    double attack_ = 0.0, release_ = 0.0;
};

// Up to two channels with Link and the unity cap.
class StereoEnvelope {
public:
    static constexpr int kMaxChannels = 2;

    void setTimes(double attackSeconds, double releaseSeconds, double sampleRate) {
        for (auto& f : followers_) f.setTimes(attackSeconds, releaseSeconds, sampleRate);
    }

    void reset() {
        for (auto& f : followers_) f.reset();
    }

    // Updates the followers from one sample of the wet signal (w[0..numChannels-1]) without computing gains.
    void track(const float* w, int numChannels) {
        for (int c = 0; c < numChannels; ++c) followers_[c].process(std::fabs((double) w[c]));
    }

    // Updates the followers, then writes G_c for Link amount k (0 = per channel, 1 = one shared envelope).
    void process(const float* w, int numChannels, double k, float* gains) {
        track(w, numChannels);
        gainsFor(numChannels, k, gains);
    }

    // G_c from the current follower state. With k exactly 0 or 1 the result is exactly e_c or e_lnk (capped).
    void gainsFor(int numChannels, double k, float* gains) const {
        double lnk = followers_[0].value();
        for (int c = 1; c < numChannels; ++c) lnk = std::max(lnk, followers_[c].value());
        for (int c = 0; c < numChannels; ++c) {
            const double e = (1.0 - k) * followers_[c].value() + k * lnk;
            gains[c] = (float) std::min(e, 1.0);
        }
    }

    double envelope(int c) const { return followers_[c].value(); }

private:
    EnvelopeFollower followers_[kMaxChannels];
};

}  // namespace sm
