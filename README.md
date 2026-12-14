# Dreikörperproblem – 3D-Simulation

Interaktives Lern-Werkzeug zur Himmelsmechanik in C++17 mit [raylib](https://www.raylib.com/):
echte Systeme wie Kepler-16 oder die Jupiter-Trojaner in echten Einheiten, Sterne in ihrer
Temperaturfarbe vor der Milchstraße, die Gravitations-Potentiallandschaft als Gummituch mit Höhenlinien,
eine mitrotierende Ansicht mit Lagrange-Punkten, eine live Bahnanalyse und ein Chaos-Vergleich, der zeigt,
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
(Energiefehler je Verfahren, Pendeln des Trojaners um L4, Umlaufzeiten von Mond und Kepler-16, Auswurf beim
pythagoreischen Problem).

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
| `1`–`6` | Beispiel wählen |
| `Leertaste` | Pause |
| `R` | Reset |
| `E` | Integrator umschalten (Velocity Verlet ↔ expliziter Euler), startet neu |
| `C` | Chaos-Modus an/aus |
| `M` | Mitrotierende Ansicht (mit Lagrange-Punkten) |
| `P` | Potential-Landschaft an/aus |
| `N` | Namen an/aus |
| `+` / `-`, `↑` / `↓` | Zeitraffer ×2 / ÷2 |
| `F` | Kamera folgt: Schwerpunkt → Körper 1 → 2 → 3 |
| Maus ziehen / Rad | Kamera drehen / zoomen (alternativ `Bild↑` / `Bild↓`) |
| `T` | Spuren an/aus |
| `A` | Automatische Rotation |
| `H` | Erklärung ein-/ausblenden |

## Beispiele

Alle Werte in Sonnenmassen, Astronomischen Einheiten (AE) und Jahren.

1. **Figure-8** (Chenciner–Montgomery 2000) – drei Sonnen folgen einer gemeinsamen Acht, Periode ≈ 1 Jahr.
2. **Lagrange-Dreieck** – drei Sonnen im gleichseitigen Dreieck, starr rotierend (mitrotierende Ansicht).
   Für gleiche Massen ist das instabil (Routh-Kriterium); eine Störung von 1e-6 AE (≈ 150 km) wächst
   exponentiell, nach einigen Umläufen zerfällt das Dreieck in ein Paar und einen entweichenden Stern.
3. **Jupiter-Trojaner** – Sonne, Jupiter (5,2 AE) und ein Asteroid 7° neben L4. Bei 1:1000 ist L4 stabil:
   Der Asteroid pendelt in ~150 Jahren zwischen etwa 54° und 67° vor Jupiter (Kaulquappen-Bahn).
4. **Sonne–Erde–Mond** – echte Massen, Mond in 384.400 km mit 5,1° Bahnneigung, Umlauf 27,3 Tage.
5. **Kepler-16** (Doyle et al. 2011) – K-Stern (0,69 M☉) und M-Zwerg (0,20 M☉) umkreisen sich in 41 Tagen,
   ein saturnschwerer Planet umrundet beide in 229 Tagen („Tatooine“).
6. **Pythagoreisch** (Burrau 1913) – 3, 4 und 5 Sonnenmassen an den Ecken eines 3-4-5-Dreiecks, aus der Ruhe.
   Viele enge Begegnungen, am Ende entweicht der leichteste Stern mit über 100 km/s.

## Darstellung

- **Sterne** haben die Farbe eines Schwarzen Strahlers ihrer Temperatur (Hauptreihe grob T ∝ M^0,5,
  daraus Spektralklasse O bis M), mit Lichthof und Beugungsstrahlen. Planeten und Monde werden vom
  hellsten Stern beleuchtet (Tag-Nacht-Grenze).
- **Milchstraße:** ein Band aus Sternen und leuchtenden Wolken, zum galaktischen Zentrum hin heller und wärmer.
- **Potential-Landschaft:** −Φ = Σ G mᵢ / rᵢ auf einem Gitter unter der Bahnebene, als Mulden dargestellt,
  mit Höhenlinien (Marching Squares). In der mitrotierenden Ansicht kommt der Fliehkraftterm ½ω²r² dazu
  (effektives Potential), dann erscheinen L4/L5 als Kuppen.
- **Mitrotierend:** Die Ansicht dreht mit dem Hauptpaar; die Lagrange-Punkte L1–L5 des eingeschränkten
  Dreikörperproblems werden eingezeichnet, wenn der dritte Körper leicht ist.
- **Bahnanalyse:** Aus Relativlage und -geschwindigkeit jedes Paares werden Kepler-Elemente berechnet
  (große Halbachse, Exzentrizität, Umlaufzeit). Das engste gebundene Paar gilt als innen, der dritte Körper
  läuft auf einer äußeren Bahn um dessen Schwerpunkt, oder er ist ungebunden und „entweicht“ mit v∞.

## Physik

Alles in `src/sim.h` / `src/sim.cpp`, ohne Grafik-Abhängigkeit. Einheiten mit G = 1, alles in `double`.
Mit Masse in Sonnenmassen und Länge in AE ist die Zeiteinheit 1 Jahr / 2π und die Geschwindigkeitseinheit
29,78 km/s (die Bahngeschwindigkeit der Erde).

**Velocity Verlet (Kick-Drift-Kick).** Halber Geschwindigkeitsschritt, voller Ortsschritt, neue
Beschleunigung, zweiter halber Geschwindigkeitsschritt. Das Verfahren ist zweiter Ordnung und bei festem
Zeitschritt symplektisch: Der Energiefehler schwankt, statt systematisch zu driften.

**Adaptiver Zeitschritt.** Für jedes Paar werden die Freifallzeit √(r³ / G(mᵢ+mⱼ)) und die Begegnungszeit
r / |vᵢ−vⱼ| berechnet; der Schritt ist η = 0,001 mal das Minimum, begrenzt auf [1e-10, 0,01].
Bei engen Begegnungen schrumpft der Schritt dadurch um Größenordnungen. Pro Frame gibt es ein
Schrittbudget: Reicht es nicht, läuft die Simulation kurz langsamer (Anzeige „Zeitlupe“), statt ungenau zu werden.

**Expliziter Euler** zum Vergleich: x += v·dt, v += a·dt, beides aus dem alten Zustand. Erste Ordnung,
nicht symplektisch, die Energie driftet systematisch, und Bahnen spiralen auseinander.

**Energiefehler.** Im HUD steht |E(t) − E₀| / |E₀|, mit E = Σ ½mv² − Σ G mᵢmⱼ / rᵢⱼ.
Grün unter 1e-6, gelb unter 1e-3, rot darüber.

Typische Werte aus `sim_check`:

| Preset | Verlet | Euler |
|---|---|---|
| Figure-8, 10 Jahre | 8e-8 | 1e-1 |
| Lagrange-Dreieck, 24 Jahre | 6e-6 | 6e-1 |
| Jupiter-Trojaner, 600 Jahre | 2e-13 | 3e-1 |
| Sonne–Erde–Mond, 5 Jahre | 3e-13 | 7e-3 (Mondbahn wächst, Mond geht verloren) |
| Kepler-16, 10 Jahre | 2e-7 | 5e-1 (Planet wird hinausgeworfen) |
| Pythagoreisch, 16 Jahre | 9e-3 | 7e-1 |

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
src/sim.h, sim.cpp     Physik: Integratoren, Energie, Bahnelemente, Beispiele
src/main.cpp           raylib: Kamera, Sterne, Milchstraße, Potential, Spuren, Oberfläche mit Erklärungen
tools/sim_check.cpp    Headless-Plausibilitätstest
web/shell.html         HTML-Rahmen der Web-Version
assets/fonts/          Source Sans 3 (SIL Open Font License, siehe LICENSE.md dort)
cmake/EmbedFile.cmake  bettet die Schriften beim Bauen ins Programm ein
CMakeLists.txt         Build (Desktop + Emscripten), raylib 5.5 per FetchContent
```
