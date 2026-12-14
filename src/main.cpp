// main.cpp – raylib-Visualisierung des Dreikörperproblems als astrophysikalisches Lern-Werkzeug.
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "sim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>  // nur für den Klick-Callback (siehe installClickLatch)

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

// Eingebettete Schriften (siehe cmake/EmbedFile.cmake)
extern const unsigned char kFontRegular[];
extern const unsigned int kFontRegular_size;
extern const unsigned char kFontSemibold[];
extern const unsigned int kFontSemibold_size;

namespace {

using namespace units;

// ---------------------------------------------------------------------------
// Konstanten
// ---------------------------------------------------------------------------
constexpr int kTrailCapacity = 4000;
constexpr int kChunksPerFrame = 12;          // Unterteilung pro Frame -> glatte Spuren bei schnellen Vorbeiflügen
constexpr int kStepBudgetPerFrame = 240000;  // max. Integrationsschritte pro Simulation und Frame
constexpr double kChaosPerturbation = 1e-6;  // AE, also rund 150 km
constexpr int kChaosHistory = 360;
constexpr int kPotentialGrid = 96;

// Farben der Oberfläche
const Color kPanelBg{11, 13, 21, 214};
const Color kPanelBorder{255, 255, 255, 18};
const Color kText{232, 234, 240, 255};
const Color kMuted{140, 148, 168, 255};
const Color kAccent{226, 176, 96, 255};
const Color kAccentText{250, 228, 186, 255};
const Color kGood{120, 214, 160, 255};
const Color kWarn{236, 196, 100, 255};
const Color kBad{240, 118, 104, 255};

// Physik-Ebene xy -> Render-Ebene xz (y zeigt nach oben). Eigentliche Drehung, keine Spiegelung.
Vector3 toRender(const Vec3& p) { return {(float)p.x, (float)p.z, (float)-p.y}; }

Vec3 rotateZ(const Vec3& p, double a) {
    const double c = std::cos(a), s = std::sin(a);
    return {c * p.x - s * p.y, s * p.x + c * p.y, p.z};
}

Color lerpColor(Color a, Color b, float t) {
    return {(unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t),
            (unsigned char)(a.b + (b.b - a.b) * t), (unsigned char)(a.a + (b.a - a.a) * t)};
}

// ---------------------------------------------------------------------------
// Shader
// Desktop: GLSL 330 (OpenGL 3.3). Web: GLSL ES 100 (WebGL 1). Die Rümpfe sind gleich.
// ---------------------------------------------------------------------------
#if defined(__EMSCRIPTEN__)
const char* kVSHeader = "#version 100\n#define IN attribute\n#define OUT varying\n";
const char* kFSHeader = "#version 100\nprecision mediump float;\n#define IN varying\n#define FRAG_OUT gl_FragColor\n";
#else
const char* kVSHeader = "#version 330\n#define IN in\n#define OUT out\n";
const char* kFSHeader = "#version 330\n#define IN in\nout vec4 fragOut;\n#define FRAG_OUT fragOut\n";
#endif

const char* kSphereVS = R"(
IN vec3 vertexPosition;
IN vec3 vertexNormal;
uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;
OUT vec3 fragPos;
OUT vec3 fragNormal;
void main() {
    fragPos = vec3(matModel * vec4(vertexPosition, 1.0));
    fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
    gl_Position = mvp * vec4(vertexPosition, 1.0);
})";

// Stern: selbstleuchtend, heißer weißer Kern, zum Rand hin farbig (Randverdunkelung umgekehrt gedacht)
const char* kStarFS = R"(
IN vec3 fragPos;
IN vec3 fragNormal;
uniform vec4 colDiffuse;
uniform vec3 viewPos;
void main() {
    vec3 V = normalize(viewPos - fragPos);
    float f = max(dot(normalize(fragNormal), V), 0.0);
    vec3 c = mix(colDiffuse.rgb, vec3(1.0), pow(f, 2.0) * 0.85);
    FRAG_OUT = vec4(c, colDiffuse.a);
})";

// Planet/Mond: von einem Stern beleuchtet, Tag-Nacht-Grenze und schwacher Atmosphärensaum
const char* kPlanetFS = R"(
IN vec3 fragPos;
IN vec3 fragNormal;
uniform vec4 colDiffuse;
uniform vec3 viewPos;
uniform vec3 lightPos;
void main() {
    vec3 N = normalize(fragNormal);
    vec3 L = normalize(lightPos - fragPos);
    vec3 V = normalize(viewPos - fragPos);
    float diff = max(dot(N, L), 0.0);
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    vec3 c = colDiffuse.rgb * (0.05 + 0.95 * diff) + colDiffuse.rgb * rim * 0.4 * (0.25 + 0.75 * diff);
    FRAG_OUT = vec4(c, colDiffuse.a);
})";

// ---------------------------------------------------------------------------
// Zahlen verständlich formatieren (deutsches Komma, Hochzahlen, passende Einheiten)
// ---------------------------------------------------------------------------
std::string germanComma(std::string s) {
    for (char& c : s) if (c == '.') c = ',';
    return s;
}

std::string superscript(int n) {
    static const char* digits[] = {"⁰", "¹", "²", "³", "⁴", "⁵", "⁶", "⁷", "⁸", "⁹"};
    std::string s = n < 0 ? "⁻" : "";
    for (char c : std::to_string(std::abs(n))) s += digits[c - '0'];
    return s;
}

std::string sci(double v, int decimals = 1) {
    if (v == 0) return "0";
    const int e = (int)std::floor(std::log10(std::abs(v)));
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v / std::pow(10.0, e));
    return germanComma(buf) + " · 10" + superscript(e);
}

std::string fixed(double v, int decimals) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return germanComma(buf);
}

// Ganze Zahl mit Tausenderpunkten: 384.400
std::string grouped(double v) {
    std::string s = std::to_string(std::abs(std::llround(v)));
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ".");
    return (v < 0 ? "-" : "") + s;
}

// Drei gültige Stellen, große Zahlen gruppiert, sehr kleine mit Hochzahl
std::string readable(double v) {
    const double a = std::abs(v);
    if (a == 0) return "0";
    if (a >= 1000) return grouped(v);
    if (a >= 1e-4) return fixed(v, std::clamp(2 - (int)std::floor(std::log10(a)), 0, 6));
    return sci(v);
}

std::string percent(double fraction) {
    const double p = fraction * 100.0;
    if (p == 0) return "0 %";
    if (p >= 1e-7) return fixed(p, std::clamp(1 - (int)std::floor(std::log10(p)), 0, 9)) + " %";
    return sci(p) + " %";
}

std::string duration(double t) {
    const double y = std::abs(years(t)), d = y * kDaysPerYear, h = d * 24, m = h * 60, s = m * 60;
    if (y >= 2) return readable(y) + " Jahre";
    if (d >= 2) return readable(d) + " Tage";
    if (h >= 2) return readable(h) + " Stunden";
    if (m >= 2) return readable(m) + " Minuten";
    return readable(s) + " Sekunden";
}

std::string distance(double au) {
    if (au < 0.01) {
        const double km = au * kKmPerAU;
        return (km >= 1e6 ? fixed(km / 1e6, 1) + " Mio. km" : readable(km) + " km");
    }
    return readable(au) + " AE";
}

std::string speed(double v) {
    const double kms = v * kKmPerSecond;
    if (kms < 1) return readable(kms * 1000) + " m/s";
    return readable(kms) + " km/s";
}

// ---------------------------------------------------------------------------
// Astrophysik für die Darstellung: Temperatur, Spektralklasse, Farbe
// ---------------------------------------------------------------------------
// Hauptreihe grob: L ~ M^3.5, R ~ M^0.8  =>  T ~ M^0.5
double starTemperature(double mSun) { return std::clamp(5778.0 * std::sqrt(mSun), 2600.0, 40000.0); }

const char* spectralClass(double T) {
    if (T >= 30000) return "O";
    if (T >= 10000) return "B";
    if (T >= 7500) return "A";
    if (T >= 6000) return "F";
    if (T >= 5200) return "G";
    if (T >= 3700) return "K";
    return "M";
}

// Schwarzkörperfarbe (Näherung nach Tanner Helland), etwas gesättigter für den Bildschirm
Color blackbody(double T) {
    const double t = T / 100.0;
    double r, g, b;
    if (t <= 66) {
        r = 255;
        g = 99.4708025861 * std::log(t) - 161.1195681661;
        b = t <= 19 ? 0 : 138.5177312231 * std::log(t - 10) - 305.0447927307;
    } else {
        r = 329.698727446 * std::pow(t - 60, -0.1332047592);
        g = 288.1221695283 * std::pow(t - 60, -0.0755148492);
        b = 255;
    }
    const double gray = (r + g + b) / 3;
    auto sat = [&](double c) { return (unsigned char)std::clamp(gray + (c - gray) * 1.7, 0.0, 255.0); };
    return {sat(r), sat(g), sat(b), 255};
}

struct Look {
    Color body;   // Farbe der Kugel
    Color trail;  // Farbe von Spur und Beschriftung
    float size;   // relative Darstellungsgröße
    bool star;
};

