// main.cpp – raylib-Visualisierung des Dreikörperproblems als Lern-Werkzeug.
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

// ---------------------------------------------------------------------------
// Konstanten
// ---------------------------------------------------------------------------
constexpr int kTrailCapacity = 2400;
constexpr int kChunksPerFrame = 12;          // Unterteilung pro Frame -> glatte Spuren bei schnellen Vorbeiflügen
constexpr int kStepBudgetPerFrame = 240000;  // max. Integrationsschritte pro Simulation und Frame
constexpr double kChaosPerturbation = 1e-6;
constexpr int kChaosHistory = 360;

// Farben der Oberfläche
const Color kPanelBg{17, 19, 28, 232};
const Color kPanelBorder{255, 255, 255, 24};
const Color kText{228, 232, 242, 255};
const Color kMuted{148, 156, 176, 255};
const Color kAccent{70, 120, 230, 255};
const Color kGood{110, 220, 150, 255};
const Color kWarn{240, 200, 90, 255};
const Color kBad{245, 110, 100, 255};

// Physik-Ebene xy -> Render-Ebene xz (y zeigt nach oben). Eigentliche Drehung, keine Spiegelung.
Vector3 toRender(const Vec3& p) { return {(float)p.x, (float)p.z, (float)-p.y}; }

// ---------------------------------------------------------------------------
// Shader: emissive Kugel mit hellem Kern und farbigem Rand
// Desktop: GLSL 330 (OpenGL 3.3). Web: GLSL ES 100 (WebGL 1). Der Shader-Rumpf ist derselbe.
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

const char* kSphereFS = R"(
IN vec3 fragPos;
IN vec3 fragNormal;
uniform vec4 colDiffuse;
uniform vec3 viewPos;
void main() {
    vec3 V = normalize(viewPos - fragPos);
    float f = max(dot(normalize(fragNormal), V), 0.0);
    vec3 c = mix(colDiffuse.rgb * 0.75, vec3(1.0), pow(f, 3.0) * 0.9);
    c += colDiffuse.rgb * pow(1.0 - f, 2.0) * 0.8;
    FRAG_OUT = vec4(c, colDiffuse.a);
})";

// ---------------------------------------------------------------------------
// Zahlen verständlich formatieren (deutsches Komma, Hochzahlen statt e-Notation)
// ---------------------------------------------------------------------------
std::string germanComma(std::string s) {
    for (char& c : s) if (c == '.') c = ',';
    return s;
}

std::string superscript(int n) {
    static const char* digits[] = {"⁰", "¹", "²", "³", "⁴", "⁵", "⁶", "⁷", "⁸", "⁹"};
    std::string s = n < 0 ? "⁻" : "";
    const std::string d = std::to_string(std::abs(n));
    for (char c : d) s += digits[c - '0'];
    return s;
}

// z. B. 3,1 · 10⁻⁵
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

// Kleine Zahlen als Dezimalbruch, solange er lesbar bleibt, sonst mit Hochzahl.
std::string readable(double v) {
    const double a = std::abs(v);
    if (a == 0) return "0";
    if (a >= 1e-4 && a < 1e5) {
        const int dec = std::clamp(2 - (int)std::floor(std::log10(a)), 0, 6);
        return fixed(v, dec);
    }
    return sci(v);
}

std::string percent(double fraction) {
    const double p = fraction * 100.0;
    if (p == 0) return "0 %";
    if (p >= 1e-7) {
        const int dec = std::clamp(1 - (int)std::floor(std::log10(p)), 0, 9);
        return fixed(p, dec) + " %";
    }
    return sci(p) + " %";
}

// Ganze Zahl mit Tausenderpunkten: 100.000
std::string grouped(double v) {
    std::string s = std::to_string((long long)std::llround(v));
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ".");
    return s;
}

std::string massText(double m) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", m);
    return germanComma(buf);
}

// ---------------------------------------------------------------------------
// Inhalte: Namen, Farben, Erklärtexte
// ---------------------------------------------------------------------------
std::array<Color, 3> presetColors(int id) {
    switch (id) {
    case 2: return {Color{255, 196, 80, 255}, Color{80, 160, 255, 255}, Color{210, 210, 225, 255}};
    case 3: return {Color{255, 110, 90, 255}, Color{120, 255, 160, 255}, Color{110, 170, 255, 255}};
    default: return {Color{255, 150, 60, 255}, Color{70, 200, 255, 255}, Color{240, 90, 220, 255}};
    }
}

