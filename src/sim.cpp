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

OrbitElements orbitElements(const Vec3& dr, const Vec3& dv, double mu) {
    OrbitElements o;
    o.r = length(dr);
    const double v2 = dot(dv, dv);
    const double rv = dot(dr, dv);
    o.receding = rv > 0;
    const double energy = 0.5 * v2 - mu / o.r;  // spezifische Bahnenergie
    // Exzentrizitätsvektor: ((v² − μ/r)·r − (r·v)·v) / μ
    const Vec3 ev = (dr * (v2 - mu / o.r) - dv * rv) / mu;
    o.e = length(ev);
    o.bound = energy < 0;
    if (o.bound) {
        o.a = -mu / (2 * energy);
        o.period = 2 * units::kPi * std::sqrt(o.a * o.a * o.a / mu);
    } else {
        o.vInf = std::sqrt(2 * energy);
    }
    return o;
}

Hierarchy analyzeHierarchy(const Bodies& b, double G) {
    Hierarchy h;
    double bestA = 1e300;
    for (int i = 0; i < 3; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            const OrbitElements o = orbitElements(b[j].pos - b[i].pos, b[j].vel - b[i].vel, G * (b[i].m + b[j].m));
            if (o.bound && o.a < bestA) {
                bestA = o.a;
                h.hasPair = true;
                h.i = i;
                h.j = j;
                h.k = 3 - i - j;
                h.inner = o;
            }
        }
    }
    if (!h.hasPair) return h;

    // Dritter Körper relativ zum Schwerpunkt des inneren Paares
    const Body &bi = b[h.i], &bj = b[h.j], &bk = b[h.k];
    const double mij = bi.m + bj.m;
    const Vec3 c = (bi.pos * bi.m + bj.pos * bj.m) / mij;
    const Vec3 vc = (bi.vel * bi.m + bj.vel * bj.m) / mij;
    h.outer = orbitElements(bk.pos - c, bk.vel - vc, G * (mij + bk.m));
    const double innerApo = h.inner.a * (1 + h.inner.e);
    if (h.outer.bound)
        h.hierarchical = h.outer.a * (1 - h.outer.e) > 2.5 * innerApo;
    else
        h.hierarchical = h.outer.r > 3 * innerApo;
    h.escaping = !h.outer.bound && h.outer.receding && h.outer.r > 3 * innerApo;
    return h;
}

namespace {
// Doppelsystem im Perizentrum, Schwerpunkt im Ursprung. Bahn in der xy-Ebene.
void makeBinary(Body& b1, Body& b2, double m1, double m2, double a, double e, double G = 1.0) {
    const double mu = G * (m1 + m2);
    const double r = a * (1 - e);
    const double v = std::sqrt(mu * (1 + e) / r);
    const Vec3 dr{r, 0, 0}, dv{0, v, 0};
    b1 = {m1, dr * (-m2 / (m1 + m2)), dv * (-m2 / (m1 + m2))};
    b2 = {m2, dr * (m1 / (m1 + m2)), dv * (m1 / (m1 + m2))};
}

Vec3 rotateZ(const Vec3& p, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return {c * p.x - s * p.y, s * p.x + c * p.y, p.z};
}
}  // namespace