std::array<Look, 3> makeLooks(const Preset& p) {
    static const Color palette[3] = {{255, 190, 110, 255}, {120, 214, 236, 255}, {244, 140, 182, 255}};
    std::array<Look, 3> looks{};
    double maxStar = 0;
    bool allStars = true;
    for (int i = 0; i < 3; ++i) {
        if (p.kinds[i] == BodyKind::Star) maxStar = std::max(maxStar, p.bodies[i].m);
        else allStars = false;
    }
    for (int i = 0; i < 3; ++i) {
        const double m = p.bodies[i].m;
        Look& l = looks[i];
        switch (p.kinds[i]) {
        case BodyKind::Star: {
            l.star = true;
            l.body = blackbody(starTemperature(m));
            l.size = (float)std::clamp(std::cbrt(m / maxStar), 0.5, 1.0);
            // Bei lauter ähnlichen Sternen die Farben leicht unterscheiden, sonst verwechselt man sie
            if (allStars) l.body = lerpColor(l.body, palette[i], 0.35f);
            l.trail = allStars ? palette[i] : l.body;
            break;
        }
        case BodyKind::Planet:
            l.body = m > 1e-4 ? Color{222, 186, 140, 255} : Color{90, 150, 250, 255};  // Gasriese / Erde
            l.size = m > 1e-4 ? 0.5f : 0.38f;
            l.trail = m > 1e-4 ? Color{226, 196, 150, 255} : Color{110, 170, 255, 255};
            break;
        case BodyKind::Moon:
            l.body = {196, 196, 206, 255};
            l.size = 0.26f;
            l.trail = {200, 200, 215, 255};
            break;
        case BodyKind::Asteroid:
            l.body = {214, 204, 188, 255};
            l.size = 0.36f;
            l.trail = {196, 204, 220, 255};
            break;
        }
    }
    return looks;
}

std::string bodyDescription(const Preset& p, int i) {
    const double m = p.bodies[i].m;
    switch (p.kinds[i]) {
    case BodyKind::Star: {
        const double T = starTemperature(m);
        return std::string(spectralClass(T)) + "-Stern · " + grouped(std::round(T / 100) * 100) + " K · " +
               readable(m) + (m == 1 ? " Sonnenmasse" : " Sonnenmassen");
    }
    case BodyKind::Planet:
        if (m > 0.1 * kJupiterMass) return "Gasriese · " + readable(m / kJupiterMass) + " Jupitermassen";
        return "Gesteinsplanet · " + readable(m / kEarthMass) + " Erdmasse";
    case BodyKind::Moon: return "Mond · " + readable(m / kEarthMass) + " Erdmassen";
    case BodyKind::Asteroid: return "Asteroid · praktisch masselos (Testkörper)";
    }
    return "";
}

// ---------------------------------------------------------------------------
// Erklärtexte
// ---------------------------------------------------------------------------
const char* kIntro =
    "Drei Himmelskörper ziehen sich gegenseitig an. Für zwei gibt es eine fertige Formel "
    "(Keplers Ellipsen), für drei nicht. Das Programm rechnet die Bewegung deshalb in winzigen "
    "Zeitschritten aus, in echten Einheiten: Sonnenmassen, Astronomische Einheiten (AE) und Jahre.";

const char* kViewHelp =
    "Das Gitter unter der Bahnebene zeigt das Gravitationspotential: Je tiefer die Mulde, desto "
    "stärker zieht dort die Schwerkraft. Die Linien darauf sind Höhenlinien.\n"
    "In der mitrotierenden Ansicht dreht sich die Kamera mit dem Hauptpaar mit. Dann kommt die "
    "Fliehkraft hinzu, und es erscheinen die fünf Lagrange-Punkte L1 bis L5, an denen sich alle "
    "Kräfte ausgleichen.";

struct PresetText {
    const char* what;
    const char* tryThis;
};

PresetText presetText(int id) {
    switch (id) {
    case 1:
        return {"Drei gleiche Sonnen an den Ecken eines gleichseitigen Dreiecks kreisen gemeinsam, als wäre "
                "das Dreieck starr (Lagrange, 1772). Weil die Ansicht mitrotiert, steht das Dreieck still. "
                "Bei drei gleichen Massen ist dieses Gleichgewicht aber instabil: Ein Stern wurde um ein "
                "Millionstel AE verschoben (rund 150 km), und diese Abweichung wächst mit jedem Umlauf.",
                "Warte einige Umläufe: Das Dreieck beginnt zu wackeln und bricht auseinander. Meist bildet sich "
                "ein enges Sternpaar, und der dritte Stern wird hinausgeschleudert (siehe Bahnanalyse rechts). "
                "Schalte \"Mitrotierend\" aus, um die Bewegung von außen zu sehen."};
    case 2:
        return {"Sonne, Jupiter und ein Asteroid, der 60° vor Jupiter auf derselben Bahn läuft, am Lagrange-"
                "Punkt L4. Weil die Sonne rund tausendmal schwerer ist als Jupiter, ist dieser Punkt stabil: "
                "Der Asteroid pendelt um L4, statt davonzudriften. Über 10.000 solcher Trojaner sind bekannt, "
                "die NASA-Sonde Lucy ist seit 2021 zu ihnen unterwegs.",
                "Die Ansicht dreht mit Jupiter mit. So sieht man die Kaulquappen-Bahn, auf der der Asteroid um "
                "L4 pendelt; ein Zyklus dauert rund 150 Jahre. In der Potential-Landschaft sind L4 und L5 flache "
                "Kuppen. Vergleiche mit dem Lagrange-Dreieck aus drei gleichen Sonnen: Dort ist dieselbe "
                "Anordnung instabil."};
    case 3:
        return {"Echte Massen und Abstände: Die Erde hat nur ein Dreihundertdreißigtausendstel der Sonnenmasse, "
                "der Mond kreist in 384.400 km Abstand. Aus der Ferne verschmelzen Erde und Mond zu einem Punkt. "
                "Die Sonne zieht den Mond etwa doppelt so stark an wie die Erde. Deshalb ist die Mondbahn um die "
                "Sonne nie nach außen gekrümmt, sie schlängelt sich nur leicht.",
                "Klicke auf \"Kamera folgt\", bis die Erde gewählt ist, und zoome mit dem Mausrad weit hinein: "
                "Der Mond läuft in 27,3 Tagen um die Erde. Mit Euler wächst die Mondbahn jeden Monat, nach "
                "einigen Jahren reißt sich der Mond los. Das ist ein Rechenfehler, keine Physik."};
    case 4:
        return {"Der erste entdeckte Planet, der zwei Sonnen umkreist (Kepler-Weltraumteleskop, 2011), "
                "wie Tatooine aus Star Wars. Ein orangefarbener K-Stern und ein kleiner roter M-Zwerg umrunden "
                "sich alle 41 Tage. Der Planet, etwa so schwer wie Saturn, braucht für eine Runde um beide "
                "229 Tage. Das System ist 245 Lichtjahre entfernt.",
                "Die Bahnanalyse rechts erkennt das enge Sternpaar und die weite Planetenbahn darum, mit denselben "
                "Umlaufzeiten, die das Teleskop gemessen hat. Mit Euler driften die Sterne auseinander, und nach "
                "einigen Jahren wird der Planet hinausgeworfen."};
    case 5:
        return {"Drei Sterne mit 3, 4 und 5 Sonnenmassen starten in Ruhe an den Ecken eines rechtwinkligen Dreiecks "
                "mit 3, 4 und 5 AE Seitenlänge (Burrau, 1913). Sie stürzen aufeinander zu, es folgen wilde, sehr "
                "enge Vorbeiflüge. Am Ende fliegt der leichteste Stern mit über 100 km/s davon, die beiden anderen "
                "bleiben als enges Paar zurück. So entstehen vermutlich auch echte Schnellläufer-Sterne in "
                "Sternhaufen.",
                "Achte auf den Rechenschritt rechts: Bei engen Begegnungen schrumpft er auf Sekunden. Der Chaos-"
                "Vergleich zeigt, dass schon 150 km Unterschied den Verlauf völlig verändern."};
    default:
        return {"Drei gleich schwere Sonnen jagen einander auf derselben Bahn in Form einer Acht; eine Runde "
                "dauert etwa ein Jahr. Die Lösung wurde 1993 am Computer entdeckt und 2000 mathematisch bewiesen. "
                "Gefunden hat man so ein System noch nie: Schätzungen zufolge gibt es davon höchstens eines pro "
                "Galaxie, vielleicht auch keines.",
                "Schalte den Chaos-Vergleich ein: Die Kopie bleibt lange dicht am Original, die Acht ist gutmütig. "
                "Wechsle dann auf Euler: Die Acht franst aus, weil sich die kleinen Fehler jedes Schritts "
                "aufsummieren."};
    }
}

// ---------------------------------------------------------------------------
// Spur als Ringpuffer
// ---------------------------------------------------------------------------
struct Trail {
    std::vector<Vector3> pts = std::vector<Vector3>(kTrailCapacity);
    int head = 0, count = 0;

    void clear() { head = count = 0; }
    const Vector3& at(int i) const { return pts[(head - count + i + kTrailCapacity) % kTrailCapacity]; }
    void push(Vector3 p, float minSpacing) {
        if (count > 0 && Vector3Distance(at(count - 1), p) < minSpacing) return;
        pts[head] = p;
        head = (head + 1) % kTrailCapacity;
        count = std::min(count + 1, kTrailCapacity);
    }
};