std::string bodyName(int preset, int i) {
    if (preset == 2) {
        static const char* names[] = {"Sonne", "Erde", "Mond"};
        return names[i];
    }
    return "Körper " + std::to_string(i + 1);
}

const char* kIntro =
    "Drei Körper ziehen sich gegenseitig durch ihre Schwerkraft an. Für zwei Körper gibt es "
    "eine fertige Formel (Ellipsenbahnen), für drei nicht. Deshalb rechnet das Programm die "
    "Bewegung in vielen winzigen Zeitschritten aus.";

struct PresetText {
    const char* what;
    const char* tryThis;
};

PresetText presetText(int id) {
    switch (id) {
    case 1:
        return {"Drei gleich schwere Körper sitzen an den Ecken eines gleichseitigen Dreiecks und kreisen "
                "gemeinsam, als wäre das Dreieck starr. Das ist eine exakte Lösung (Lagrange, 1772). "
                "Sie ist aber instabil wie ein Bleistift auf der Spitze: Ein Körper wurde um ein "
                "Millionstel verschoben, und diese winzige Abweichung wächst mit jedem Umlauf.\n"
                "Stabil ist so ein Dreieck nur, wenn eine Masse viel schwerer ist, wie bei Sonne, "
                "Jupiter und den Trojaner-Asteroiden.",
                "Warte etwa drei Umläufe: Das Dreieck verbiegt sich und bricht dann auseinander. "
                "Danach bewegen sich die Körper ohne erkennbares Muster."};
    case 2:
        return {"Eine schwere Sonne, ein Planet und sein Mond. Weil die Sonne alles dominiert, zerfällt "
                "das Problem fast in zwei einfache Teile: Erde um Sonne und Mond um Erde. "
                "Die Erde ist hier stark übertrieben schwer (3 % der Sonnenmasse), damit man den "
                "Mond gut sieht.",
                "Klicke auf \"Kamera folgt\", bis die Erde gewählt ist, und zoome mit dem Mausrad heran: "
                "Der Mond zieht Schleifen um die Erde. Schalte dann auf Euler um: Nach wenigen "
                "Umläufen verliert die Erde ihren Mond, obwohl die Physik gleich ist. Das ist ein reiner "
                "Rechenfehler."};
    case 3:
        return {"Drei Massen (3, 4 und 5) starten in Ruhe an den Ecken eines rechtwinkligen Dreiecks mit "
                "den Seiten 3, 4 und 5. Sie fallen aufeinander zu, und es folgt ein wildes Hin und Her mit "
                "sehr engen Vorbeiflügen. In der exakten Lösung wird am Ende der leichteste Körper "
                "hinausgeschleudert, und die anderen beiden umkreisen sich als Paar.",
                "Achte bei engen Begegnungen auf die Schrittweite rechts: Sie wird tausendfach kleiner. "
                "Schalte den Chaos-Vergleich ein: Schon ein Millionstel Unterschied führt nach kurzer "
                "Zeit zu einem völlig anderen Verlauf."};
    default:
        return {"Drei gleich schwere Körper jagen einander auf derselben Bahn in Form einer Acht. "
                "Diese Lösung wurde 1993 am Computer entdeckt und 2000 mathematisch bewiesen. Sie ist "
                "eine der wenigen Bahnen, auf denen drei Körper dauerhaft geordnet umeinander kreisen.",
                "Schalte den Chaos-Vergleich ein: Die Kopie bleibt lange dicht am Original, die Acht ist "
                "gutmütig. Wechsle dann das Rechenverfahren auf Euler: Die Acht franst aus, weil sich "
                "die kleinen Fehler jedes Schritts aufsummieren."};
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
    float yaw = 0.7f, pitch = 0.55f, dist = 4.0f;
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
        if (autoRotate) yaw += 0.12f * dt;
        const float wheel = mouseOverUi ? 0.0f : GetMouseWheelMove();
        if (wheel != 0) dist = Clamp(dist * powf(0.88f, wheel), 0.02f, 400.0f);
        if (IsKeyDown(KEY_PAGE_UP)) dist = Clamp(dist * powf(0.3f, dt), 0.02f, 400.0f);
        if (IsKeyDown(KEY_PAGE_DOWN)) dist = Clamp(dist * powf(3.0f, dt), 0.02f, 400.0f);

        // Weich dem Ziel folgen (unabhängig von der Bildrate)
        target = Vector3Lerp(target, desiredTarget, 1.0f - expf(-10.0f * dt));
        cam.target = target;
        cam.position = Vector3Add(target, {dist * cosf(pitch) * sinf(yaw), dist * sinf(pitch),
                                           dist * cosf(pitch) * cosf(yaw)});
    }
};

