// sim.h – Physik des Dreikörperproblems, ohne jede Grafik-Abhängigkeit.
// Einheiten: G = 1, alles in double.
#pragma once

#include <array>
#include <cmath>
#include <string>

struct Vec3 {
    double x = 0, y = 0, z = 0;

    Vec3() = default;
    constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(double s) { x *= s; y *= s; z *= s; return *this; }
};

inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double length(const Vec3& a) { return std::sqrt(dot(a, a)); }

struct Body {
    double m = 1;
    Vec3 pos;
    Vec3 vel;
};

using Bodies = std::array<Body, 3>;

enum class Integrator { VelocityVerlet, Euler };

inline const char* integratorName(Integrator i) {
    return i == Integrator::VelocityVerlet ? "Velocity Verlet" : "Expliziter Euler";
}

struct SimParams {
    double G = 1.0;
    double eta = 0.001;    // Genauigkeitsfaktor für den adaptiven Zeitschritt
    double dtMin = 1e-10;  // Untergrenze (verhindert Stillstand bei Fast-Kollisionen)
    double dtMax = 0.01;   // Obergrenze (glatte Bahnen auch bei großen Abständen)
};

class Simulation {
public:
    Bodies bodies{};
    double t = 0;
    Integrator integrator = Integrator::VelocityVerlet;
    SimParams params;

    double E0 = 0;          // Energie beim Reset
    double lastDt = 0;      // zuletzt verwendeter Zeitschritt
    long long steps = 0;    // Gesamtzahl Integrationsschritte

    // Setzt den Zustand neu und merkt sich die Anfangsenergie.
    void reset(const Bodies& b);
    // Nach manuellen Änderungen an bodies aufrufen (berechnet Beschleunigungen neu).
    void refresh();

    // Integriert bis zur Zeit target, höchstens maxSteps Schritte.
    // Gibt false zurück, wenn das Schrittbudget vorher erschöpft war.
    bool advanceTo(double target, int maxSteps);

    // Ein einzelner Schritt mit festem dt.
    void step(double dt);

    // Zeitschritt aus Freifallzeit und Begegnungszeit des engsten Paares.
    double adaptiveDt() const;

    double kineticEnergy() const;
    double potentialEnergy() const;
    double energy() const { return kineticEnergy() + potentialEnergy(); }
    double relEnergyError() const { return std::abs((energy() - E0) / E0); }

    Vec3 centerOfMass() const;

private:
    std::array<Vec3, 3> acc{};
    void computeAcc();
};

// Wurzel der Summe der quadrierten Positionsabstände aller Körper.
double positionDistance(const Simulation& a, const Simulation& b);

struct Preset {
    std::string name;
    std::string info;
    Bodies bodies{};
    double timeScale = 1;     // Simulationszeit pro Sekunde bei Zeitraffer 1x
    double viewDistance = 4;  // Startabstand der Kamera
    double radiusScale = 0.06;// Darstellungsradius = radiusScale * cbrt(m)
};

constexpr int kPresetCount = 4;
Preset makePreset(int id);  // id in [0, kPresetCount)

// Verschiebt in das Schwerpunktsystem (Schwerpunkt ruht im Ursprung).
void toCenterOfMassFrame(Bodies& b);