void drawTrail(const Trail& tr, Vector3 current, Color c, float alphaScale) {
    if (tr.count < 2) return;
    rlBegin(RL_LINES);
    for (int i = 0; i < tr.count; ++i) {
        const Vector3 a = tr.at(i);
        const Vector3 b = (i + 1 < tr.count) ? tr.at(i + 1) : current;
        const float fa = (float)i / tr.count, fb = (float)(i + 1) / tr.count;
        rlColor4ub(c.r, c.g, c.b, (unsigned char)(255 * alphaScale * fa * fa));
        rlVertex3f(a.x, a.y, a.z);
        rlColor4ub(c.r, c.g, c.b, (unsigned char)(255 * alphaScale * fb * fb));
        rlVertex3f(b.x, b.y, b.z);
    }
    rlEnd();
}

// ---------------------------------------------------------------------------
// Orbit-Kamera, die einem Ziel folgt
// ---------------------------------------------------------------------------
struct OrbitCamera {
    float yaw = 0.7f, pitch = 0.6f, dist = 4.0f;
    Vector3 target{0, 0, 0};
    Camera3D cam{};
    bool dragging = false;

    OrbitCamera() {
        cam.up = {0, 1, 0};
        cam.fovy = 45.0f;
        cam.projection = CAMERA_PERSPECTIVE;
    }

    void update(Vector3 desiredTarget, float dt, bool autoRotate, bool mouseOverUi, bool clicked) {
        // Nur drehen, wenn der Klick in der Szene begonnen hat (nicht auf einem Knopf)
        if (clicked || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) dragging = !mouseOverUi;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) dragging = false;
        if (dragging) {
            const Vector2 d = GetMouseDelta();
            yaw -= d.x * 0.006f;
            pitch = Clamp(pitch + d.y * 0.006f, -1.5f, 1.5f);
        }
        if (autoRotate) yaw += 0.08f * dt;
        const float wheel = mouseOverUi ? 0.0f : GetMouseWheelMove();
        if (wheel != 0) dist = Clamp(dist * powf(0.88f, wheel), 1e-4f, 400.0f);
        if (IsKeyDown(KEY_PAGE_UP)) dist = Clamp(dist * powf(0.3f, dt), 1e-4f, 400.0f);
        if (IsKeyDown(KEY_PAGE_DOWN)) dist = Clamp(dist * powf(3.0f, dt), 1e-4f, 400.0f);

        // Weich dem Ziel folgen (unabhängig von der Bildrate)
        target = Vector3Lerp(target, desiredTarget, 1.0f - expf(-10.0f * dt));
        cam.target = target;
        cam.position = Vector3Add(target, {dist * cosf(pitch) * sinf(yaw), dist * sinf(pitch),
                                           dist * cosf(pitch) * cosf(yaw)});
    }
};

// ---------------------------------------------------------------------------
// Texturen
// ---------------------------------------------------------------------------
Texture2D finishTexture(Image img) {
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    return tex;
}

// Weicher, radialer Lichthof
Texture2D makeGlowTexture(int size) {
    Image img = GenImageColor(size, size, BLANK);
    Color* px = (Color*)img.data;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float dx = (x + 0.5f) / size * 2 - 1, dy = (y + 0.5f) / size * 2 - 1;
            const float d = sqrtf(dx * dx + dy * dy);
            float a = 0.6f * expf(-d * d * 9.0f) + 0.4f * expf(-d * d * 60.0f) + 0.12f * expf(-d * 3.0f);
            a *= 1.0f - Clamp((d - 0.8f) / 0.2f, 0.0f, 1.0f);  // weich auf 0 am Rand
            px[y * size + x] = {255, 255, 255, (unsigned char)(Clamp(a, 0, 1) * 255)};
        }
    }
    return finishTexture(img);
}

// Beugungsstrahlen wie auf Teleskopaufnahmen (vier dünne, auslaufende Strahlen)
Texture2D makeSpikeTexture(int size) {
    Image img = GenImageColor(size, size, BLANK);
    Color* px = (Color*)img.data;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float dx = (x + 0.5f) / size * 2 - 1, dy = (y + 0.5f) / size * 2 - 1;
            const float h = expf(-dy * dy * 9000.0f) * powf(Clamp(1 - fabsf(dx), 0, 1), 3.0f);
            const float v = expf(-dx * dx * 9000.0f) * powf(Clamp(1 - fabsf(dy), 0, 1), 3.0f);
            const float a = Clamp(std::max(h, v), 0, 1);
            px[y * size + x] = {255, 255, 255, (unsigned char)(a * 255)};
        }
    }
    return finishTexture(img);
}

// ---------------------------------------------------------------------------
// Bezugssystem: ruhend oder mit dem Hauptpaar mitrotierend
// ---------------------------------------------------------------------------
struct Frame {
    bool rotating = false;
    double angle = 0;  // Winkel der Verbindungslinie A -> B
    double omega = 0;  // momentane Winkelgeschwindigkeit des Paares
    Vec3 toFrame(const Vec3& p) const { return rotating ? rotateZ(p, -angle) : p; }
};

Frame computeFrame(const Bodies& b, int ia, int ib, bool rotating) {
    Frame f;
    f.rotating = rotating;
    const Vec3 dr = b[ib].pos - b[ia].pos, dv = b[ib].vel - b[ia].vel;
    f.angle = std::atan2(dr.y, dr.x);
    f.omega = (dr.x * dv.y - dr.y * dv.x) / std::max(dot(dr, dr), 1e-300);
    return f;
}

// Lagrange-Punkte des Paares (A, B) im mitrotierenden System (eingeschränktes Dreikörperproblem)
std::array<Vec3, 5> lagrangePoints(const Bodies& b, int ia, int ib, const Frame& fr) {
    const Vec3 A = fr.toFrame(b[ia].pos), B = fr.toFrame(b[ib].pos);
    const double M1 = b[ia].m, M2 = b[ib].m, M = M1 + M2;
    const Vec3 c = (A * M1 + B * M2) / M;
    const double R = length(B - A);
    const double x1 = -M2 / M * R, x2 = M1 / M * R;  // Lage auf der x-Achse relativ zum Paar-Schwerpunkt
    const double w2 = M / (R * R * R);                 // Kepler: ω² = G·M / R³
    auto force = [&](double x) {
        const double d1 = x - x1, d2 = x - x2;
        return -M1 * d1 / std::pow(std::abs(d1), 3) - M2 * d2 / std::pow(std::abs(d2), 3) + w2 * x;
    };
    auto solve = [&](double lo, double hi) {
        double flo = force(lo);
        for (int i = 0; i < 80; ++i) {
            const double mid = 0.5 * (lo + hi), fm = force(mid);
            if ((fm < 0) == (flo < 0)) { lo = mid; flo = fm; } else hi = mid;
        }
        return 0.5 * (lo + hi);
    };
    const double eps = 1e-9 * R;
    const double L1 = solve(x1 + eps, x2 - eps);
    const double L2 = solve(x2 + eps, x2 + R);
    const double L3 = solve(x1 - 2 * R, x1 - eps);
    const double xm = 0.5 * (x1 + x2), h = R * std::sqrt(3.0) / 2;
    return {c + Vec3{L1, 0, 0}, c + Vec3{L2, 0, 0}, c + Vec3{L3, 0, 0}, c + Vec3{xm, h, 0}, c + Vec3{xm, -h, 0}};
}

// ---------------------------------------------------------------------------
// Anwendungszustand
// ---------------------------------------------------------------------------
struct App {
    int presetId = 0;
    Preset preset;
    std::array<Look, 3> looks{};
    std::array<std::string, kPresetCount> presetNames;
    Simulation sim, ghost;
    Integrator integrator = Integrator::VelocityVerlet;
    bool paused = false, chaos = false, showTrails = true, showPotential = true, showLabels = true;
    bool showSidebar = true, corotating = false, autoRotate = false, lagging = false;
    int speedExp = 0;  // Zeitraffer = 2^speedExp
    int follow = 0;    // 0 = Schwerpunkt, 1..3 = Körper
    long long stepsLastFrame = 0;
    std::array<Trail, 3> trails, ghostTrails;
    std::vector<float> chaosLog;  // log10(Abstand in AE) über die Zeit
    double chaosDist = 0;
    Frame frame;
    OrbitCamera camera;

    App() {
        for (int i = 0; i < kPresetCount; ++i) presetNames[i] = makePreset(i).name;
    }

    double speedFactor() const { return std::ldexp(1.0, speedExp); }
    Vector3 R(const Vec3& p) const { return toRender(frame.toFrame(p)); }
    void updateFrame() { frame = computeFrame(sim.bodies, preset.refA, preset.refB, corotating); }

    void clearTrails() {
        for (auto& t : trails) t.clear();
        for (auto& t : ghostTrails) t.clear();
    }

    void spawnGhost() {
        ghost = sim;
        ghost.bodies[0].pos.x += kChaosPerturbation;
        ghost.refresh();
        for (auto& t : ghostTrails) t.clear();
        chaosLog.clear();
        chaosDist = positionDistance(sim, ghost);
    }

    void load(int id, bool resetView) {
        presetId = id;
        preset = makePreset(id);
        looks = makeLooks(preset);
        sim.integrator = integrator;
        sim.reset(preset.bodies);
        clearTrails();
        if (chaos) spawnGhost();
        lagging = false;
        if (resetView) {
            camera.dist = (float)preset.viewDistance * 1.25f;  // etwas Abstand wegen der Seitenleisten
            speedExp = 0;
            follow = 0;
            corotating = preset.corotatingDefault;
            // Mitrotierend: von der Seite des Paares schauen, L4 liegt dann hinten, L5 vorn
            camera.yaw = corotating ? 0.0f : 0.7f;
            camera.pitch = corotating ? 0.85f : 0.6f;
        }
        updateFrame();
    }

