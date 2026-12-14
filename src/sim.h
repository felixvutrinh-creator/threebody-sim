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

// ---------------------------------------------------------------------------
// Astronomische Einheiten
// Mit G = 1, Masse in Sonnenmassen und Länge in AE ist die Zeiteinheit
// sqrt(AE³ / (G·M_Sonne)) = 1 Jahr / 2π und die Geschwindigkeitseinheit 2π AE/Jahr.
// ---------------------------------------------------------------------------
namespace units {
constexpr double kPi = 3.14159265358979323846;
constexpr double kDaysPerYear = 365.25;
constexpr double kKmPerAU = 149597870.7;
constexpr double kKmPerSecond = 29.78469;     // Geschwindigkeitseinheit in km/s
constexpr double kEarthMass = 3.003489e-6;    // in Sonnenmassen
constexpr double kJupiterMass = 9.547919e-4;  // in Sonnenmassen
inline double years(double t) { return t / (2 * kPi); }
inline double days(double t) { return years(t) * kDaysPerYear; }
inline double fromYears(double y) { return y * 2 * kPi; }
inline double fromDays(double d) { return fromYears(d / kDaysPerYear); }
}  // namespace units

// Zweikörper-Bahnelemente der Relativbewegung (Kepler-Ellipse oder Hyperbel)
struct OrbitElements {
    bool bound = false;  // Gesamtenergie negativ -> Ellipse
    double a = 0;        // große Halbachse (nur gebunden)
    double e = 0;        // Exzentrizität
    double period = 0;   // Umlaufzeit (nur gebunden)
    double vInf = 0;     // Restgeschwindigkeit im Unendlichen (nur ungebunden)
    double r = 0;        // aktueller Abstand
    bool receding = false;  // Abstand wächst gerade
};
OrbitElements orbitElements(const Vec3& dr, const Vec3& dv, double mu);

// Erkennt ein hierarchisches System: inneres Paar + dritter Körper auf einer äußeren Bahn.
struct Hierarchy {
    bool hasPair = false;       // es gibt ein gebundenes Paar
    bool hierarchical = false;  // äußere Bahn deutlich weiter als die innere
    int i = 0, j = 1, k = 2;    // inneres Paar (i, j), dritter Körper k
    OrbitElements inner, outer;
    bool escaping = false;      // k ist ungebunden und entfernt sich
};
Hierarchy analyzeHierarchy(const Bodies& b, double G = 1.0);

enum class BodyKind { Star, Planet, Moon, Asteroid };

struct Preset {
    std::string name;
    Bodies bodies{};
    std::array<std::string, 3> names{"A", "B", "C"};
    std::array<BodyKind, 3> kinds{BodyKind::Star, BodyKind::Star, BodyKind::Star};
    double timeScale = 1;          // Simulationszeit pro Sekunde bei Zeitraffer 1x
    double viewDistance = 4;       // Startabstand der Kamera (AE)
    int refA = 0, refB = 1;        // Paar, das das mitrotierende Bezugssystem festlegt
    bool corotatingDefault = false;
};

constexpr int kPresetCount = 6;
Preset makePreset(int id);  // id in [0, kPresetCount)

// Verschiebt in das Schwerpunktsystem (Schwerpunkt ruht im Ursprung).
void toCenterOfMassFrame(Bodies& b);
