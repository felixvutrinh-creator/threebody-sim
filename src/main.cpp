// main.cpp – raylib-Visualisierung des Dreikörperproblems.
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "sim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace {

// ---------------------------------------------------------------------------
// Konstanten
// ---------------------------------------------------------------------------
constexpr int kTrailCapacity = 2400;
constexpr int kChunksPerFrame = 12;        // Unterteilung pro Frame -> glatte Spuren bei schnellen Vorbeiflügen
constexpr int kStepBudgetPerFrame = 240000; // max. Integrationsschritte pro Simulation und Frame
constexpr double kChaosPerturbation = 1e-6;
constexpr int kChaosHistory = 360;

// Physik-Ebene xy -> Render-Ebene xz (y zeigt nach oben). Eigentliche Drehung, keine Spiegelung.
Vector3 toRender(const Vec3& p) { return {(float)p.x, (float)p.z, (float)-p.y}; }

// ---------------------------------------------------------------------------
// Shader: emissive Kugel mit heißem Kern und farbigem Rand
// ---------------------------------------------------------------------------
// Desktop: GLSL 330 (OpenGL 3.3). Web: GLSL ES 100 (WebGL 1). Der Shader-Rumpf ist derselbe.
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

    OrbitCamera() {
        cam.up = {0, 1, 0};
        cam.fovy = 45.0f;
        cam.projection = CAMERA_PERSPECTIVE;
    }

    void update(Vector3 desiredTarget, float dt, bool autoRotate) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            const Vector2 d = GetMouseDelta();
            yaw -= d.x * 0.006f;
            pitch = Clamp(pitch + d.y * 0.006f, -1.5f, 1.5f);
        }
        if (autoRotate) yaw += 0.12f * dt;
        const float wheel = GetMouseWheelMove();
        if (wheel != 0) dist = Clamp(dist * powf(0.88f, wheel), 0.02f, 400.0f);
        if (IsKeyDown(KEY_PAGE_UP)) dist = Clamp(dist * powf(0.3f, dt), 0.02f, 400.0f);
        if (IsKeyDown(KEY_PAGE_DOWN)) dist = Clamp(dist * powf(3.0f, dt), 0.02f, 400.0f);

        // Weich dem Ziel folgen (rahmenratenunabhängig)
        target = Vector3Lerp(target, desiredTarget, 1.0f - expf(-10.0f * dt));
        cam.target = target;
        cam.position = Vector3Add(target, {dist * cosf(pitch) * sinf(yaw), dist * sinf(pitch),
                                           dist * cosf(pitch) * cosf(yaw)});
    }
};

// ---------------------------------------------------------------------------
// Farbschema pro Preset
// ---------------------------------------------------------------------------
std::array<Color, 3> presetColors(int id) {
    switch (id) {
    case 2: return {Color{255, 196, 80, 255}, Color{80, 160, 255, 255}, Color{210, 210, 225, 255}};
    case 3: return {Color{255, 110, 90, 255}, Color{120, 255, 160, 255}, Color{110, 170, 255, 255}};
    default: return {Color{255, 150, 60, 255}, Color{70, 200, 255, 255}, Color{240, 90, 220, 255}};
    }
}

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
    Simulation sim, ghost;
    Integrator integrator = Integrator::VelocityVerlet;
    bool paused = false, chaos = false, showTrails = true, showGrid = true, showHelp = true, autoRotate = false;
    bool lagging = false;
    int speedExp = 0;   // Zeitraffer = 2^speedExp
    int follow = 0;     // 0 = Schwerpunkt, 1..3 = Körper
    long long stepsLastFrame = 0;
    std::array<Trail, 3> trails, ghostTrails;
    std::vector<float> chaosLog;  // log10(Abstand) über die Zeit
    double chaosDist = 0;
    OrbitCamera camera;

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
            camera.dist = (float)preset.viewDistance;
            speedExp = 0;
            follow = 0;
        }
    }

    Vec3 followTarget() const { return follow == 0 ? sim.centerOfMass() : sim.bodies[follow - 1].pos; }

    void handleInput() {
        for (int i = 0; i < kPresetCount; ++i)
            if (IsKeyPressed(KEY_ONE + i)) load(i, true);
        if (IsKeyPressed(KEY_SPACE)) paused = !paused;
        if (IsKeyPressed(KEY_R)) load(presetId, false);
        if (IsKeyPressed(KEY_E)) {
            // Integrator wechseln und neu starten, damit der Energiefehler sauber vergleichbar ist
            integrator = integrator == Integrator::VelocityVerlet ? Integrator::Euler : Integrator::VelocityVerlet;
            load(presetId, false);
        }
        if (IsKeyPressed(KEY_C)) {
            chaos = !chaos;
            if (chaos) spawnGhost();
        }
        if (IsKeyPressed(KEY_T)) showTrails = !showTrails;
        if (IsKeyPressed(KEY_G)) showGrid = !showGrid;
        if (IsKeyPressed(KEY_H)) showHelp = !showHelp;
        if (IsKeyPressed(KEY_A)) autoRotate = !autoRotate;
        if (IsKeyPressed(KEY_F)) follow = (follow + 1) % 4;
        if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD) || IsKeyPressed(KEY_RIGHT_BRACKET))
            speedExp = std::min(speedExp + 1, 6);
        if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressed(KEY_SLASH))
            speedExp = std::max(speedExp - 1, -5);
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
// Zeichnen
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