    void setIntegrator(Integrator i) {
        // Wechsel startet neu, damit der Energiefehler sauber vergleichbar ist
        integrator = i;
        load(presetId, false);
    }
    void toggleChaos() {
        chaos = !chaos;
        if (chaos) spawnGhost();
    }
    void toggleCorotating() {
        corotating = !corotating;
        clearTrails();  // Spuren gehören zum jeweiligen Bezugssystem
        updateFrame();
    }
    void faster() { speedExp = std::min(speedExp + 1, 6); }
    void slower() { speedExp = std::max(speedExp - 1, -6); }

    Vec3 followTarget() const { return follow == 0 ? sim.centerOfMass() : sim.bodies[follow - 1].pos; }
    std::string followName() const { return follow == 0 ? "Schwerpunkt" : preset.names[follow - 1]; }

    void handleKeys() {
        for (int i = 0; i < kPresetCount; ++i)
            if (IsKeyPressed(KEY_ONE + i)) load(i, true);
        if (IsKeyPressed(KEY_SPACE)) paused = !paused;
        if (IsKeyPressed(KEY_R)) load(presetId, false);
        if (IsKeyPressed(KEY_E))
            setIntegrator(integrator == Integrator::VelocityVerlet ? Integrator::Euler : Integrator::VelocityVerlet);
        if (IsKeyPressed(KEY_C)) toggleChaos();
        if (IsKeyPressed(KEY_M)) toggleCorotating();
        if (IsKeyPressed(KEY_P)) showPotential = !showPotential;
        if (IsKeyPressed(KEY_T)) showTrails = !showTrails;
        if (IsKeyPressed(KEY_N)) showLabels = !showLabels;
        if (IsKeyPressed(KEY_H)) showSidebar = !showSidebar;
        if (IsKeyPressed(KEY_A)) autoRotate = !autoRotate;
        if (IsKeyPressed(KEY_F)) follow = (follow + 1) % 4;
        if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD) || IsKeyPressed(KEY_RIGHT_BRACKET))
            faster();
        if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressed(KEY_SLASH))
            slower();
    }

    void recordTrails() {
        updateFrame();
        const float s = camera.dist * 0.0012f;
        for (int i = 0; i < 3; ++i) {
            trails[i].push(R(sim.bodies[i].pos), s);
            if (chaos) ghostTrails[i].push(R(ghost.bodies[i].pos), s);
        }
    }

    void simulate(float frameDt) {
        stepsLastFrame = 0;
        if (paused) { updateFrame(); return; }
        const long long s0 = sim.steps;
        const double dT = frameDt * preset.timeScale * speedFactor();
        const double t0 = sim.t;
        const int budget = kStepBudgetPerFrame / kChunksPerFrame;
        lagging = false;
        for (int k = 1; k <= kChunksPerFrame; ++k) {
            const bool ok = sim.advanceTo(t0 + dT * k / kChunksPerFrame, budget);
            if (chaos) ghost.advanceTo(sim.t, budget);
            recordTrails();
            if (!ok) { lagging = true; break; }  // enge Begegnung: lieber langsamer als ungenau
        }
        stepsLastFrame = sim.steps - s0;
        if (chaos) {
            chaosDist = positionDistance(sim, ghost);
            chaosLog.push_back((float)std::log10(std::max(chaosDist, 1e-12)));
            if ((int)chaosLog.size() > kChaosHistory) chaosLog.erase(chaosLog.begin());
        }
    }

    bool showLagrange() const {
        const int k = 3 - preset.refA - preset.refB;
        return corotating && sim.bodies[k].m < 0.01 * (sim.bodies[preset.refA].m + sim.bodies[preset.refB].m);
    }
};

// ---------------------------------------------------------------------------
// Himmelshintergrund: Milchstraßenband aus Sternen und leuchtenden Wolken
// ---------------------------------------------------------------------------
struct Sky {
    struct Sprite {
        Vector3 dir;
        float size;
        Color color;
    };
    std::vector<Sprite> clouds, stars;

    Sky() {
        std::mt19937 rng(11);
        std::normal_distribution<float> gauss(0, 1);
        std::uniform_real_distribution<float> uni(0, 1);
        const Vector3 n = Vector3Normalize({0.35f, 0.82f, 0.45f});  // Pol der galaktischen Ebene
        const Vector3 u = Vector3Normalize(Vector3CrossProduct(n, {0, 0, 1}));
        const Vector3 v = Vector3CrossProduct(n, u);
        auto bandDir = [&](float width, float phi) {
            return Vector3Normalize(Vector3Add(Vector3Add(Vector3Scale(u, cosf(phi)), Vector3Scale(v, sinf(phi))),
                                               Vector3Scale(n, gauss(rng) * width)));
        };
        const float twoPi = 6.2831853f;
        // Leuchtende Wolken: zum galaktischen Zentrum (phi = 0) hin dichter, breiter und wärmer
        for (int i = 0; i < 320; ++i) {
            const float phi = gauss(rng) * 1.1f;
            const float central = expf(-phi * phi * 0.8f);
            const Vector3 d = bandDir(0.05f + 0.07f * central, phi);
            const Color warm{255, 214, 170, 255}, cool{150, 175, 255, 255};
            Color c = lerpColor(cool, warm, central * (0.6f + 0.4f * uni(rng)));
            c.a = (unsigned char)(14 + 30 * central * uni(rng) + 8 * uni(rng));
            clouds.push_back({d, 40 + 90 * uni(rng) * (0.5f + central), c});
        }
        for (int i = 0; i < 220; ++i) {  // schwacher Schleier entlang des ganzen Bandes
            const Vector3 d = bandDir(0.06f, uni(rng) * twoPi);
            clouds.push_back({d, 60 + 70 * uni(rng), Color{160, 180, 235, (unsigned char)(9 + 10 * uni(rng))}});
        }
        // Sterne: gut die Hälfte im Band, der Rest gleichmäßig verteilt, Farben nach Temperatur
        for (int i = 0; i < 5000; ++i) {
            Vector3 d;
            if (uni(rng) < 0.55f) d = bandDir(0.09f, uni(rng) * twoPi);
            else d = Vector3Normalize({gauss(rng), gauss(rng), gauss(rng)});
            const float b = powf(uni(rng), 7.0f);  // wenige helle, viele schwache
            Color c = blackbody(3200 + 9000 * powf(uni(rng), 1.6f));
            c = lerpColor(Color{255, 255, 255, 255}, c, 0.55f);
            c.a = (unsigned char)(60 + 195 * (0.25f + 0.75f * b) * (0.4f + 0.6f * uni(rng)));
            stars.push_back({d, 1.3f + 4.5f * b, c});
        }
    }

    void draw(const Camera3D& cam, Texture2D glow) const {
        const float R = 500.0f;
        for (const auto& s : clouds) DrawBillboard(cam, glow, Vector3Add(cam.position, Vector3Scale(s.dir, R)), s.size, s.color);
        for (const auto& s : stars) DrawBillboard(cam, glow, Vector3Add(cam.position, Vector3Scale(s.dir, R)), s.size, s.color);
    }
};