Texture2D makeGlowTexture(int size) {
    Image img = GenImageColor(size, size, BLANK);
    Color* px = (Color*)img.data;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float dx = (x + 0.5f) / size * 2 - 1, dy = (y + 0.5f) / size * 2 - 1;
            const float d = sqrtf(dx * dx + dy * dy);
            float a = 0.75f * expf(-d * d * 7.0f) + 0.35f * expf(-d * d * 40.0f);
            a *= 1.0f - Clamp((d - 0.85f) / 0.15f, 0.0f, 1.0f);  // weich auf 0 am Rand
            px[y * size + x] = {255, 255, 255, (unsigned char)(Clamp(a, 0, 1) * 255)};
        }
    }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    return tex;
}

// ---------------------------------------------------------------------------
// Anwendungszustand
// ---------------------------------------------------------------------------
struct App {
    int presetId = 0;
    Preset preset;
    std::array<std::string, kPresetCount> presetNames;
    Simulation sim, ghost;
    Integrator integrator = Integrator::VelocityVerlet;
    bool paused = false, chaos = false, showTrails = true, showGrid = true, showSidebar = true;
    bool autoRotate = false, lagging = false;
    int speedExp = 0;  // Zeitraffer = 2^speedExp
    int follow = 0;    // 0 = Schwerpunkt, 1..3 = Körper
    long long stepsLastFrame = 0;
    std::array<Trail, 3> trails, ghostTrails;
    std::vector<float> chaosLog;  // log10(Abstand) über die Zeit
    double chaosDist = 0;
    OrbitCamera camera;

    App() {
        for (int i = 0; i < kPresetCount; ++i) presetNames[i] = makePreset(i).name;
    }

    double speed() const { return std::ldexp(1.0, speedExp); }
    float trailSpacing() const { return (float)preset.viewDistance * 0.0015f; }

    void spawnGhost() {
        ghost = sim;
        ghost.bodies[0].pos.x += kChaosPerturbation;
        ghost.refresh();
        for (auto& t : ghostTrails) t.clear();
        chaosLog.clear();
        chaosDist = positionDistance(sim, ghost);
    }

    void load(int id, bool resetCamera) {
        presetId = id;
        preset = makePreset(id);
        sim.integrator = integrator;
        sim.reset(preset.bodies);
        for (auto& t : trails) t.clear();
        if (chaos) spawnGhost();
        lagging = false;
        if (resetCamera) {
            camera.dist = (float)preset.viewDistance * 1.3f;  // etwas Abstand wegen der Seitenleisten
            speedExp = 0;
            follow = 0;
        }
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
    void faster() { speedExp = std::min(speedExp + 1, 6); }
    void slower() { speedExp = std::max(speedExp - 1, -5); }

    Vec3 followTarget() const { return follow == 0 ? sim.centerOfMass() : sim.bodies[follow - 1].pos; }
    std::string followName() const { return follow == 0 ? "Schwerpunkt" : bodyName(presetId, follow - 1); }

    void handleKeys() {
        for (int i = 0; i < kPresetCount; ++i)
            if (IsKeyPressed(KEY_ONE + i)) load(i, true);
        if (IsKeyPressed(KEY_SPACE)) paused = !paused;
        if (IsKeyPressed(KEY_R)) load(presetId, false);
        if (IsKeyPressed(KEY_E))
            setIntegrator(integrator == Integrator::VelocityVerlet ? Integrator::Euler : Integrator::VelocityVerlet);
        if (IsKeyPressed(KEY_C)) toggleChaos();
        if (IsKeyPressed(KEY_T)) showTrails = !showTrails;
        if (IsKeyPressed(KEY_G)) showGrid = !showGrid;
        if (IsKeyPressed(KEY_H)) showSidebar = !showSidebar;
        if (IsKeyPressed(KEY_A)) autoRotate = !autoRotate;
        if (IsKeyPressed(KEY_F)) follow = (follow + 1) % 4;
        if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD) || IsKeyPressed(KEY_RIGHT_BRACKET))
            faster();
        if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressed(KEY_SLASH))
            slower();
    }

    void recordTrails() {
        const float s = trailSpacing();
        for (int i = 0; i < 3; ++i) {
            trails[i].push(toRender(sim.bodies[i].pos), s);
            if (chaos) ghostTrails[i].push(toRender(ghost.bodies[i].pos), s);
        }
    }

    void simulate(float frameDt) {
        stepsLastFrame = 0;
        if (paused) return;
        const long long s0 = sim.steps;
        const double dT = frameDt * preset.timeScale * speed();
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
};