Color energyColor(double err) {
    if (err < 1e-6) return Color{120, 255, 160, 255};
    if (err < 1e-3) return Color{255, 220, 100, 255};
    return Color{255, 100, 90, 255};
}

void drawHud(const App& app) {
    const int x = 16, y = 16, w = 400;
    const int lineH = 22;
    int lines = 8 + (app.chaos ? 1 : 0);
    DrawRectangleRounded({(float)x - 8, (float)y - 8, (float)w, (float)(lines * lineH + 12)}, 0.08f, 8, Fade(BLACK, 0.55f));

    const Color dim{170, 180, 200, 255}, white{235, 240, 255, 255};
    int ly = y;
    auto row = [&](const char* label, const char* value, Color c) {
        DrawText(label, x, ly, 18, dim);
        DrawText(value, x + 160, ly, 18, c);
        ly += lineH;
    };

    DrawText(TextFormat("%d  %s", app.presetId + 1, app.preset.name.c_str()), x, ly, 22, white);
    ly += lineH + 4;
    row("Integrator", integratorName(app.integrator),
        app.integrator == Integrator::Euler ? Color{255, 160, 90, 255} : white);
    row("Zeit t", TextFormat("%.3f", app.sim.t), white);
    const double err = app.sim.relEnergyError();
    row("|dE/E0|", TextFormat("%.3e", err), energyColor(err));
    row("Zeitraffer", app.speedExp >= 0 ? TextFormat("%dx%s", 1 << app.speedExp, app.paused ? "  (Pause)" : "")
                                        : TextFormat("1/%dx%s", 1 << -app.speedExp, app.paused ? "  (Pause)" : ""),
        app.paused ? Color{255, 220, 100, 255} : white);
    row("dt", TextFormat("%.2e", app.sim.lastDt), white);
    row("Schritte/Frame",
        TextFormat("%lld%s", app.stepsLastFrame, app.lagging ? "  (Budget!)" : ""),
        app.lagging ? Color{255, 220, 100, 255} : white);
    static const char* followNames[] = {"Schwerpunkt", "Koerper 1", "Koerper 2", "Koerper 3"};
    row("Kamera folgt", followNames[app.follow], white);
    if (app.chaos) row("Chaos |dr|", TextFormat("%.3e  (x%.1e)", app.chaosDist, app.chaosDist / kChaosPerturbation), Color{255, 140, 220, 255});

    // Info-Zeile unten links
    DrawText(app.preset.info.c_str(), x, GetScreenHeight() - 30, 18, dim);

    // Chaos-Verlauf: log10 des Abstands
    if (app.chaos && app.chaosLog.size() > 1) {
        const int gw = 300, gh = 120;
        const int gx = GetScreenWidth() - gw - 24, gy = GetScreenHeight() - gh - 48;
        DrawRectangleRounded({(float)gx - 10, (float)gy - 28, (float)gw + 20, (float)gh + 44}, 0.08f, 8, Fade(BLACK, 0.55f));
        DrawText("log10 |dr|  Original vs. Kopie", gx, gy - 22, 16, dim);
        const float lo = -7, hi = 1;
        for (int e = (int)lo; e <= (int)hi; e += 2) {
            const float yy = gy + gh - (e - lo) / (hi - lo) * gh;
            DrawLine(gx, (int)yy, gx + gw, (int)yy, Fade(dim, 0.15f));
            DrawText(TextFormat("%d", e), gx - 2 + gw - 18, (int)yy - 14, 12, Fade(dim, 0.7f));
        }
        const size_t n = app.chaosLog.size();
        for (size_t i = 1; i < n; ++i) {
            auto pt = [&](size_t k) {
                const float v = Clamp(app.chaosLog[k], lo, hi);
                return Vector2{gx + (float)k / (kChaosHistory - 1) * gw, gy + gh - (v - lo) / (hi - lo) * gh};
            };
            DrawLineEx(pt(i - 1), pt(i), 2.0f, Color{255, 120, 220, 255});
        }
    }

    // Tastenbelegung
    if (app.showHelp) {
        static const char* keys[] = {
            "1-4      Preset",          "Leertaste Pause",          "R        Reset",
            "E        Verlet / Euler",  "C        Chaos-Modus",     "+/- Pfeile  Zeitraffer",
            "F        Kamera-Ziel",     "Maus     drehen / Rad zoom","T  Spuren   G  Gitter",
            "A        Auto-Rotation",   "H        Hilfe aus",
        };
        const int n = sizeof(keys) / sizeof(keys[0]);
        // Schmales Fenster: Hilfe unter das HUD statt daneben, damit nichts überlappt
        const int kw = 270;
        const bool narrow = GetScreenWidth() < x + w + kw + 24;
        const int kx = narrow ? x : GetScreenWidth() - kw - 16;
        const int ky = narrow ? y + lines * lineH + 24 : 16;
        DrawRectangleRounded({(float)kx - 8, (float)ky - 8, (float)kw, (float)(n * 20 + 12)}, 0.08f, 8, Fade(BLACK, 0.55f));
        for (int i = 0; i < n; ++i) DrawText(keys[i], kx, ky + i * 20, 16, dim);
    }

    DrawText(TextFormat("%d FPS", GetFPS()), GetScreenWidth() - 80, GetScreenHeight() - 26, 16, Fade(dim, 0.7f));
}

}  // namespace

