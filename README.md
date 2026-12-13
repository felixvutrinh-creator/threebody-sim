# Dreikörperproblem – 3D-Simulation

Interaktives Lern-Werkzeug zum gravitativen Dreikörperproblem in C++17 mit [raylib](https://www.raylib.com/):
leuchtende Körper, ausblendende Spuren, frei drehbare Kamera und ein Chaos-Vergleich, der zeigt,
wie schnell zwei fast identische Anfangszustände auseinanderlaufen.

**Im Browser ausprobieren:** https://felixvutrinh-creator.github.io/threebody-sim/

Links erklärt eine Spalte in Klartext, was im gewählten Beispiel passiert und was man ausprobieren kann.
Rechts stehen die Messwerte, jeweils mit einem Satz dazu, was sie bedeuten. Alles lässt sich über die
Knöpfe unten bedienen; die Tasten sind nur Abkürzungen.

## Build

Benötigt: CMake ≥ 3.20, ein C++17-Compiler und Git (raylib wird per `FetchContent` geladen).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/threebody
```

Unter Linux braucht raylib die üblichen X11/OpenGL-Entwicklungspakete
(z. B. `libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev`).
Unter Windows liegt die exe in `build/Release/`.

Zusätzlich entsteht `sim_check`, ein Headless-Test der Physik ohne Grafik
(Energiefehler, Zerfall des Lagrange-Dreiecks, Bindung des Mondes, Auswurf beim pythagoreischen Problem).

### Web-Version (WebAssembly)

Mit [Emscripten](https://emscripten.org/) entsteht dieselbe Simulation für den Browser (WebGL):

```bash
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web -j
python3 -m http.server 8123 --directory build-web   # dann http://localhost:8123 öffnen
```

Bei jedem Push auf `main` baut `.github/workflows/pages.yml` die Web-Version und veröffentlicht sie auf
GitHub Pages (Settings → Pages → Source: „GitHub Actions“).

## Bedienung

Alle Funktionen gibt es als Knöpfe in der Oberfläche. Tastenkürzel:

| Taste | Funktion |
|---|---|
| `1`–`4` | Preset wählen |
| `Leertaste` | Pause |
| `R` | Reset |
| `E` | Integrator umschalten (Velocity Verlet ↔ expliziter Euler), startet neu |
| `C` | Chaos-Modus an/aus |
| `+` / `-`, `↑` / `↓` | Zeitraffer ×2 / ÷2 |
| `F` | Kamera folgt: Schwerpunkt → Körper 1 → 2 → 3 |
| Maus ziehen / Rad | Kamera drehen / zoomen (alternativ `Bild↑` / `Bild↓`) |
| `T` / `G` | Spuren / Gitter an/aus |
| `A` | Automatische Rotation |
| `H` | Hilfe ein-/ausblenden |

## Presets

1. **Figure-8** (Chenciner–Montgomery 2000) – drei gleiche Massen folgen einer gemeinsamen Acht. Periode ≈ 6,33.
2. **Lagrange-Dreieck** – gleichseitiges Dreieck in starrer Rotation. Für gleiche Massen ist diese Lösung
   instabil (Routh-Kriterium verlangt eine dominante Masse); eine Störung von 1e-6 wächst exponentiell,
   nach etwa drei Umläufen (t ≈ 25) zerfällt das Dreieck.
3. **Sonne–Erde–Mond** (skaliert) – Erde mit 3 % der Sonnenmasse, Mond bei rund einem Drittel des
   Hill-Radius der Erde, Bahn 5° geneigt. Der Mond bleibt gebunden. Tipp: `F` drücken und heranzoomen.
4. **Pythagoreisch** (Burrau 1913) – Massen 3, 4, 5 an den Ecken eines 3-4-5-Dreiecks, aus der Ruhe.
   Viele enge Begegnungen, am Ende wird die leichteste Masse herausgeschleudert und 4 und 5 bilden ein Doppel.

## Physik

Alles in `src/sim.h` / `src/sim.cpp`, ohne Grafik-Abhängigkeit. Einheiten mit G = 1, alles in `double`.

**Velocity Verlet (Kick-Drift-Kick).** Halber Geschwindigkeitsschritt, voller Ortsschritt, neue
Beschleunigung, zweiter halber Geschwindigkeitsschritt. Das Verfahren ist zweiter Ordnung und bei festem
Zeitschritt symplektisch: Der Energiefehler schwankt, statt systematisch zu driften.

**Adaptiver Zeitschritt.** Für jedes Paar werden die Freifallzeit √(r³ / G(mᵢ+mⱼ)) und die Begegnungszeit
r / |vᵢ−vⱼ| berechnet; der Schritt ist η = 0,001 mal das Minimum, begrenzt auf [1e-10, 0,01].
Bei engen Begegnungen schrumpft der Schritt dadurch um Größenordnungen. Pro Frame gibt es ein
Schrittbudget: Reicht es nicht, läuft die Simulation kurz langsamer (HUD zeigt „Budget!“), statt ungenau zu werden.

**Expliziter Euler** zum Vergleich: x += v·dt, v += a·dt, beides aus dem alten Zustand. Erste Ordnung,
nicht symplektisch, die Energie driftet systematisch, und Bahnen spiralen auseinander.

**Energiefehler.** Im HUD steht |E(t) − E₀| / |E₀|, mit E = Σ ½mv² − Σ G mᵢmⱼ / rᵢⱼ.
Grün unter 1e-6, gelb unter 1e-3, rot darüber.

Typische Werte aus `sim_check`:

| Preset | Verlet | Euler |
|---|---|---|
| Figure-8, 10 Perioden | 4e-9 | 1e-1 |
| Lagrange, t = 150 | 2e-6 | 6e-1 |
| Sonne–Erde–Mond, 10 Jahre | 2e-10 | 6e-2 (Mond geht verloren) |
| Pythagoreisch, t = 100 | 2e-3 | 7e-1 |

**Chaos-Modus.** Eine zweite Kopie startet mit einer um 1e-6 verschobenen x-Koordinate des ersten Körpers und
läuft halbtransparent mit. Angezeigt werden der Abstand √Σ|Δrᵢ|² und dessen Logarithmus über die Zeit.
Ein linearer Anstieg im log-Plot bedeutet exponentielles Auseinanderlaufen (positiver Lyapunov-Exponent).
Die Figure-8 bleibt dabei lange stabil, Lagrange und Burrau laufen schnell auseinander.

## Grenzen

Das pythagoreische Problem hat Begegnungen bis zu Abständen von etwa 1e-4. Exakt reproduzieren lässt sich die
Referenzbahn nur mit Regularisierung (z. B. Kustaanheimo–Stiefel) oder Integratoren höherer Ordnung.
Mit Velocity Verlet und adaptivem Schritt ist der Verlauf qualitativ richtig, die Details hängen aber von der
Schrittweite ab. Das ist genau die Empfindlichkeit, die der Chaos-Modus sichtbar macht.
Ein variabler Zeitschritt bricht außerdem streng genommen die Symplektizität von Verlet; bei diesem kleinen η
fällt das kaum ins Gewicht.

## Struktur

```
src/sim.h, sim.cpp     Physik: Integratoren, Energie, Presets
src/main.cpp           raylib: Kamera, Rendering, Spuren, Oberfläche mit Erklärungen
tools/sim_check.cpp    Headless-Plausibilitätstest
web/shell.html         HTML-Rahmen der Web-Version
assets/fonts/          Source Sans 3 (SIL Open Font License, siehe LICENSE.md dort)
cmake/EmbedFile.cmake  bettet die Schriften beim Bauen ins Programm ein
CMakeLists.txt         Build (Desktop + Emscripten), raylib 5.5 per FetchContent
```