// ---------------------------------------------------------------------------
// Potential-Landschaft: Gummituch-Gitter mit Höhenlinien unter der Bahnebene
// ---------------------------------------------------------------------------
void drawPotential(const App& app, Vector3 center, float camDist) {
    const int N = kPotentialGrid;
    static std::vector<float> depth((N + 1) * (N + 1));
    static std::vector<double> f((N + 1) * (N + 1));
    const double E = camDist * 1.15;  // halbe Kantenlänge, mit dem Zoom mitwachsend
    const double cx = center.x, cy = -center.z;
    const double cell = 2 * E / N, soft2 = (1.5 * cell) * (1.5 * cell);
    const double w2 = app.corotating ? app.frame.omega * app.frame.omega : 0.0;

    Vec3 pos[3];
    for (int k = 0; k < 3; ++k) pos[k] = app.frame.toFrame(app.sim.bodies[k].pos);

    // f = −Φ (bzw. −Φ_eff mit Fliehkraftterm ½ω²r²): groß = tiefe Mulde
    double fmin = 1e300, fsum = 0;
    for (int j = 0; j <= N; ++j) {
        for (int i = 0; i <= N; ++i) {
            const double x = cx - E + i * cell, y = cy - E + j * cell;
            double v = 0.5 * w2 * (x * x + y * y);
            for (int k = 0; k < 3; ++k) {
                const double dx = x - pos[k].x, dy = y - pos[k].y;
                v += app.sim.bodies[k].m / std::sqrt(dx * dx + dy * dy + soft2);
            }
            f[j * (N + 1) + i] = v;
            fmin = std::min(fmin, v);
            fsum += v;
        }
    }
    // Normieren auf das, was im Bild zu sehen ist, und sanft sättigen (tiefe Mulden laufen aus)
    const double ref = std::max((fsum / f.size() - fmin) * 2.0, 1e-300);
    for (size_t q = 0; q < f.size(); ++q) {
        const double t = (f[q] - fmin) / ref;
        depth[q] = (float)(t / (1 + t));
    }

    const float base = -0.07f * (float)E, H = 0.55f * (float)E;
    auto vertex = [&](int i, int j, float alpha, bool contour) {
        const float d = depth[j * (N + 1) + i];
        const float u = (float)i / N * 2 - 1, v = (float)j / N * 2 - 1;
        const float edge = 1.0f - powf(std::max(fabsf(u), fabsf(v)), 6.0f);  // zum Rand ausblenden
        const Color flat{70, 96, 170, 255}, deep{255, 168, 92, 255};
        Color c = contour ? Color{150, 182, 255, 255} : lerpColor(flat, deep, powf(d, 1.4f));
        rlColor4ub(c.r, c.g, c.b, (unsigned char)(alpha * edge * (contour ? 1.0f : 0.55f + 0.45f * d)));
        rlVertex3f((float)(cx - E + i * cell), base - H * d, (float)-(cy - E + j * cell));
    };

    rlBegin(RL_LINES);
    const int stride = 2;  // nur jede zweite Gitterlinie zeichnen, das wirkt ruhiger
    for (int j = 0; j <= N; j += stride)
        for (int i = 0; i < N; ++i) { vertex(i, j, 120, false); vertex(i + 1, j, 120, false); }
    for (int i = 0; i <= N; i += stride)
        for (int j = 0; j < N; ++j) { vertex(i, j, 120, false); vertex(i, j + 1, 120, false); }
    rlEnd();

    // Höhenlinien per Marching Squares
    rlBegin(RL_LINES);
    const float edgeAlpha = 150;
    for (int lv = 1; lv <= 9; ++lv) {
        const float L = lv / 10.0f;
        for (int j = 0; j < N; ++j) {
            for (int i = 0; i < N; ++i) {
                const float d00 = depth[j * (N + 1) + i], d10 = depth[j * (N + 1) + i + 1];
                const float d01 = depth[(j + 1) * (N + 1) + i], d11 = depth[(j + 1) * (N + 1) + i + 1];
                const int code = (d00 > L) | ((d10 > L) << 1) | ((d11 > L) << 2) | ((d01 > L) << 3);
                if (code == 0 || code == 15) continue;
                // Schnittpunkte auf den vier Zellkanten (in Gitterkoordinaten)
                auto lerpT = [&](float a, float b) { return (L - a) / (b - a); };
                const Vector2 e0{i + lerpT(d00, d10), (float)j};        // unten
                const Vector2 e1{(float)i + 1, j + lerpT(d10, d11)};    // rechts
                const Vector2 e2{i + lerpT(d01, d11), (float)j + 1};    // oben
                const Vector2 e3{(float)i, j + lerpT(d00, d01)};        // links
                Vector2 seg[4];
                int n = 0;
                switch (code) {
                case 1: case 14: seg[0] = e3; seg[1] = e0; n = 2; break;
                case 2: case 13: seg[0] = e0; seg[1] = e1; n = 2; break;
                case 3: case 12: seg[0] = e3; seg[1] = e1; n = 2; break;
                case 4: case 11: seg[0] = e1; seg[1] = e2; n = 2; break;
                case 6: case 9: seg[0] = e0; seg[1] = e2; n = 2; break;
                case 7: case 8: seg[0] = e3; seg[1] = e2; n = 2; break;
                case 5: seg[0] = e3; seg[1] = e0; seg[2] = e1; seg[3] = e2; n = 4; break;
                case 10: seg[0] = e0; seg[1] = e1; seg[2] = e2; seg[3] = e3; n = 4; break;
                }
                for (int s = 0; s < n; ++s) {
                    const float gx = seg[s].x, gy = seg[s].y;
                    const float u = gx / N * 2 - 1, v = gy / N * 2 - 1;
                    const float edge = 1.0f - powf(std::max(fabsf(u), fabsf(v)), 6.0f);
                    rlColor4ub(150, 182, 255, (unsigned char)(edgeAlpha * edge));
                    rlVertex3f((float)(cx - E + gx * cell), base - H * L, (float)-(cy - E + gy * cell));
                }
            }
        }
    }
    rlEnd();
}

// ---------------------------------------------------------------------------
// Klicks zuverlässig erkennen: Beim Tippen aufs Trackpad kommen Drücken und Loslassen
// oft im selben Frame an, dann sieht raylib keinen Klick. Wir merken uns das Drücken
// direkt im GLFW-Callback und reichen das Ereignis danach an raylib weiter.
// ---------------------------------------------------------------------------
GLFWmousebuttonfun gRaylibMouseCallback = nullptr;
bool gClickLatched = false;
Vector2 gClickPos{};  // Position beim Drücken (falls vorher keine Mausbewegung kam)

void latchingMouseCallback(GLFWwindow* w, int button, int action, int mods) {
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
        double cx = 0, cy = 0;
        glfwGetCursorPos(w, &cx, &cy);
        gClickPos = {(float)cx, (float)cy};
        gClickLatched = true;
    }
    if (gRaylibMouseCallback) gRaylibMouseCallback(w, button, action, mods);
}

void installClickLatch() {
    gRaylibMouseCallback = glfwSetMouseButtonCallback(glfwGetCurrentContext(), latchingMouseCallback);  // GetWindowHandle() ist im Web NULL
}

// ---------------------------------------------------------------------------
// Kleine Immediate-Mode-Oberfläche: Panels, Text mit Umbruch, Knöpfe, Scrollen
// ---------------------------------------------------------------------------
struct Ui {
    Font regular{}, bold{};
    std::vector<Rectangle> rects, prevRects;  // Flächen der Oberfläche (für Maus-Abfrage)
    float scale = 1;                          // Pixel pro UI-Einheit (Retina im Browser: 2)
    bool clicked = false;                     // linke Maustaste in diesem Frame gedrückt
    Vector2 clickPos{};                       // wo gedrückt wurde (UI-Koordinaten)
    float scroll[2] = {0, 0}, contentH[2] = {0, 0};

    float W() const { return GetScreenWidth() / scale; }
    float H() const { return GetScreenHeight() / scale; }
    Vector2 mouse() const { return Vector2Scale(GetMousePosition(), 1.0f / scale); }
    void scissor(Rectangle r) const {
        BeginScissorMode((int)(r.x * scale), (int)(r.y * scale), (int)(r.width * scale), (int)(r.height * scale));
    }

    void beginFrame() {
        std::swap(rects, prevRects);
        rects.clear();
        rlPushMatrix();
        rlScalef(scale, scale, 1);
    }
    void endFrame() { rlPopMatrix(); }
    bool overUi(Vector2 p) const {
        for (const auto& r : prevRects)
            if (CheckCollisionPointRec(p, r)) return true;
        return false;
    }

    // Mausrad scrollt den Inhalt, wenn er nicht in den Bereich passt. Gibt den Versatz zurück.
    float scrollArea(int id, Rectangle view) {
        if (CheckCollisionPointRec(mouse(), view)) scroll[id] -= GetMouseWheelMove() * 48;
        scroll[id] = Clamp(scroll[id], 0, std::max(0.0f, contentH[id] - view.height));
        return scroll[id];
    }
    void scrollbar(int id, Rectangle view) const {
        if (contentH[id] <= view.height + 1) return;
        const float h = view.height * view.height / contentH[id];
        const float y = view.y + (view.height - h) * scroll[id] / (contentH[id] - view.height);
        DrawRectangleRounded({view.x + view.width - 6, y, 3, h}, 1.0f, 4, Color{255, 255, 255, 40});
    }

    static float roundness(Rectangle r, float radius) { return 2.0f * radius / std::min(r.width, r.height); }

    void panel(Rectangle r) {
        rects.push_back(r);
        DrawRectangleRounded(r, roundness(r, 14), 10, kPanelBg);
        DrawRectangleRoundedLinesEx(r, roundness(r, 14), 10, 1.0f, kPanelBorder);
    }

    float width(const std::string& s, float size, bool b = false, float spacing = 0) const {
        return MeasureTextEx(b ? bold : regular, s.c_str(), size, spacing).x;
    }
    void text(const std::string& s, float x, float y, float size, Color c, bool b = false, float spacing = 0) const {
        DrawTextEx(b ? bold : regular, s.c_str(), {floorf(x), floorf(y)}, size, spacing, c);
    }

    // Text mit Zeilenumbruch; gibt die Höhe zurück. draw=false misst nur.
    float wrap(const std::string& s, float x, float y, float w, float size, Color c, bool draw = true,
               bool b = false) const {
        const float lh = size * 1.38f;
        float yy = y;
        size_t start = 0;
        while (start <= s.size()) {
            size_t end = s.find('\n', start);
            if (end == std::string::npos) end = s.size();
            const std::string para = s.substr(start, end - start);
            std::string line;
            size_t p = 0;
            while (p <= para.size()) {
                size_t q = para.find(' ', p);
                if (q == std::string::npos) q = para.size();
                const std::string word = para.substr(p, q - p);
                const std::string cand = line.empty() ? word : line + " " + word;
                if (!line.empty() && width(cand, size, b) > w) {
                    if (draw) text(line, x, yy, size, c, b);
                    yy += lh;
                    line = word;
                } else {
                    line = cand;
                }
                p = q + 1;
            }
            if (draw) text(line, x, yy, size, c, b);
            yy += lh;
            start = end + 1;
        }
        return yy - y;
    }

