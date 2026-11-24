// Checks the vDSP wrapper against a naive DFT with numpy's rfft/irfft conventions.
#include <cmath>
#include <cstdio>
#include <vector>

#include "Fft.h"

int main() {
    const double pi = 3.14159265358979323846;
    int worstBits = 0;
    double worst = 0;
    for (int n : {16, 512, 1024, 2048, 4096, 8192}) {
        crossvp::RealFft fft(n);
        std::vector<double> x(n), re(n / 2 + 1), im(n / 2 + 1), y(n);
        unsigned s = 7;
        for (int i = 0; i < n; ++i) { s = s * 1103515245u + 12345u; x[i] = ((s >> 8) % 20000) / 10000.0 - 1.0; }
        fft.forward(x.data(), re.data(), im.data());
        double err = 0;
        for (int k = 0; k <= n / 2; k += std::max(1, n / 64)) {
            double sr = 0, si = 0;
            for (int i = 0; i < n; ++i) { sr += x[i] * std::cos(2 * pi * k * i / n); si -= x[i] * std::sin(2 * pi * k * i / n); }
            err = std::max(err, std::fabs(sr - re[k]) + std::fabs(si - im[k]));
        }
        fft.inverse(re.data(), im.data(), y.data());
        double rerr = 0;
        for (int i = 0; i < n; ++i) rerr = std::max(rerr, std::fabs(y[i] - x[i]));
        std::printf("n=%5d forward max err %.3e, round trip max err %.3e\n", n, err, rerr);
        worst = std::max(worst, std::max(err / n, rerr));
    }
    (void)worstBits;
    if (worst > 1e-9) { std::printf("FAIL\n"); return 1; }
    std::printf("OK\n");
    return 0;
}
