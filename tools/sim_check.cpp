// sim_check – Headless-Plausibilitätstest der Physik (kein raylib nötig).
#include "../src/sim.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

static void run(int id, Integrator integ, double tEnd) {
    Preset p = makePreset(id);
    Simulation s;
    s.integrator = integ;
    s.reset(p.bodies);

    double maxErr = 0, minR = 1e9, maxMoonEarth = 0, maxSideRatio = 1, breakupT = -1;
    auto t0 = std::chrono::steady_clock::now();
    const double dT = 0.01;
    while (s.t < tEnd) {
        s.advanceTo(s.t + dT, 1 << 30);
        maxErr = std::max(maxErr, s.relEnergyError());
        double r[3];
        for (int k = 0, i = 0; i < 3; ++i)
            for (int j = i + 1; j < 3; ++j, ++k) {
                r[k] = length(s.bodies[i].pos - s.bodies[j].pos);
                minR = std::min(minR, r[k]);
            }
        if (id == 1) {
            const double ratio = *std::max_element(r, r + 3) / *std::min_element(r, r + 3);
            maxSideRatio = std::max(maxSideRatio, ratio);
            if (breakupT < 0 && ratio > 1.2) breakupT = s.t;
        }
        if (id == 2) maxMoonEarth = std::max(maxMoonEarth, r[2]);  // Paar (1,2) = Erde-Mond
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%-18s %-17s t=%6.1f steps=%9lld  dE/E: end=%.2e max=%.2e  minR=%.2e  %.0f ms",
                p.name.c_str(), integratorName(integ), s.t, s.steps, s.relEnergyError(), maxErr, minR, ms);
    if (id == 1) std::printf("  Zerfall(Seitenverh.>1.2) bei t=%.1f", breakupT);
    if (id == 2) std::printf("  max|Erde-Mond|=%.3f", maxMoonEarth);
    if (id == 3) {
        std::printf("  |r|=");
        for (auto& b : s.bodies) std::printf("%.1f ", length(b.pos));
    }
    std::printf("\n");
}

int main() {
    const double tEnd[kPresetCount] = {63.26, 150, 63, 100};
    for (int id = 0; id < kPresetCount; ++id) {
        run(id, Integrator::VelocityVerlet, tEnd[id]);
        run(id, Integrator::Euler, tEnd[id]);
    }
}