    // Knopf mit optionalem Tastenkürzel rechts; gibt true beim Klick zurück.
    bool button(Rectangle r, const std::string& label, bool active = false, const std::string& key = "") {
        rects.push_back(r);
        const bool hover = CheckCollisionPointRec(mouse(), r);
        const bool hit = clicked && CheckCollisionPointRec(clickPos, r);
        Color fill = active ? Color{226, 176, 96, 44} : Color{255, 255, 255, (unsigned char)(hover ? 22 : 8)};
        Color line = active ? Color{226, 176, 96, (unsigned char)(hover ? 255 : 190)}
                            : Color{255, 255, 255, (unsigned char)(hover ? 60 : 26)};
        DrawRectangleRounded(r, roundness(r, 8), 6, fill);
        DrawRectangleRoundedLinesEx(r, roundness(r, 8), 6, 1.0f, line);
        const float size = 15.5f;
        const float ty = r.y + (r.height - size) / 2 - 1;
        const Color tc = active ? kAccentText : kText;
        if (key.empty()) {
            text(label, r.x + (r.width - width(label, size)) / 2, ty, size, tc);
        } else {
            text(label, r.x + 12, ty, size, tc);
            text(key, r.x + r.width - 11 - width(key, 13), ty + 1.5f, 13,
                 active ? Color{240, 210, 160, 200} : Color{140, 148, 168, 200});
        }
        return hit;
    }

    void heading(const std::string& title, float x, float& y) const {
        text(title, x, y, 12, kMuted, true, 1.4f);
        y += 21;
    }
};

// ---------------------------------------------------------------------------
// Linke Spalte: Erklärung, Beispiele, Körper. Gibt die rechte Kante zurück.
// ---------------------------------------------------------------------------
float drawSidebar(App& app, Ui& ui) {
    if (!app.showSidebar) {
        if (ui.button({16, 16, 210, 36}, "Erklärung einblenden", false, "H")) app.showSidebar = true;
        return 0;
    }
    const Rectangle p{16, 16, 380, ui.H() - 32};
    ui.panel(p);
    const Rectangle view{p.x, p.y + 1, p.width, p.height - 66};
    const float off = ui.scrollArea(0, view);
    ui.scissor(view);

    const float x = p.x + 22, w = p.width - 44;
    float y = p.y + 20 - off;
    ui.text("Dreikörperproblem", x, y, 27, kText, true);
    y += 33;
    ui.text("Himmelsmechanik zum Ausprobieren", x, y, 14.5f, kAccent);
    y += 30;
    y += ui.wrap(kIntro, x, y, w, 14.5f, kMuted) + 14;

    ui.heading("BEISPIELE  ·  TASTEN 1–6", x, y);
    const float bw = (w - 8) / 2;
    for (int i = 0; i < kPresetCount; ++i) {
        const Rectangle r{x + (i % 2) * (bw + 8), y + (i / 2) * 40.0f, bw, 34};
        if (ui.button(r, app.presetNames[i], i == app.presetId)) app.load(i, true);
    }
    y += ((kPresetCount + 1) / 2) * 40.0f + 12;

    const PresetText t = presetText(app.presetId);
    ui.heading("WAS PASSIERT HIER?", x, y);
    y += ui.wrap(t.what, x, y, w, 15.5f, kText) + 12;
    ui.heading("PROBIER MAL", x, y);
    y += ui.wrap(t.tryThis, x, y, w, 15.5f, kText) + 14;

    ui.heading("DIE KÖRPER", x, y);
    for (int i = 0; i < 3; ++i) {
        const Look& l = app.looks[i];
        DrawCircleV({x + 7, y + 10}, 6.5f, l.star ? l.body : l.body);
        if (l.star) DrawCircleV({x + 7, y + 10}, 3.0f, Color{255, 255, 255, 200});
        ui.text(app.preset.names[i], x + 24, y, 15.5f, kText, true);
        y += 21;
        y += ui.wrap(bodyDescription(app.preset, i), x + 24, y, w - 24, 13.5f, kMuted) + 6;
    }
    y += 8;
    ui.heading("DARSTELLUNG", x, y);
    y += ui.wrap(kViewHelp, x, y, w, 13.5f, kMuted) + 10;

    ui.contentH[0] = y + off - view.y;
    EndScissorMode();
    ui.scrollbar(0, view);

    // Ausblenden-Knopf immer am unteren Rand
    if (ui.button({x, p.y + p.height - 52, w, 34}, "Erklärung ausblenden", false, "H")) app.showSidebar = false;
    return p.x + p.width;
}

// ---------------------------------------------------------------------------
// Untere Leiste mit allen Bedienelementen. Gibt die Oberkante zurück.
// ---------------------------------------------------------------------------
float drawControls(App& app, Ui& ui, float left, float right) {
    struct Item {
        float w;
        bool gap;
        std::function<void(Rectangle)> draw;
    };
    std::vector<Item> items;
    auto label = [&](const std::string& s) {
        items.push_back({ui.width(s, 14) + 2, true, [&ui, s](Rectangle r) {
                             ui.text(s, r.x, r.y + (r.height - 14) / 2, 14, kMuted);
                         }});
    };

    items.push_back({118, false, [&](Rectangle r) {
                         if (ui.button(r, app.paused ? "Weiter" : "Pause", app.paused, "Leer")) app.paused = !app.paused;
                     }});
    items.push_back({112, false, [&](Rectangle r) {
                         if (ui.button(r, "Neustart", false, "R")) app.load(app.presetId, false);
                     }});
    label("Tempo");
    items.push_back({32, false, [&](Rectangle r) { if (ui.button(r, "−")) app.slower(); }});
    items.push_back({50, false, [&](Rectangle r) {
                         const std::string s = app.speedExp >= 0 ? std::to_string(1 << app.speedExp) + "×"
                                                                 : "1/" + std::to_string(1 << -app.speedExp) + "×";
                         ui.text(s, r.x + (r.width - ui.width(s, 16, true)) / 2, r.y + (r.height - 16) / 2, 16, kText,
                                 true);
                     }});
    items.push_back({32, false, [&](Rectangle r) { if (ui.button(r, "+")) app.faster(); }});
    label("Verfahren");
    items.push_back({76, false, [&](Rectangle r) {
                         if (ui.button(r, "Verlet", app.integrator == Integrator::VelocityVerlet))
                             app.setIntegrator(Integrator::VelocityVerlet);
                     }});
    items.push_back({68, false, [&](Rectangle r) {
                         if (ui.button(r, "Euler", app.integrator == Integrator::Euler)) app.setIntegrator(Integrator::Euler);
                     }});
    items.push_back({168, true, [&](Rectangle r) {
                         if (ui.button(r, "Chaos-Vergleich", app.chaos, "C")) app.toggleChaos();
                     }});
    items.push_back({150, true, [&](Rectangle r) {
                         if (ui.button(r, "Mitrotierend", app.corotating, "M")) app.toggleCorotating();
                     }});
    items.push_back({122, false, [&](Rectangle r) {
                         if (ui.button(r, "Potential", app.showPotential, "P")) app.showPotential = !app.showPotential;
                     }});
    items.push_back({104, false, [&](Rectangle r) {
                         if (ui.button(r, "Spuren", app.showTrails, "T")) app.showTrails = !app.showTrails;
                     }});
    items.push_back({100, false, [&](Rectangle r) {
                         if (ui.button(r, "Namen", app.showLabels, "N")) app.showLabels = !app.showLabels;
                     }});
    items.push_back({240, true, [&](Rectangle r) {
                         if (ui.button(r, "Kamera folgt: " + app.followName(), false, "F")) app.follow = (app.follow + 1) % 4;
                     }});

    // Fließlayout: Zeilen umbrechen, wenn der Platz nicht reicht
    const float pad = 12, rowH = 34, rowGap = 8;
    const float innerLeft = left + pad, innerRight = right - pad;
    std::vector<Rectangle> placed;
    float x = innerLeft, row = 0;
    for (const auto& it : items) {
        if (x > innerLeft) x += it.gap ? 18 : 8;
        if (x + it.w > innerRight && x > innerLeft) {
            x = innerLeft;
            row += 1;
        }
        placed.push_back({x, row * (rowH + rowGap), it.w, rowH});
        x += it.w;
    }
    const float barH = (row + 1) * rowH + row * rowGap + 2 * pad;
    const float top = ui.H() - 16 - barH;
    ui.panel({left, top, right - left, barH});
    for (size_t i = 0; i < items.size(); ++i) {
        Rectangle r = placed[i];
        r.y += top + pad;
        items[i].draw(r);
    }

    const std::string hint = "Maus ziehen: Ansicht drehen   ·   Mausrad: zoomen";
    ui.text(hint, left + (right - left - ui.width(hint, 13.5f)) / 2, top - 25, 13.5f, Color{140, 148, 168, 190});
    return top;
}