// Gesamter Zustand an einem Ort, damit die Hauptschleife auch als
// Browser-Callback (emscripten_set_main_loop) laufen kann.
struct Globals {
    Shader shader{};
    int viewPosLoc = -1;
    Model sphere{};
    Texture2D glow{};
    Starfield stars;
    App app;
};
Globals* gState = nullptr;

void frame() {
    Globals& g = *gState;
    const float frameDt = std::min(GetFrameTime(), 1.0f / 20.0f);
    g.app.handleInput();
    g.app.simulate(frameDt);
    g.app.camera.update(toRender(g.app.followTarget()), frameDt, g.app.autoRotate);
    const Camera3D& cam = g.app.camera.cam;
    const auto colors = presetColors(g.app.presetId);

    const float viewPos[3] = {cam.position.x, cam.position.y, cam.position.z};
    SetShaderValue(g.shader, g.viewPosLoc, viewPos, SHADER_UNIFORM_VEC3);

    BeginDrawing();
    ClearBackground(Color{5, 6, 14, 255});
    BeginMode3D(cam);

    // Hintergrund und Spuren: additiv, ohne Tiefe zu schreiben
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    g.stars.draw(cam, g.glow);
    if (g.app.showGrid) drawGrid(toRender(g.app.sim.centerOfMass()), (float)g.app.preset.viewDistance);
    if (g.app.showTrails) {
        for (int i = 0; i < 3; ++i) {
            drawTrail(g.app.trails[i], toRender(g.app.sim.bodies[i].pos), colors[i], 0.9f);
            if (g.app.chaos) drawTrail(g.app.ghostTrails[i], toRender(g.app.ghost.bodies[i].pos), colors[i], 0.3f);
        }
    }
    EndBlendMode();
    rlEnableDepthMask();

    // Kugeln
    for (int i = 0; i < 3; ++i) {
        const float r = (float)(g.app.preset.radiusScale * std::cbrt(g.app.sim.bodies[i].m));
        DrawModel(g.sphere, toRender(g.app.sim.bodies[i].pos), r, colors[i]);
    }
    rlDisableDepthMask();
    if (g.app.chaos) {
        for (int i = 0; i < 3; ++i) {
            const float r = (float)(g.app.preset.radiusScale * std::cbrt(g.app.ghost.bodies[i].m));
            DrawModel(g.sphere, toRender(g.app.ghost.bodies[i].pos), r, Fade(colors[i], 0.35f));
        }
    }

    // Leuchten
    BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < 3; ++i) {
        const float r = (float)(g.app.preset.radiusScale * std::cbrt(g.app.sim.bodies[i].m));
        DrawBillboard(cam, g.glow, toRender(g.app.sim.bodies[i].pos), r * 9.0f, colors[i]);
        if (g.app.chaos)
            DrawBillboard(cam, g.glow, toRender(g.app.ghost.bodies[i].pos), r * 6.0f, Fade(colors[i], 0.35f));
    }
    EndBlendMode();
    rlEnableDepthMask();

    EndMode3D();
    drawHud(g.app);
    EndDrawing();
}

int main() {
#if defined(__EMSCRIPTEN__)
    // Im Browser füllt die Canvas das Fenster; HIGHDPI/VSYNC regelt der Browser selbst.
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE);
    InitWindow(EM_ASM_INT({ return window.innerWidth; }), EM_ASM_INT({ return window.innerHeight; }),
               "Dreikoerperproblem");
#else
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT | FLAG_WINDOW_HIGHDPI);
    InitWindow(1400, 860, "Dreikoerperproblem");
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
    g.app.load(0, true);

#if defined(__EMSCRIPTEN__)
    emscripten_set_main_loop(frame, 0, 1);  // kehrt nicht zurück
#else
    while (!WindowShouldClose()) frame();
    UnloadTexture(g.glow);
    UnloadModel(g.sphere);
    UnloadShader(g.shader);
    CloseWindow();
#endif
    return 0;
}
