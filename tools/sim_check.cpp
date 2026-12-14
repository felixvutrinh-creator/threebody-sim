// sim_check – Headless-Plausibilitätstest der Physik (kein raylib nötig).
// Prüft Energieerhaltung je Integrator und typische Eigenschaften jedes Beispiels.
#include "../src/sim.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

using namespace units;

namespace {

double angleDeg(const Vec3& a, const Vec3& b) {
    const double c = (a.x * b.y - a.y * b.x);
    const double d = (a.x * b.x + a.y * b.y);
    return std::atan2(c, d) * 180.0 / kPi;
}

void describeHierarchy(const Simulation& s, const Preset& p) {
    const Hierarchy h = analyzeHierarchy(s.bodies);
    if (!h.hasPair) { std::printf("    kein gebundenes Paar\n"); return; }
    std::printf("    inneres Paar %s–%s: a=%.5f AE e=%.3f P=%.2f Tage%s\n", p.names[h.i].c_str(), p.names[h.j].c_str(),
                h.inner.a, h.inner.e, days(h.inner.period), h.hierarchical ? "" : "  (nicht hierarchisch)");
    if (h.outer.bound)
        std::printf("    äußere Bahn %s: a=%.4f AE e=%.3f P=%.2f Tage\n", p.names[h.k].c_str(), h.outer.a, h.outer.e,
                    days(h.outer.period));
    else
        std::printf("    %s ungebunden, v_inf=%.2f km/s%s\n", p.names[h.k].c_str(), h.outer.vInf * kKmPerSecond,
                    h.escaping ? " (entweicht)" : "");
}

void run(int id, Integrator integ, double tEnd) {
    const Preset p = makePreset(id);
    Simulation s;
    s.integrator = integ;
    s.reset(p.bodies);

    double maxErr = 0, minAngle = 1e9, maxAngle = -1e9;
    auto t0 = std::chrono::steady_clock::now();
    while (s.t < tEnd) {
        s.advanceTo(s.t + 0.01, 1 << 30);
        maxErr = std::max(maxErr, s.relEnergyError());
        if (id == 2) {  // Winkel Trojaner vor Jupiter, von der Sonne aus
            const double ang = angleDeg(s.bodies[1].pos - s.bodies[0].pos, s.bodies[2].pos - s.bodies[0].pos);
            minAngle = std::min(minAngle, ang);
            maxAngle = std::max(maxAngle, ang);
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%-22s %-17s t=%7.2f Jahre  Schritte=%9lld  dE/E max=%.1e  (%.0f ms)\n", p.name.c_str(),
                integratorName(integ), years(s.t), s.steps, maxErr, ms);
    if (id == 2) std::printf("    Trojaner pendelt zwischen %.1f° und %.1f° vor Jupiter (L4 = 60°)\n", minAngle, maxAngle);
    if (integ == Integrator::VelocityVerlet) describeHierarchy(s, p);
}

}  // namespace

int main() {
    // Laufzeiten in Simulationseinheiten (1 Jahr = 2π)
    const double tEnd[kPresetCount] = {fromYears(10), fromYears(24), fromYears(600), fromYears(5), fromYears(10),
                                       100};
    for (int id = 0; id < kPresetCount; ++id) {
        run(id, Integrator::VelocityVerlet, tEnd[id]);
        run(id, Integrator::Euler, tEnd[id]);
    }
}
