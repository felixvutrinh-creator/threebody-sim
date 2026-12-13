#include "sim.h"

#include <algorithm>
#include <limits>

void Simulation::reset(const Bodies& b) {
    bodies = b;
    t = 0;
    steps = 0;
    lastDt = 0;
    computeAcc();
    E0 = energy();
}

void Simulation::refresh() { computeAcc(); }

void Simulation::computeAcc() {
    for (auto& a : acc) a = {};
    for (int i = 0; i < 3; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            const Vec3 d = bodies[j].pos - bodies[i].pos;
            const double r2 = dot(d, d);
            const double inv = params.G / (r2 * std::sqrt(r2));
            acc[i] += d * (bodies[j].m * inv);
            acc[j] -= d * (bodies[i].m * inv);
        }
    }
}

double Simulation::adaptiveDt() const {
    double dt = params.dtMax;
    for (int i = 0; i < 3; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            const Vec3 d = bodies[j].pos - bodies[i].pos;
            const double r = length(d);
            const double v = length(bodies[j].vel - bodies[i].vel);
            // Freifallzeit: wie schnell sich das Paar unter Gravitation nähert
            const double tFree = std::sqrt(r * r * r / (params.G * (bodies[i].m + bodies[j].m)));
            // Begegnungszeit: wie schnell das Paar mit aktueller Relativgeschwindigkeit den Abstand überbrückt
            const double tCross = v > 0 ? r / v : std::numeric_limits<double>::infinity();
            dt = std::min(dt, params.eta * std::min(tFree, tCross));
        }
    }
    return std::max(dt, params.dtMin);
}

void Simulation::step(double dt) {
    if (integrator == Integrator::VelocityVerlet) {
        // Kick-Drift-Kick: symplektisch und zeitumkehrbar (bei festem dt)
        for (int i = 0; i < 3; ++i) {
            bodies[i].vel += acc[i] * (0.5 * dt);
            bodies[i].pos += bodies[i].vel * dt;
        }
        computeAcc();
        for (int i = 0; i < 3; ++i) bodies[i].vel += acc[i] * (0.5 * dt);
    } else {
        // Expliziter Euler: alles aus dem alten Zustand, erste Ordnung
        for (int i = 0; i < 3; ++i) {
            const Vec3 vOld = bodies[i].vel;
            bodies[i].vel += acc[i] * dt;
            bodies[i].pos += vOld * dt;
        }
        computeAcc();
    }
    t += dt;
    lastDt = dt;
    ++steps;
}

bool Simulation::advanceTo(double target, int maxSteps) {
    for (int n = 0; t < target; ++n) {
        if (n >= maxSteps) return false;
        const double remaining = target - t;
        const double dt = adaptiveDt();
        if (dt >= remaining) {
            step(remaining);
            t = target;  // Rundungsfehler beim letzten Teilschritt vermeiden
        } else {
            step(dt);
        }
    }
    return true;
}

double Simulation::kineticEnergy() const {
    double e = 0;
    for (const auto& b : bodies) e += 0.5 * b.m * dot(b.vel, b.vel);
    return e;
}

double Simulation::potentialEnergy() const {
    double e = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = i + 1; j < 3; ++j)
            e -= params.G * bodies[i].m * bodies[j].m / length(bodies[j].pos - bodies[i].pos);
    return e;
}

Vec3 Simulation::centerOfMass() const {
    Vec3 c;
    double m = 0;
    for (const auto& b : bodies) { c += b.pos * b.m; m += b.m; }
    return c / m;
}

double positionDistance(const Simulation& a, const Simulation& b) {
    double s = 0;
    for (int i = 0; i < 3; ++i) {
        const Vec3 d = a.bodies[i].pos - b.bodies[i].pos;
        s += dot(d, d);
    }
    return std::sqrt(s);
}

void toCenterOfMassFrame(Bodies& b) {
    Vec3 p, v;
    double m = 0;
    for (const auto& x : b) { p += x.pos * x.m; v += x.vel * x.m; m += x.m; }
    p = p / m;
    v = v / m;
    for (auto& x : b) { x.pos -= p; x.vel -= v; }
}