// ---------------------------------------------------------------------------
// Hintergrund
// ---------------------------------------------------------------------------
struct Starfield {
    std::vector<Vector3> dirs;
    std::vector<float> size;
    std::vector<unsigned char> bright;

    Starfield() {
        std::mt19937 rng(7);
        std::normal_distribution<float> n(0, 1);
        std::uniform_real_distribution<float> u(0, 1);
        for (int i = 0; i < 1800; ++i) {
            dirs.push_back(Vector3Normalize({n(rng), n(rng), n(rng)}));
            const float r = u(rng);
            size.push_back(0.6f + 2.2f * r * r * r);
            bright.push_back((unsigned char)(60 + 160 * u(rng)));
        }
    }

    void draw(const Camera3D& cam, Texture2D glow) const {
        const float R = 500.0f;
        for (size_t i = 0; i < dirs.size(); ++i) {
            const Vector3 p = Vector3Add(cam.position, Vector3Scale(dirs[i], R));
            const unsigned char b = bright[i];
            DrawBillboard(cam, glow, p, size[i], Color{b, b, (unsigned char)std::min(255, b + 30), 255});
        }
    }
};

void drawGrid(Vector3 center, float extent) {
    // Feines Gitter in der Bahnebene, nach außen ausgeblendet
    const int n = 24;
    const float step = extent / n * 2;
    rlBegin(RL_LINES);
    for (int i = -n; i <= n; ++i) {
        const float off = i * step;
        const float fade = 1.0f - fabsf((float)i) / n;
        const unsigned char a = (unsigned char)(28 * fade * fade);
        rlColor4ub(110, 130, 190, a);
        rlVertex3f(center.x + off, center.y, center.z - extent * 2);
        rlVertex3f(center.x + off, center.y, center.z + extent * 2);
        rlVertex3f(center.x - extent * 2, center.y, center.z + off);
        rlVertex3f(center.x + extent * 2, center.y, center.z + off);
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
// Kleine Immediate-Mode-Oberfläche: Panels, Text mit Umbruch, Knöpfe
// ---------------------------------------------------------------------------
struct Ui {
    Font regular{}, bold{};
    std::vector<Rectangle> rects, prevRects;  // Flächen der Oberfläche (für Maus-Abfrage)
    float scale = 1;                          // Pixel pro UI-Einheit (Retina im Browser: 2)
    bool clicked = false;                     // linke Maustaste in diesem Frame gedrückt
    Vector2 clickPos{};                       // wo gedrückt wurde (UI-Koordinaten)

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

    static float roundness(Rectangle r, float radius) { return 2.0f * radius / std::min(r.width, r.height); }

    void panel(Rectangle r) {
        rects.push_back(r);
        DrawRectangleRounded(r, roundness(r, 12), 8, kPanelBg);
        DrawRectangleRoundedLinesEx(r, roundness(r, 12), 8, 1.0f, kPanelBorder);
    }

    float width(const std::string& s, float size, bool b = false) const {
        return MeasureTextEx(b ? bold : regular, s.c_str(), size, 0).x;
    }
    void text(const std::string& s, float x, float y, float size, Color c, bool b = false) const {
        DrawTextEx(b ? bold : regular, s.c_str(), {floorf(x), floorf(y)}, size, 0, c);
    }

    // Text mit Zeilenumbruch; gibt die Höhe zurück. draw=false misst nur.
    float wrap(const std::string& s, float x, float y, float w, float size, Color c, bool draw = true) const {
        const float lh = size * 1.35f;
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
                if (!line.empty() && width(cand, size) > w) {
                    if (draw) text(line, x, yy, size, c);
                    yy += lh;
                    line = word;
                } else {
                    line = cand;
                }
                p = q + 1;
            }
            if (draw) text(line, x, yy, size, c);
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
        Color bg = active ? kAccent : Color{38, 42, 56, 255};
        if (hover) bg = active ? Color{90, 140, 245, 255} : Color{56, 62, 82, 255};
        DrawRectangleRounded(r, roundness(r, 7), 6, bg);
        const float size = 16;
        const float ty = r.y + (r.height - size) / 2 - 1;
        if (key.empty()) {
            text(label, r.x + (r.width - width(label, size)) / 2, ty, size, kText);
        } else {
            text(label, r.x + 12, ty, size, kText);
            const Color kc = active ? Color{215, 228, 255, 220} : kMuted;
            text(key, r.x + r.width - 12 - width(key, 14), ty + 1, 14, kc);
        }
        return hit;
    }

    void heading(const std::string& title, float x, float& y) const {
        text(title, x, y, 13, kMuted, true);
        y += 21;
    }
};

// Linke Spalte: Erklärung, Beispielauswahl, Legende. Gibt die rechte Kante zurück.
float drawSidebar(App& app, Ui& ui) {
    const float H = ui.H();
    if (!app.showSidebar) {
        if (ui.button({16, 16, 210, 36}, "Erklärung einblenden", false, "H")) app.showSidebar = true;
        return 0;
    }
    const Rectangle p{16, 16, 370, H - 32};
    ui.panel(p);
    ui.scissor({p.x, p.y, p.width, p.height - 64});

    const float x = p.x + 20, w = p.width - 40;
    float y = p.y + 18;
    ui.text("Dreikörperproblem", x, y, 27, kText, true);
    y += 38;
    y += ui.wrap(kIntro, x, y, w, 15, kMuted) + 12;

    ui.heading("BEISPIEL WÄHLEN", x, y);
    for (int i = 0; i < kPresetCount; ++i) {
        if (ui.button({x, y, w, 34}, app.presetNames[i], i == app.presetId, std::to_string(i + 1))) app.load(i, true);
        y += 40;
    }
    y += 10;

    const PresetText t = presetText(app.presetId);
    ui.heading("WAS PASSIERT HIER?", x, y);
    y += ui.wrap(t.what, x, y, w, 16, kText) + 12;
    ui.heading("PROBIER MAL", x, y);
    y += ui.wrap(t.tryThis, x, y, w, 16, kText) + 12;

    ui.heading("DIE KÖRPER", x, y);
    const auto colors = presetColors(app.presetId);
    for (int i = 0; i < 3; ++i) {
        DrawCircleV({x + 8, y + 10}, 7, colors[i]);
        ui.text(bodyName(app.presetId, i), x + 26, y, 16, kText);
        const std::string m = "Masse " + massText(app.sim.bodies[i].m);
        ui.text(m, x + w - ui.width(m, 16), y, 16, kMuted);
        y += 26;
    }
    ui.wrap("Größere Kugel = größere Masse. Die Linien zeigen den zuletzt zurückgelegten Weg.", x, y + 4, w, 14,
            kMuted);
    EndScissorMode();

    // Ausblenden-Knopf immer am unteren Rand
    if (ui.button({x, p.y + p.height - 50, w, 34}, "Erklärung ausblenden", false, "H")) app.showSidebar = false;
    return p.x + p.width;
}

// Untere Leiste mit allen Bedienelementen. Gibt die Oberkante zurück.
float drawControls(App& app, Ui& ui, float left, float right) {
    struct Item {
        float w;
        bool gap;
        std::function<void(Rectangle)> draw;
    };
    std::vector<Item> items;
    auto label = [&](const std::string& s) {
        items.push_back({ui.width(s, 15) + 4, true, [&ui, s](Rectangle r) {
                             ui.text(s, r.x, r.y + (r.height - 15) / 2, 15, kMuted);
                         }});
    };

    items.push_back({128, false, [&](Rectangle r) {
                         if (ui.button(r, app.paused ? "Weiter" : "Pause", app.paused, "Leer")) app.paused = !app.paused;
                     }});
    items.push_back({122, false, [&](Rectangle r) {
                         if (ui.button(r, "Neustart", false, "R")) app.load(app.presetId, false);
                     }});
    label("Tempo");
    items.push_back({34, false, [&](Rectangle r) { if (ui.button(r, "−")) app.slower(); }});
    items.push_back({54, false, [&](Rectangle r) {
                         const std::string s = app.speedExp >= 0 ? std::to_string(1 << app.speedExp) + "×"
                                                                 : "1/" + std::to_string(1 << -app.speedExp) + "×";
                         ui.text(s, r.x + (r.width - ui.width(s, 17, true)) / 2, r.y + (r.height - 17) / 2, 17, kText,
                                 true);
                     }});
    items.push_back({34, false, [&](Rectangle r) { if (ui.button(r, "+")) app.faster(); }});
    label("Rechenverfahren");
    items.push_back({80, false, [&](Rectangle r) {
                         if (ui.button(r, "Verlet", app.integrator == Integrator::VelocityVerlet))
                             app.setIntegrator(Integrator::VelocityVerlet);
                     }});
    items.push_back({74, false, [&](Rectangle r) {
                         if (ui.button(r, "Euler", app.integrator == Integrator::Euler)) app.setIntegrator(Integrator::Euler);
                     }});
    items.push_back({178, true, [&](Rectangle r) {
                         if (ui.button(r, "Chaos-Vergleich", app.chaos, "C")) app.toggleChaos();
                     }});
    items.push_back({102, true, [&](Rectangle r) {
                         if (ui.button(r, "Spuren", app.showTrails, "T")) app.showTrails = !app.showTrails;
                     }});
    items.push_back({96, false, [&](Rectangle r) {
                         if (ui.button(r, "Gitter", app.showGrid, "G")) app.showGrid = !app.showGrid;
                     }});
    items.push_back({232, true, [&](Rectangle r) {
                         if (ui.button(r, "Kamera folgt: " + app.followName(), false, "F")) app.follow = (app.follow + 1) % 4;
                     }});

    // Fließlayout: Zeilen umbrechen, wenn der Platz nicht reicht
    const float pad = 12, rowH = 34, rowGap = 8;
    const float innerLeft = left + pad, innerRight = right - pad;
    std::vector<Rectangle> placed;
    float x = innerLeft, row = 0;
    for (const auto& it : items) {
        if (x > innerLeft) x += it.gap ? 20 : 8;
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
    ui.text(hint, left + (right - left - ui.width(hint, 14)) / 2, top - 26, 14, Color{148, 156, 176, 200});
    return top;
}

// Rechte Spalte: Messwerte mit Erklärung.
void drawMetrics(App& app, Ui& ui, float maxBottom) {
    const float W = ui.W();
    const float pw = 320, px = W - pw - 16, py = 16;
    const float x = px + 18, w = pw - 36;

    struct Block {
        std::string label, value, badge;
        Color valueColor, badgeColor;
        std::string explain;
    };
    std::vector<Block> blocks;

    const double tPerSec = app.preset.timeScale * app.speed();
    blocks.push_back({"Simulierte Zeit", fixed(app.sim.t, 2), app.paused ? "angehalten" : "", kText, kWarn,
                      "Bei diesem Tempo vergehen pro Sekunde " + readable(tPerSec) + " Zeiteinheiten."});

    const bool verlet = app.integrator == Integrator::VelocityVerlet;
    blocks.push_back({"Rechenverfahren", verlet ? "Velocity Verlet" : "Expliziter Euler", "", verlet ? kText : kWarn,
                      kText,
                      verlet ? "Genaues Verfahren: hält die Energie auch über lange Zeit fast perfekt."
                             : "Einfachstes Verfahren: Jeder Schritt macht einen kleinen Fehler, und die Fehler "
                               "summieren sich auf."});

    const double err = app.sim.relEnergyError();
    const char* quality = err < 1e-6 ? "sehr genau" : err < 1e-3 ? "brauchbar" : "ungenau";
    const Color qc = err < 1e-6 ? kGood : err < 1e-3 ? kWarn : kBad;
    blocks.push_back({"Energiefehler", percent(err), quality, qc, qc,
                      "Die Gesamtenergie müsste exakt gleich bleiben. Jede Abweichung ist ein Fehler der "
                      "Rechnung, nicht der Physik."});

    std::string stepText = "Wird bei engen Begegnungen automatisch kleiner, damit nichts übersprungen wird. Gerade " +
                           grouped((double)app.stepsLastFrame) + " Rechenschritte pro Bild.";
    if (app.lagging) stepText += " Der Rechner kommt nicht hinterher, deshalb läuft es kurz langsamer.";
    blocks.push_back({"Schrittweite", readable(app.sim.lastDt), app.lagging ? "Zeitlupe" : "", kText, kWarn, stepText});

    if (app.chaos) {
        const double factor = app.chaosDist / kChaosPerturbation;
        const std::string grown = factor < 10 ? fixed(factor, 1) + "-fach" : factor < 1e9 ? grouped(factor) + "-fach"
                                                                                       : sci(factor) + "-fach";
        blocks.push_back({"Abstand zur Kopie", readable(app.chaosDist), grown, Color{255, 150, 225, 255}, kMuted,
                          "Die halbtransparente Kopie startete nur 0,000001 versetzt. Steigt die Kurve unten "
                          "gleichmäßig an, wächst der Unterschied exponentiell: Das ist Chaos."});
    }

    const std::string tip = "Tipp: Schalte unten den Chaos-Vergleich ein, um zu sehen, wie empfindlich das System ist.";
    const float graphH = 110;

    // Höhe vorab messen
    float h = 18 + 34;
    for (const auto& b : blocks) h += 20 + 28 + ui.wrap(b.explain, 0, 0, w, 14, kMuted, false) + 12;
    h += app.chaos ? graphH + 30 : ui.wrap(tip, 0, 0, w, 14, kMuted, false);
    h += 10;
    h = std::min(h, maxBottom - py);

    const Rectangle p{px, py, pw, h};
    ui.panel(p);
    ui.scissor(p);
    float y = py + 18;
    ui.text("Messwerte", x, y, 22, kText, true);
    y += 34;
    for (const auto& b : blocks) {
        ui.text(b.label, x, y, 14, kMuted, true);
        y += 20;
        ui.text(b.value, x, y, 22, b.valueColor, true);
        if (!b.badge.empty()) ui.text(b.badge, x + w - ui.width(b.badge, 15, true), y + 4, 15, b.badgeColor, true);
        y += 28;
        y += ui.wrap(b.explain, x, y, w, 14, kMuted) + 12;
    }

    if (app.chaos) {
        // Verlauf des Abstands, logarithmisch: jede Gitterlinie = Faktor 100
        const float gx = x + 44, gw = w - 44, gy = y + 4;
        const float lo = -7, hi = 1;
        for (int e = 0; e >= -6; e -= 2) {
            const float yy = gy + graphH - (e - lo) / (hi - lo) * graphH;
            DrawLineV({gx, yy}, {gx + gw, yy}, Color{255, 255, 255, 22});
            const std::string lab = e == 0 ? "1" : e == -2 ? "0,01" : "10" + superscript(e);
            ui.text(lab, gx - 8 - ui.width(lab, 13), yy - 8, 13, kMuted);
        }
        const size_t n = app.chaosLog.size();
        for (size_t i = 1; i < n; ++i) {
            auto pt = [&](size_t k) {
                const float v = Clamp(app.chaosLog[k], lo, hi);
                return Vector2{gx + (float)k / (kChaosHistory - 1) * gw, gy + graphH - (v - lo) / (hi - lo) * graphH};
            };
            DrawLineEx(pt(i - 1), pt(i), 2.0f, Color{255, 120, 220, 255});
        }
        ui.text("Abstand im Zeitverlauf (logarithmisch)", gx, gy + graphH + 6, 13, kMuted);
    } else {
        ui.wrap(tip, x, y, w, 14, kMuted);
    }
    EndScissorMode();
}

// ---------------------------------------------------------------------------
// Hauptschleife
// ---------------------------------------------------------------------------
Font loadFont(const unsigned char* data, unsigned int size, int px) {
    std::vector<int> cps;
    for (int c = 32; c < 127; ++c) cps.push_back(c);
    for (int c = 160; c < 256; ++c) cps.push_back(c);  // Umlaute, ß, ×, °, ², ³, ·
    for (int c : {0x2013, 0x2014, 0x2019, 0x201E, 0x201C, 0x2026, 0x2192, 0x2194, 0x2212, 0x2248, 0x0394, 0x03B7,
                  0x2070, 0x2074, 0x2075, 0x2076, 0x2077, 0x2078, 0x2079, 0x207B})
        cps.push_back(c);
    Font f = LoadFontFromMemory(".ttf", data, (int)size, px, cps.data(), (int)cps.size());
    GenTextureMipmaps(&f.texture);
    SetTextureFilter(f.texture, TEXTURE_FILTER_TRILINEAR);
    return f;
}

// Gesamter Zustand an einem Ort, damit die Hauptschleife auch als
// Browser-Callback (emscripten_set_main_loop) laufen kann.
struct Globals {
    Shader shader{};
    int viewPosLoc = -1;
    Model sphere{};
    Texture2D glow{};
    Starfield stars;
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
    app.camera.update(toRender(app.followTarget()), frameDt, app.autoRotate, mouseOverUi, g.ui.clicked);
    const Camera3D& cam = app.camera.cam;
    const auto colors = presetColors(app.presetId);

    const float viewPos[3] = {cam.position.x, cam.position.y, cam.position.z};
    SetShaderValue(g.shader, g.viewPosLoc, viewPos, SHADER_UNIFORM_VEC3);

    BeginDrawing();
    ClearBackground(Color{5, 6, 14, 255});
    BeginMode3D(cam);

    // Hintergrund und Spuren: additiv, ohne Tiefe zu schreiben
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    g.stars.draw(cam, g.glow);
    if (app.showGrid) drawGrid(toRender(app.sim.centerOfMass()), (float)app.preset.viewDistance);
    if (app.showTrails) {
        for (int i = 0; i < 3; ++i) {
            drawTrail(app.trails[i], toRender(app.sim.bodies[i].pos), colors[i], 0.9f);
            if (app.chaos) drawTrail(app.ghostTrails[i], toRender(app.ghost.bodies[i].pos), colors[i], 0.3f);
        }
    }
    EndBlendMode();
    rlEnableDepthMask();

    // Kugeln
    for (int i = 0; i < 3; ++i) {
        const float r = (float)(app.preset.radiusScale * std::cbrt(app.sim.bodies[i].m));
        DrawModel(g.sphere, toRender(app.sim.bodies[i].pos), r, colors[i]);
    }
    rlDisableDepthMask();
    if (app.chaos) {
        for (int i = 0; i < 3; ++i) {
            const float r = (float)(app.preset.radiusScale * std::cbrt(app.ghost.bodies[i].m));
            DrawModel(g.sphere, toRender(app.ghost.bodies[i].pos), r, Fade(colors[i], 0.35f));
        }
    }

    // Leuchten
    BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < 3; ++i) {
        const float r = (float)(app.preset.radiusScale * std::cbrt(app.sim.bodies[i].m));
        DrawBillboard(cam, g.glow, toRender(app.sim.bodies[i].pos), r * 9.0f, colors[i]);
        if (app.chaos) DrawBillboard(cam, g.glow, toRender(app.ghost.bodies[i].pos), r * 6.0f, Fade(colors[i], 0.35f));
    }
    EndBlendMode();
    rlEnableDepthMask();
    EndMode3D();

    // Oberfläche
    g.ui.beginFrame();
    const float W = g.ui.W();
    const float sidebarRight = drawSidebar(app, g.ui);
    const float barLeft = sidebarRight > 0 ? sidebarRight + 16 : 16;
    const float barTop = drawControls(app, g.ui, barLeft, W - 16);
    // Messwerte nur, wenn neben Erklärung und Szene noch Platz ist
    if (W >= 1000 || (!app.showSidebar && W >= 760)) drawMetrics(app, g.ui, barTop - 40);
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
    const std::string fs = std::string(kFSHeader) + kSphereFS;
    g.shader = LoadShaderFromMemory(vs.c_str(), fs.c_str());
    g.viewPosLoc = GetShaderLocation(g.shader, "viewPos");
    g.sphere = LoadModelFromMesh(GenMeshSphere(1.0f, 32, 32));
    g.sphere.materials[0].shader = g.shader;
    g.glow = makeGlowTexture(128);
    g.ui.regular = loadFont(kFontRegular, kFontRegular_size, 48);
    g.ui.bold = loadFont(kFontSemibold, kFontSemibold_size, 48);
    g.app.showSidebar = GetScreenWidth() >= 760;
    installClickLatch();
    g.app.load(0, true);

#if defined(__EMSCRIPTEN__)
    emscripten_set_main_loop(frame, 0, 1);  // kehrt nicht zurück
#else
    while (!WindowShouldClose()) frame();
    UnloadFont(g.ui.regular);
    UnloadFont(g.ui.bold);
    UnloadTexture(g.glow);
    UnloadModel(g.sphere);
    UnloadShader(g.shader);
    CloseWindow();
#endif
    return 0;
}