// ---------------------------------------------------------------------------
// Rechte Spalte: Messwerte und Bahnanalyse in echten Einheiten
// ---------------------------------------------------------------------------
void drawMetrics(App& app, Ui& ui, float maxBottom) {
    const float pw = 330, px = ui.W() - pw - 16, py = 16;
    const float w = pw - 40;
    const float h = std::min(ui.contentH[1] + 2, maxBottom - py);
    const Rectangle p{px, py, pw, std::max(h, 120.0f)};
    ui.panel(p);
    const float off = ui.scrollArea(1, p);
    ui.scissor(p);

    const float x = px + 20;
    float y = py + 18 - off;
    auto section = [&](const std::string& s) {
        ui.heading(s, x, y);
    };
    auto value = [&](const std::string& v, Color c, const std::string& badge = "", Color bc = kMuted) {
        ui.text(v, x, y, 22, c, true);
        if (!badge.empty()) ui.text(badge, x + w - ui.width(badge, 14, true), y + 5, 14, bc, true);
        y += 29;
    };
    auto note = [&](const std::string& s) { y += ui.wrap(s, x, y, w, 13.5f, kMuted) + 14; };
    auto strong = [&](const std::string& s) { y += ui.wrap(s, x, y, w, 15.5f, kText, true, true) + 2; };

    ui.text("Messwerte", x, y, 21, kText, true);
    y += 34;

    // Zeit
    section("ZEIT");
    value(duration(app.sim.t), kText, app.paused ? "angehalten" : "", kWarn);
    note("1 Sekunde auf dem Bildschirm entspricht " + duration(app.preset.timeScale * app.speedFactor()) + ".");

    // Bahnanalyse
    section("BAHNANALYSE");
    const Hierarchy hi = analyzeHierarchy(app.sim.bodies);
    const auto& nm = app.preset.names;
    if (app.presetId == 2) {
        const Vec3 dj = app.sim.bodies[1].pos - app.sim.bodies[0].pos, dt = app.sim.bodies[2].pos - app.sim.bodies[0].pos;
        const double ang = std::atan2(dj.x * dt.y - dj.y * dt.x, dj.x * dt.x + dj.y * dt.y) * 180 / kPi;
        const OrbitElements jo = orbitElements(dj, app.sim.bodies[1].vel - app.sim.bodies[0].vel,
                                               app.sim.bodies[0].m + app.sim.bodies[1].m);
        strong("Trojaner " + fixed(ang, 1) + "° vor Jupiter");
        note("L4 liegt bei 60°. Der Asteroid pendelt um diesen Punkt herum, statt davonzudriften.");
        strong("Jupiter: " + distance(jo.a) + " von der Sonne");
        note("Exzentrizität " + fixed(jo.e, 3) + " · ein Umlauf dauert " + duration(jo.period) + ".");
    } else if (!hi.hasPair) {
        strong("Kein Paar ist gebunden");
        note("Alle Körper fliegen auseinander.");
    } else if (hi.escaping) {
        strong(nm[hi.k] + " entweicht mit " + speed(hi.outer.vInf));
        note("Zurück bleibt ein enges Paar aus " + nm[hi.i] + " und " + nm[hi.j] + ": Abstand " +
             distance(hi.inner.a) + ", Exzentrizität " + fixed(hi.inner.e, 2) + ", Umlauf " +
             duration(hi.inner.period) + ".");
    } else if (hi.hierarchical) {
        strong("Inneres Paar: " + nm[hi.i] + " & " + nm[hi.j]);
        note("Abstand " + distance(hi.inner.a) + " · Exzentrizität " + fixed(hi.inner.e, 2) + " · Umlauf " +
             duration(hi.inner.period));
        if (hi.outer.bound) {
            strong("Außen: " + nm[hi.k] + " und das Paar");
            note("Abstand " + distance(hi.outer.a) + " · Exzentrizität " + fixed(hi.outer.e, 2) + " · Umlauf " +
                 duration(hi.outer.period));
        }
        note("Hierarchisch: ein enges Paar plus ein weiter Begleiter. So sind die meisten echten "
             "Dreifachsysteme aufgebaut, und deshalb sind sie langlebig.");
    } else {
        strong("Kein klares Paar");
        note("Alle drei Körper beeinflussen sich ähnlich stark. Genau in diesem Zustand verhält sich das "
             "System chaotisch.");
    }

    // Körper
    section("GESCHWINDIGKEIT  ·  ZUM SCHWERPUNKT");
    for (int i = 0; i < 3; ++i) {
        const Body& b = app.sim.bodies[i];
        DrawCircleV({x + 6, y + 9}, 5, app.looks[i].trail);
        ui.text(nm[i], x + 20, y, 15, kText);
        const std::string v = speed(length(b.vel));
        ui.text(v, x + w - ui.width(v, 15, true), y, 15, kText, true);
        y += 23;
    }
    y += 12;

    // Energie
    section("ENERGIEERHALTUNG");
    const double err = app.sim.relEnergyError();
    const char* quality = err < 1e-6 ? "sehr genau" : err < 1e-3 ? "brauchbar" : "ungenau";
    const Color qc = err < 1e-6 ? kGood : err < 1e-3 ? kWarn : kBad;
    value(percent(err), qc, quality, qc);
    note(std::string("Physikalisch bleibt die Gesamtenergie gleich. Die Abweichung misst also den Rechenfehler von ") +
         (app.integrator == Integrator::VelocityVerlet ? "Velocity Verlet." : "Euler."));

    // Rechenschritt
    section("RECHENSCHRITT");
    value(duration(app.sim.adaptiveDt()), kText, app.lagging ? "Zeitlupe" : "", kWarn);
    note(grouped((double)app.stepsLastFrame) + " Schritte pro Bild. Bei engen Begegnungen wird der Schritt "
         "automatisch kürzer, damit nichts übersprungen wird." +
         (app.lagging ? " Gerade kommt der Rechner nicht hinterher, deshalb läuft es langsamer." : ""));

    // Chaos
    if (app.chaos) {
        section("CHAOS-VERGLEICH");
        const double factor = app.chaosDist / kChaosPerturbation;
        const std::string grown = factor < 10 ? fixed(factor, 1) + "×" : factor < 1e9 ? grouped(factor) + "×"
                                                                                     : sci(factor) + "×";
        value(distance(app.chaosDist), Color{244, 150, 210, 255}, grown, kMuted);
        note("Die halbtransparente Kopie startete nur 150 km versetzt. Steigt die Kurve gleichmäßig an, wächst "
             "der Unterschied exponentiell: Das ist Chaos.");
        const float graphH = 110, gx = x + 66, gw = w - 66, gy = y;
        const float lo = -7, hi2 = 1;
        static const char* labs[] = {"1 AE", "1,5 Mio. km", "15.000 km", "150 km"};
        for (int k = 0; k < 4; ++k) {
            const int e = -2 * k;
            const float yy = gy + graphH - (e - lo) / (hi2 - lo) * graphH;
            DrawLineV({gx, yy}, {gx + gw, yy}, Color{255, 255, 255, 20});
            ui.text(labs[k], gx - 8 - ui.width(labs[k], 12), yy - 8, 12, kMuted);
        }
        const size_t n = app.chaosLog.size();
        for (size_t i = 1; i < n; ++i) {
            auto pt = [&](size_t k) {
                const float v = Clamp(app.chaosLog[k], lo, hi2);
                return Vector2{gx + (float)k / (kChaosHistory - 1) * gw, gy + graphH - (v - lo) / (hi2 - lo) * graphH};
            };
            DrawLineEx(pt(i - 1), pt(i), 2.0f, Color{244, 130, 200, 255});
        }
        y += graphH + 12;
    } else {
        note("Tipp: Mit dem Chaos-Vergleich unten siehst du, wie empfindlich das System auf winzige Unterschiede "
             "reagiert.");
    }

    ui.contentH[1] = y + off - py;
    EndScissorMode();
    ui.scrollbar(1, p);
}

// Beschriftungen der Körper und der Lagrange-Punkte (im Bildschirm, gestochen scharf)
void drawLabels(const App& app, Ui& ui, const Camera3D& cam) {
    const Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    auto project = [&](Vector3 w, Vector2& out) {
        if (Vector3DotProduct(Vector3Subtract(w, cam.position), fwd) <= 0) return false;
        out = Vector2Scale(GetWorldToScreen(w, cam), 1.0f / ui.scale);
        return true;
    };
    if (app.showLagrange()) {
        const auto L = lagrangePoints(app.sim.bodies, app.preset.refA, app.preset.refB, app.frame);
        for (int i = 0; i < 5; ++i) {
            Vector2 s;
            if (!project(toRender(L[i]), s)) continue;
            DrawCircleLinesV(s, 5, Color{226, 176, 96, 200});
            DrawLineV({s.x - 2, s.y}, {s.x + 2, s.y}, Color{226, 176, 96, 200});
            ui.text("L" + std::to_string(i + 1), s.x + 8, s.y - 8, 13, Color{236, 200, 140, 230}, true);
        }
    }
    if (!app.showLabels) return;
    std::vector<Vector2> placed;
    for (int i = 0; i < 3; ++i) {
        Vector2 s;
        if (!project(app.R(app.sim.bodies[i].pos), s)) continue;
        bool crowded = false;
        for (const auto& q : placed) crowded |= Vector2Distance(q, s) < 16;
        if (crowded) continue;  // überlappende Namen weglassen (z. B. Erde und Mond aus der Ferne)
        placed.push_back(s);
        const Color c = app.looks[i].trail;
        DrawLineV({s.x + 6, s.y - 6}, {s.x + 16, s.y - 16}, Color{c.r, c.g, c.b, 120});
        ui.text(app.preset.names[i], s.x + 19, s.y - 26, 14, Color{c.r, c.g, c.b, 235}, true);
    }
}

