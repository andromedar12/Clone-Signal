# Clone-Signal — Analog BBD Chorus / Stereo Chorus / Ensemble (CLAP + VST3)

**Clone-Signal** est un plugin audio effet Chorus / Stereo Chorus / Ensemble natif **CLAP** (avec wrapper **VST3** via `clap-wrapper`), écrit en **C++20** temps réel avec une interface graphique matérielle **Direct2D / DirectWrite** (Win32 HiDPI) sans dépendances externes lourdes.

## Architecture temps réel (4 règles d'or)

1. **Zéro allocation dynamique et zéro verrou (`mutex`) dans `process()`** : tous les buffers de lignes à retard (120 ms max, alignés puissance de 2 avec masquage binaire `& mask`) sont alloués une seule fois dans `activate(sample_rate)`. La communication GUI ↔ Audio passe par une file SPSC lock-free et des miroirs atomiques.
2. **Parameter Smoothing par échantillon** : chaque paramètre critique passe par un filtre passe-bas 1er ordre (`OnePoleSmoother`) éliminant tout *zipper noise* et tout clic lors des balayages ou bascules de polarité/nombre de voix.
3. **Gestion stricte des dénormaux (FTZ/DAZ)** : garde RAII `ScopedDenormalGuard` activant les flags SSE `FTZ` et `DAZ` dans `process()`, combinée à un flush logiciel sur tous les états IIR et boucles de feedback.
4. **Modulation CLAP native non-destructive** : support complet de `CLAP_EVENT_PARAM_MOD` (`value + mod_offset`) sur les 19 paramètres continus, visualisée en temps réel par un arc cyan lumineux autour des potentiomètres (et repliée proprement en automations classiques en VST3 via `clap-wrapper`).

## Paramètres (25 contrôles en 4 blocs logiques)

### Bloc A — Topologie & Lignes à retard
- **Voice Count** (`1` à `6` voix) : 1 (Mono/Stereo-preserving Classic), 2 (Juno/CE-1/Dimension D), 3 (Solina L/C/R), 4–6 (Hyper-Chorus / Unison).
- **Base Delay / Pre-Delay** (`0,5 ms` à `40 ms`) : Flanger (< 3 ms), Chorus/Ensemble (5–18 ms), ADT/Doubler (> 20 ms).
- **Voice Delay Offset / Detune Spread** (`0%` à `100%`) : décale de manière irrationnelle les délais et vitesses de voix pour casser les résonances en peigne.
- **Interpolation Mode** : `Linear`, `Cubic Hermite`, `Lagrange 4pt`, `All-Pass` (Thiran 1er ordre).

### Bloc B — Cerveau de Modulation (Dual LFO + Chaos)
- **LFO 1 Rate** (`0,01 Hz` à `15 Hz`) + **Tempo Sync** (`Off`, `1/32` à `8 Bars`).
- **LFO 1 Depth** (`0 ms` à `15 ms`).
- **LFO 1 Shape** (`0%` à `100%`) : morphing continu Sinus → Triangle arrondi (Juno) → Triangle pur → Log/Exp.
- **LFO 2 Rate** (`0,5 Hz` à `20 Hz`) & **LFO 2 Depth** (`0 ms` à `5 ms`) : vibrato rapide superposé (Solina Ensemble).
- **Phase Spread** (`0°` à `360°`) + accès rapides `0°`, `90°`, `120°`, `180°`.
- **Analog Drift / Random Walk** (`0%` à `100%`) : mouvement brownien borné indépendant par voix sur la vitesse et la phase.

### Bloc C — Feedback & Couleur (Caractère Analogique BBD)
- **Feedback** (`-95%` à `+95%`) & **Cross-Feedback** (`0%` à `95%`) avec limiteur doux de stabilité inconditionnelle et DC-blocker.
- **BBD Drive / Saturation** (`0%` à `100%`) : écrêtage doux asymétrique type MN3005 / MN3007 / MN3207.
- **BBD Clock / LPF Cutoff** (`2 kHz` à `22 kHz`) + **Clock Tracking** (`Off` / `On`) : réduit dynamiquement la bande passante lorsque le retard augmente.
- **Pre/De-Emphasis** (`0%` à `100%`) : filtres high-shelf ZDF SVF complémentaires (annulation exacte à 0,000 dB sans saturation).
- **BBD Noise Floor** (`-∞ dB` par défaut à `-50 dB`) : souffle analogique filtré par le passe-bas BBD.

### Bloc D — Filtrage, Espace & Sortie
- **Wet High-Pass Filter** (`20 Hz` à `1000 Hz`, ZDF SVF Butterworth).
- **Wet Tilt EQ** (`-6 dB` à `+6 dB`, ZDF SVF symétrique centré à 1 kHz).
- **Stereo Width** (`0%` Mono à `200%` Super-Wide, matrice Mid/Side).
- **Wet Polarity Invert** (`Normal` / `Inverted`, fondu sans clic).
- **Mix Dry/Wet** (`0%` à `100%`) + **Mix Law** (`Linear` 50/50 pédale analogique ou `Constant Power`).

## Presets d'usine intégrés (10)
1. **Juno-106 Mode I**
2. **Juno-106 Mode II**
3. **Classic Stompbox (Small Clone)**
4. **Dimension D (Mode 1–4)**
5. **Solina String Ensemble**
6. **Hyper-Lush Modern**
7. **Boss VB-2 Stereo Vibrato**
8. **Abbey Road ADT Doubler**
9. **Analog Jet Flanger**
10. **Init (Clean Stereo)**

## Compilation & Installation (Windows / MSVC + CMake)

```powershell
cmake -S . -B out/build/x64-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/build/x64-release
```

### Binaires produits
- **CLAP** : `out/build/x64-release/plugins/CLAP/Clone-Signal.clap` → copier dans `C:\Program Files\Common Files\CLAP\`
- **VST3** : `out/build/x64-release/plugins/VST3/Clone-Signal.vst3` → copier le dossier `.vst3` dans `C:\Program Files\Common Files\VST3\`

### Tests automatisés
```powershell
.\out\build\x64-release\CloneSignal-DspTests.exe
.\out\build\x64-release\CloneSignal-PluginTests.exe out/build/x64-release/plugins
.\out\build\x64-release\CloneSignal-GuiPreview.exe
```

## Licence
GNU General Public License v3.0 — voir [LICENSE](LICENSE).

