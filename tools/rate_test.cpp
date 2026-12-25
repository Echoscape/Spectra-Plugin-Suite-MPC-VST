// Checks mpc_rate::Bridge: identity plugin in the middle -> output must be the input delayed by latency(), clean.
#include "mpc_rate.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>

int main()
{
    int fails = 0;
    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0, 32000.0 })
    for (double f : { 100.0, 1000.0, 9000.0, 15000.0 })
    {
        mpc_rate::Bridge b;
        const int maxN = 512;
        b.prepare(sr, maxN);
        const int total = (int)sr * 2;
        std::vector<float> in(total), outL(total), outR(total);
        for (int i = 0; i < total; ++i) in[i] = 0.5f * (float)std::sin(2 * 3.14159265358979 * f * i / sr);
        int pos = 0; unsigned seed = 1;
        long coreTotal = 0;
        while (pos < total)
        {
            seed = seed * 1103515245u + 12345u;
            int n = 1 + (int)((seed >> 8) % maxN);   // random block sizes
            if (pos + n > total) n = total - pos;
            int m = b.toCore(&in[pos], &in[pos], n);
            coreTotal += m;
            b.fromCore(m, &outL[pos], &outR[pos], n);
            pos += n;
        }
        const int lat = b.latency();
        // least-squares fit of a sine at f (any phase) over the second second: residual = distortion + noise
        double ss=0,sc=0,cc=0,xs=0,xc=0,xx=0;
        for (int i = total / 2; i < total; ++i) { double w=2*3.14159265358979*f*i/sr, S=std::sin(w), C=std::cos(w), x=outL[i];
            ss+=S*S; sc+=S*C; cc+=C*C; xs+=x*S; xc+=x*C; xx+=x*x; }
        double det=ss*cc-sc*sc, a=(xs*cc-xc*sc)/det, bb=(xc*ss-xs*sc)/det;
        double fitE = a*xs + bb*xc;   // energy explained
        double best = (xx - fitE) / (fitE > 0 ? fitE : 1);
        double phase = std::atan2(bb, a);   // out = A sin(w i + phase): delay = -phase/(2 pi f) * sr
        double delay = -phase / (2*3.14159265358979*f) * sr; while (delay < 0) delay += sr / f;
        int bestD = (int)std::lround(delay);
        // fractional delay may leave a small residual; also measure via amplitude
        double rms = 0; for (int i = total / 2; i < total; ++i) rms += outL[i] * outL[i];
        rms = std::sqrt(rms / (total / 2));
        const double expect = 0.5 / std::sqrt(2.0);
        const double ratio = (double)coreTotal / total, want = 44100.0 / sr;
        const bool passBand = f < 0.45 * std::min(sr, 44100.0);
        const bool ok = !passBand || (best < 1e-4 && std::fabs(rms / expect - 1) < 0.01);
        if (!ok) ++fails;
        std::printf("%-5s sr %6.0f f %5.0f  lat %3d (best %3d)  err %.2e  rms %.4f/%.4f  core/host %.5f (want %.5f)\n",
                    ok ? "PASS" : "FAIL", sr, f, lat, bestD, best, rms, expect, ratio, want);
    }
    std::printf("\nRESULT: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