// ---------------------------------------------------------------------------
// Hauptschleife
// ---------------------------------------------------------------------------
Font loadFont(const unsigned char* data, unsigned int size, int px) {
    std::vector<int> cps;
    for (int c = 32; c < 127; ++c) cps.push_back(c);
    for (int c = 160; c < 256; ++c) cps.push_back(c);  // Umlaute, ß, ×, °, ², ³, ·
    for (int c : {0x2013, 0x2014, 0x2019, 0x201E, 0x201C, 0x2026, 0x2192, 0x2194, 0x2212, 0x2248, 0x0394, 0x03B7,
                  0x03A6, 0x03C9, 0x03B8, 0x221E, 0x2070, 0x2074, 0x2075, 0x2076, 0x2077, 0x2078, 0x2079, 0x207B})
        cps.push_back(c);
    Font f = LoadFontFromMemory(".ttf", data, (int)size, px, cps.data(), (int)cps.size());
    GenTextureMipmaps(&f.texture);
    SetTextureFilter(f.texture, TEXTURE_FILTER_TRILINEAR);
    return f;
}

// Gesamter Zustand an einem Ort, damit die Hauptschleife auch als
// Browser-Callback (emscripten_set_main_loop) laufen kann.
struct Globals {
    Shader starShader{}, planetShader{};
    int starViewLoc = -1, planetViewLoc = -1, planetLightLoc = -1;
    Model starModel{}, planetModel{};
    Texture2D glow{}, spikes{};
    Sky sky;
    App app;
    Ui ui;
};
Globals* gState = nullptr;

void frame() {
    Globals& g = *gState;
    App& app = g.app;
    const float frameDt = std::min(GetFrameTime(), 1.0f / 20.0f);
#if defined(__EMSCRIPTEN__)
    // Canvas in Gerätepixeln rendern (scharf auf Retina), Oberfläche entsprechend skalieren
    const double dpr = std::clamp(EM_ASM_DOUBLE({ return window.devicePixelRatio || 1; }), 1.0, 3.0);
    const int wantW = (int)std::lround(EM_ASM_INT({ return window.innerWidth; }) * dpr);
    const int wantH = (int)std::lround(EM_ASM_INT({ return window.innerHeight; }) * dpr);
    if (GetScreenWidth() != wantW || GetScreenHeight() != wantH) SetWindowSize(wantW, wantH);
    g.ui.scale = (float)dpr;
#endif
    g.ui.clicked = gClickLatched || IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    g.ui.clickPos = gClickLatched ? Vector2Scale(gClickPos, 1.0f / g.ui.scale) : g.ui.mouse();
    gClickLatched = false;
    const bool mouseOverUi = g.ui.overUi(g.ui.clicked ? g.ui.clickPos : g.ui.mouse());

    app.handleKeys();
    app.simulate(frameDt);
    app.camera.update(app.R(app.followTarget()), frameDt, app.autoRotate, mouseOverUi, g.ui.clicked);
    const Camera3D& cam = app.camera.cam;

    // Licht für Planeten: der schwerste Stern
    int lightIdx = 0;
    for (int i = 0; i < 3; ++i)
        if (app.preset.kinds[i] == BodyKind::Star && app.sim.bodies[i].m >= app.sim.bodies[lightIdx].m) lightIdx = i;
    const Vector3 lightPos = app.R(app.sim.bodies[lightIdx].pos);
    const float viewPos[3] = {cam.position.x, cam.position.y, cam.position.z};
    const float light[3] = {lightPos.x, lightPos.y, lightPos.z};
    SetShaderValue(g.starShader, g.starViewLoc, viewPos, SHADER_UNIFORM_VEC3);
    SetShaderValue(g.planetShader, g.planetViewLoc, viewPos, SHADER_UNIFORM_VEC3);
    SetShaderValue(g.planetShader, g.planetLightLoc, light, SHADER_UNIFORM_VEC3);

    BeginDrawing();
    ClearBackground(Color{3, 4, 10, 255});
    BeginMode3D(cam);

    // Himmel, Potential und Spuren: additiv, ohne Tiefe zu schreiben
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    g.sky.draw(cam, g.glow);
    if (app.showPotential) drawPotential(app, app.camera.target, app.camera.dist);
    if (app.showTrails) {
        for (int i = 0; i < 3; ++i) {
            drawTrail(app.trails[i], app.R(app.sim.bodies[i].pos), app.looks[i].trail, 0.85f);
            if (app.chaos) drawTrail(app.ghostTrails[i], app.R(app.ghost.bodies[i].pos), app.looks[i].trail, 0.3f);
        }
    }
    EndBlendMode();
    rlEnableDepthMask();

    // Körper: Größe auf dem Bildschirm etwa konstant, damit man sie bei jedem Zoom sieht
    auto radius = [&](int i) { return app.camera.dist * 0.014f * app.looks[i].size; };
    for (int i = 0; i < 3; ++i) {
        const Look& l = app.looks[i];
        DrawModel(l.star ? g.starModel : g.planetModel, app.R(app.sim.bodies[i].pos), radius(i), l.body);
    }
    rlDisableDepthMask();
    if (app.chaos) {
        for (int i = 0; i < 3; ++i) {
            const Look& l = app.looks[i];
            DrawModel(l.star ? g.starModel : g.planetModel, app.R(app.ghost.bodies[i].pos), radius(i), Fade(l.body, 0.3f));
        }
    }

    // Lichthöfe und Beugungsstrahlen der Sterne, schwacher Saum bei Planeten
    BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < 3; ++i) {
        const Look& l = app.looks[i];
        const Vector3 p = app.R(app.sim.bodies[i].pos);
        const float r = radius(i);
        if (l.star) {
            DrawBillboard(cam, g.glow, p, r * 13.0f, Fade(l.body, 0.75f));
            DrawBillboard(cam, g.glow, p, r * 4.0f, Fade(WHITE, 0.55f));
            DrawBillboard(cam, g.spikes, p, r * 26.0f * l.size, Fade(lerpColor(l.body, WHITE, 0.4f), 0.55f));
        } else {
            DrawBillboard(cam, g.glow, p, r * 3.2f, Fade(l.body, 0.18f));
        }
        if (app.chaos && l.star)
            DrawBillboard(cam, g.glow, app.R(app.ghost.bodies[i].pos), r * 7.0f, Fade(l.body, 0.3f));
    }
    EndBlendMode();
    rlEnableDepthMask();
    EndMode3D();

    // Oberfläche
    g.ui.beginFrame();
    drawLabels(app, g.ui, cam);
    const float W = g.ui.W();
    const float sidebarRight = drawSidebar(app, g.ui);
    const float barLeft = sidebarRight > 0 ? sidebarRight + 16 : 16;
    const float barTop = drawControls(app, g.ui, barLeft, W - 16);
    // Messwerte nur, wenn neben Erklärung und Szene noch Platz ist
    if (W >= 1040 || (!app.showSidebar && W >= 760)) drawMetrics(app, g.ui, barTop - 40);
    g.ui.endFrame();

    EndDrawing();
}

}  // namespace

int main() {
#if defined(__EMSCRIPTEN__)
    // Im Browser füllt die Canvas das Fenster; HIGHDPI/VSYNC regelt der Browser selbst.
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE);
    InitWindow(EM_ASM_INT({ return window.innerWidth; }), EM_ASM_INT({ return window.innerHeight; }),
               "Dreikörperproblem");
#else
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT | FLAG_WINDOW_HIGHDPI);
    InitWindow(1440, 900, "Dreikörperproblem");
    SetTargetFPS(144);
#endif

    static Globals g;
    gState = &g;
    const std::string vs = std::string(kVSHeader) + kSphereVS;
    g.starShader = LoadShaderFromMemory(vs.c_str(), (std::string(kFSHeader) + kStarFS).c_str());
    g.planetShader = LoadShaderFromMemory(vs.c_str(), (std::string(kFSHeader) + kPlanetFS).c_str());
    g.starViewLoc = GetShaderLocation(g.starShader, "viewPos");
    g.planetViewLoc = GetShaderLocation(g.planetShader, "viewPos");
    g.planetLightLoc = GetShaderLocation(g.planetShader, "lightPos");
    g.starModel = LoadModelFromMesh(GenMeshSphere(1.0f, 32, 32));
    g.starModel.materials[0].shader = g.starShader;
    g.planetModel = LoadModelFromMesh(GenMeshSphere(1.0f, 32, 32));
    g.planetModel.materials[0].shader = g.planetShader;
    g.glow = makeGlowTexture(128);
    g.spikes = makeSpikeTexture(256);
    g.ui.regular = loadFont(kFontRegular, kFontRegular_size, 48);
    g.ui.bold = loadFont(kFontSemibold, kFontSemibold_size, 48);
    g.app.showSidebar = GetScreenWidth() >= 760;
    g.app.load(0, true);
    installClickLatch();

#if defined(__EMSCRIPTEN__)
    emscripten_set_main_loop(frame, 0, 1);  // kehrt nicht zurück
#else
    while (!WindowShouldClose()) frame();
    UnloadFont(g.ui.regular);
    UnloadFont(g.ui.bold);
    UnloadTexture(g.glow);
    UnloadTexture(g.spikes);
    UnloadModel(g.starModel);
    UnloadModel(g.planetModel);
    UnloadShader(g.starShader);
    UnloadShader(g.planetShader);
    CloseWindow();
#endif
    return 0;
}