Preset makePreset(int id) {
    using namespace units;
    Preset p;
    const double G = 1.0;
    switch (id) {
    default:
    case 0: {
        // Chenciner & Montgomery (2000), Anfangswerte nach Simó. Drei Sonnen, Abstände ~1 AE.
        p.name = "Figure-8";
        const Vec3 x1{-0.97000436, 0.24308753, 0};
        const Vec3 v3{-0.93240737, -0.86473146, 0};
        p.bodies[0] = {1, x1, v3 * -0.5};
        p.bodies[1] = {1, -x1, v3 * -0.5};
        p.bodies[2] = {1, {0, 0, 0}, v3};
        p.timeScale = 1.0;
        p.viewDistance = 3.2;
        break;
    }
    case 1: {
        // Gleichseitiges Dreieck aus drei Sonnen in starrer Rotation. Für gleiche Massen ist die
        // Lagrange-Lösung instabil (Routh-Kriterium) – eine winzige Störung wächst exponentiell.
        p.name = "Lagrange-Dreieck";
        const double m = 1, R = 1;
        const double v = std::sqrt(G * m / (std::sqrt(3.0) * R));
        for (int i = 0; i < 3; ++i) {
            const double a = kPi / 2 + i * 2 * kPi / 3;
            p.bodies[i] = {m, {R * std::cos(a), R * std::sin(a), 0}, {-v * std::sin(a), v * std::cos(a), 0}};
        }
        p.bodies[0].pos.x += 1e-6;  // minimale Störung in der Ebene
        p.bodies[1].vel.z += 1e-6;  // und senkrecht dazu, damit es danach in 3D zerfällt
        p.timeScale = 2.5;
        p.viewDistance = 4.0;
        p.corotatingDefault = true;
        break;
    }
    case 2: {
        // Sonne, Jupiter und ein Trojaner-Asteroid nahe L4 (60° vor Jupiter).
        // Massenverhältnis 1:1000 < 1:25 (Routh) -> stabil: der Asteroid pendelt um L4.
        p.name = "Jupiter-Trojaner";
        const double mS = 1.0, mJ = kJupiterMass, mT = 1e-12, a = 5.2026;
        const double w = std::sqrt(G * (mS + mJ) / (a * a * a));
        const Vec3 sun{0, 0, 0}, jup{a, 0, 0};
        const Vec3 troj = rotateZ(jup, (60.0 + 7.0) * kPi / 180.0);  // 7° neben L4 -> sichtbares Pendeln
        const Vec3 bary = jup * (mJ / (mS + mJ));
        auto vel = [&](const Vec3& q) { const Vec3 d = q - bary; return Vec3{-w * d.y, w * d.x, 0}; };
        p.bodies[0] = {mS, sun, vel(sun)};
        p.bodies[1] = {mJ, jup, vel(jup)};
        p.bodies[2] = {mT, troj, vel(troj)};
        p.names = {"Sonne", "Jupiter", "Trojaner"};
        p.kinds = {BodyKind::Star, BodyKind::Planet, BodyKind::Asteroid};
        p.timeScale = 40.0;
        p.viewDistance = 17.0;
        p.corotatingDefault = true;
        break;
    }
    case 3: {
        // Echte Massen und Abstände: Erde 1/333.000 der Sonne, Mond 384.400 km, Bahn 5,1° geneigt.
        p.name = "Sonne-Erde-Mond";
        const double mS = 1.0, mE = kEarthMass, mM = kEarthMass / 81.30;
        const double a = 1.0, d = 384400.0 / kKmPerAU;
        const double incl = 5.14 * kPi / 180.0;
        const Vec3 baryPos{a, 0, 0};
        const Vec3 baryVel{0, std::sqrt(G * (mS + mE + mM) / a), 0};
        const double vRel = std::sqrt(G * (mE + mM) / d);
        const Vec3 relPos{d, 0, 0};
        const Vec3 relVel{0, vRel * std::cos(incl), vRel * std::sin(incl)};
        const double mEM = mE + mM;
        p.bodies[0] = {mS, {0, 0, 0}, {0, 0, 0}};
        p.bodies[1] = {mE, baryPos - relPos * (mM / mEM), baryVel - relVel * (mM / mEM)};
        p.bodies[2] = {mM, baryPos + relPos * (mE / mEM), baryVel + relVel * (mE / mEM)};
        p.names = {"Sonne", "Erde", "Mond"};
        p.kinds = {BodyKind::Star, BodyKind::Planet, BodyKind::Moon};
        p.timeScale = 0.6;
        p.viewDistance = 2.6;
        break;
    }
    case 4: {
        // Kepler-16 (Doyle et al. 2011): zwei Sterne, ein Planet umkreist beide ("Tatooine").
        p.name = "Kepler-16";
        const double mA = 0.6897, mB = 0.20255, mP = 0.333 * kJupiterMass;
        makeBinary(p.bodies[0], p.bodies[1], mA, mB, 0.22431, 0.15944);
        const double ap = 0.7048;
        const double vp = std::sqrt(G * (mA + mB + mP) / ap);
        p.bodies[2] = {mP, rotateZ({ap, 0, 0}, 2.0), rotateZ({0, vp, 0}, 2.0)};
        p.names = {"Kepler-16 A", "Kepler-16 B", "Kepler-16 b"};
        p.kinds = {BodyKind::Star, BodyKind::Star, BodyKind::Planet};
        p.timeScale = 0.6;
        p.viewDistance = 2.3;
        break;
    }
    case 5: {
        // Burrau (1913): 3, 4 und 5 Sonnenmassen in den Ecken eines 3-4-5-Dreiecks, aus der Ruhe.
        p.name = "Pythagoreisch";
        p.bodies[0] = {3, {1, 3, 0}, {0, 0, 0}};
        p.bodies[1] = {4, {-2, -1, 0}, {0, 0, 0}};
        p.bodies[2] = {5, {1, -1, 0}, {0, 0, 0}};
        p.timeScale = 2.0;
        p.viewDistance = 9.0;
        break;
    }
    }
    toCenterOfMassFrame(p.bodies);
    return p;
}