Preset makePreset(int id) {
    Preset p;
    const double G = 1.0;
    switch (id) {
    default:
    case 0: {
        // Chenciner & Montgomery (2000), Anfangswerte nach Simó
        p.name = "Figure-8";
        p.info = "Chenciner-Montgomery: drei gleiche Massen auf einer Acht";
        const Vec3 x1{-0.97000436, 0.24308753, 0};
        const Vec3 v3{-0.93240737, -0.86473146, 0};
        p.bodies[0] = {1, x1, v3 * -0.5};
        p.bodies[1] = {1, -x1, v3 * -0.5};
        p.bodies[2] = {1, {0, 0, 0}, v3};
        p.timeScale = 1.0;
        p.viewDistance = 3.2;
        p.radiusScale = 0.07;
        break;
    }
    case 1: {
        // Gleichseitiges Dreieck, starre Rotation. Für drei gleiche Massen ist die
        // Lagrange-Lösung instabil (Routh-Kriterium) – eine winzige Störung wächst exponentiell.
        p.name = "Lagrange-Dreieck";
        p.info = "Instabiles Gleichgewicht, Stoerung 1e-6 waechst exponentiell";
        const double m = 1, R = 1;
        const double v = std::sqrt(G * m / (std::sqrt(3.0) * R));
        const double pi = 3.14159265358979323846;
        for (int i = 0; i < 3; ++i) {
            const double a = pi / 2 + i * 2 * pi / 3;
            p.bodies[i] = {m, {R * std::cos(a), R * std::sin(a), 0}, {-v * std::sin(a), v * std::cos(a), 0}};
        }
        p.bodies[0].pos.x += 1e-6;  // minimale Störung in der Ebene
        p.bodies[1].vel.z += 1e-6;  // und senkrecht dazu, damit es danach in 3D zerfällt
        p.timeScale = 2.5;
        p.viewDistance = 4.0;
        p.radiusScale = 0.07;
        break;
    }
    case 2: {
        // Skaliert: Erde 3 % der Sonnenmasse, Mond bei ~1/3 des Hill-Radius
        // (r_H = a·(m_E/3M)^(1/3) ≈ 0.22), Mondbahn um 5° geneigt.
        p.name = "Sonne-Erde-Mond";
        p.info = "Hierarchisch: Mond bleibt im Hill-Radius der Erde gebunden";
        const double mS = 1.0, mE = 0.03, mM = 0.001;
        const double a = 1.0, d = 0.07;
        const double incl = 5.0 * 3.14159265358979323846 / 180.0;
        const Vec3 baryPos{a, 0, 0};
        const Vec3 baryVel{0, std::sqrt(G * (mS + mE + mM) / a), 0};
        const double vRel = std::sqrt(G * (mE + mM) / d);
        const Vec3 relPos{d, 0, 0};
        const Vec3 relVel{0, vRel * std::cos(incl), vRel * std::sin(incl)};
        const double mEM = mE + mM;
        p.bodies[0] = {mS, {0, 0, 0}, {0, 0, 0}};
        p.bodies[1] = {mE, baryPos - relPos * (mM / mEM), baryVel - relVel * (mM / mEM)};
        p.bodies[2] = {mM, baryPos + relPos * (mE / mEM), baryVel + relVel * (mE / mEM)};
        p.timeScale = 1.0;
        p.viewDistance = 3.0;
        p.radiusScale = 0.08;
        break;
    }
    case 3: {
        // Burrau (1913): Massen 3, 4, 5 in den Ecken eines 3-4-5-Dreiecks, aus der Ruhe.
        p.name = "Pythagoreisch";
        p.info = "Burrau: Massen 3/4/5 aus der Ruhe, enge Begegnungen, Auswurf";
        p.bodies[0] = {3, {1, 3, 0}, {0, 0, 0}};
        p.bodies[1] = {4, {-2, -1, 0}, {0, 0, 0}};
        p.bodies[2] = {5, {1, -1, 0}, {0, 0, 0}};
        p.timeScale = 2.0;
        p.viewDistance = 9.0;
        p.radiusScale = 0.08;
        break;
    }
    }
    toCenterOfMassFrame(p.bodies);
    return p;
}
