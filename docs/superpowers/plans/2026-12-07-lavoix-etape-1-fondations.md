# LaVoix — Étape 1 : Fondations — Plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Un plugin LaVoix installable (VST3 + AU sur macOS, VST3 sur Windows) qui s'ouvre dans Ableton, avec son jeu complet de paramètres, sa sauvegarde d'état, son interface complète, et une fabrication GitHub qui publie les fichiers à télécharger. Le son n'est pas encore traité (seuls les gains et les vumètres fonctionnent).

**Architecture:** Un projet CMake qui récupère JUCE 9.0.6 et produit le plugin. Le processeur possède les paramètres (`AudioProcessorValueTreeState`) ; l'interface est pilotée par un catalogue de données décrivant les modules et leurs réglages, de sorte que les étapes suivantes n'ajoutent que du traitement audio. Les tests (Catch2) instancient le processeur sans hôte.

**Tech Stack:** C++17, JUCE 9.0.6 (AGPLv3), CMake ≥ 3.22, Catch2 v3.16.1, pluginval v1.0.4, GitHub Actions.

**Spec:** `docs/superpowers/specs/2026-12-07-lavoix-design.md`

Ce plan couvre l'étape 1 de la section 8 du document de conception. Les
étapes 2 à 4 auront chacune leur plan, écrit une fois la précédente livrée.

## Global Constraints

- Hôte cible : Ableton Live 11 et 12, macOS (Intel et Apple Silicon) et Windows 64 bits.
- Formats : VST3 partout, AU sur macOS. Pas d'AAX, pas de CLAP, pas de distribution Linux.
- JUCE 9 sous AGPLv3 ; le dépôt porte un fichier `LICENSE` AGPLv3.
- 64 paramètres automatisables au plus ; identifiants stables d'une version à l'autre.
- Aucune allocation mémoire, aucun verrou, aucun accès disque dans `processBlock`.
- Formats audio : 44,1 à 192 kHz ; entrée mono ou stéréo, sortie stéréo, et mono → mono.
- Interface : une seule fenêtre, thème sombre, entièrement vectorielle (aucune image), redimensionnable.
- Libellés en français, sauf Delay, Reverb, Mix, Drive, Feedback, Throw, Ping-pong.
- Nom du plugin : `LaVoix`. Nom d'éditeur : `LaVoix`.
- Référence d'accord : La = 440 Hz.
- Pas de signature ni de notarisation Apple.
- Latence : 0 à cette étape (aucun traitement). La latence fixe de 30 à 50 ms arrive avec le moteur de hauteur, à l'étape 2.

## Review Focus

1. **État sauvegardé illisible** (projet d'une autre version, données tronquées ou vides) : le plugin se charge avec ses valeurs par défaut, sans planter. → test en tâche 2.
2. **Tailles de bloc imprévisibles** (1 échantillon, 0 échantillon, tailles qui changent d'un appel à l'autre, comme le fait Ableton sous automation) : pas de plantage, signal intact. → test en tâche 1.
3. **Automation brutale d'un gain** (−24 dB ↔ +24 dB d'un bloc à l'autre) : pas de valeur aberrante, pas de saut d'un échantillon au suivant. → test en tâche 2.
4. **Fenêtre ouverte et fermée de façon répétée, plusieurs instances à la fois** : pas de plantage. → test en tâche 5.
5. **Note personnalisée retirée jusqu'à ne plus en laisser aucune** sur le mini-clavier : la gamme ne peut pas devenir vide (il reste toujours au moins une note). → test en tâche 3.

## Structure des fichiers

```
CMakeLists.txt                       projet, JUCE, cible plugin, options
LICENSE                              texte AGPLv3
README.md                            présentation + installation (français)
.gitignore
.github/workflows/build.yml          fabrication, tests, validation, publication
packaging/INSTALLATION.txt           notice jointe aux fichiers téléchargés
src/PluginProcessor.h/.cpp           bus, paramètres, état, traitement
src/PluginEditor.h/.cpp              fenêtre : assemble les panneaux
src/params/ParamIDs.h                identifiants des paramètres (constantes)
src/params/ParameterLayout.h/.cpp    création des 60 paramètres
src/music/Scales.h/.cpp              gammes, noms de notes, masques de 12 notes
src/dsp/LevelMeter.h                 mesure de crête, partagée audio → interface
src/ui/Theme.h/.cpp                  couleurs, polices, dessin des contrôles
src/ui/Controls.h/.cpp               Knob, Toggle, Choice liés à un paramètre
src/ui/ModuleCatalog.h/.cpp          table : modules → paramètres à afficher
src/ui/HeaderBar.h/.cpp              nom, bandeau d'étape, vumètres
src/ui/DeEsserPanel.h/.cpp
src/ui/AutotunePanel.h/.cpp
src/ui/ScaleKeyboard.h/.cpp          mini-clavier de 12 notes
src/ui/PitchTrace.h/.cpp             zone de la courbe (vide à cette étape)
src/ui/EffectsRack.h/.cpp            dix tuiles + panneau de réglages
tools/Snapshot.cpp                   rend la fenêtre dans un PNG, sans hôte
tests/CMakeLists.txt
tests/ProcessorTests.cpp
tests/ParameterTests.cpp
tests/ScalesTests.cpp
tests/LevelMeterTests.cpp
tests/EditorTests.cpp
```

---

### Task 1 : Squelette du projet et processeur transparent

**Files:**
- Create: `CMakeLists.txt`, `LICENSE`, `.gitignore`, `src/PluginProcessor.h`, `src/PluginProcessor.cpp`, `src/PluginEditor.h`, `src/PluginEditor.cpp`, `tests/CMakeLists.txt`, `tests/ProcessorTests.cpp`

**Interfaces:**
- Produces:
  - cible CMake `LaVoix` (code partagé), `LaVoix_VST3`, `LaVoix_AU` (Apple seulement), `lavoix_tests` ;
  - `class LaVoixProcessor : public juce::AudioProcessor` avec constructeur par défaut ;
  - `class LaVoixEditor : public juce::AudioProcessorEditor`, constructeur `explicit LaVoixEditor (LaVoixProcessor&)` — vide à cette tâche, taille 960 × 600.

- [ ] **Step 1 : Préparer l'environnement Linux**

Installer les paquets listés dans `docs/Linux Dependencies.md` de JUCE (dont `libxi-dev`, requis depuis JUCE 9), plus `xvfb`. Vérifier : `pkg-config --exists alsa x11 xi xrandr xinerama xcursor freetype2 fontconfig && echo ok` affiche `ok`.

- [ ] **Step 2 : Écrire `CMakeLists.txt`**

Décisions :
- `project(LaVoix VERSION 0.1.0)`, C++17, `CMAKE_OSX_DEPLOYMENT_TARGET` = `10.15` (défini avant `project`).
- JUCE par `FetchContent` (`GIT_TAG 9.0.6`, `GIT_SHALLOW TRUE`) ; Catch2 par `FetchContent` (`GIT_TAG v3.16.1`), seulement si l'option `LAVOIX_BUILD_TESTS` (ON par défaut) est active.
- `juce_add_plugin(LaVoix …)` avec : `COMPANY_NAME "LaVoix"`, `BUNDLE_ID "com.lavoix.LaVoix"`, `PLUGIN_MANUFACTURER_CODE Lvox`, `PLUGIN_CODE Lvx1`, `PRODUCT_NAME "LaVoix"`, `FORMATS` = `VST3` (+ `AU` si `APPLE`), `IS_SYNTH FALSE`, `NEEDS_MIDI_INPUT FALSE`, `NEEDS_MIDI_OUTPUT FALSE`, `VST3_CATEGORIES Fx "Pitch Shift"`, `AU_MAIN_TYPE kAudioUnitType_Effect`, `COPY_PLUGIN_AFTER_BUILD FALSE`.
- Définitions : `JUCE_WEB_BROWSER=0`, `JUCE_USE_CURL=0`, `JUCE_VST3_CAN_REPLACE_VST2=0`.
- Modules liés : `juce::juce_audio_utils`, `juce::juce_dsp`, plus `juce::juce_recommended_config_flags`, `juce::juce_recommended_lto_flags`, `juce::juce_recommended_warning_flags`.

- [ ] **Step 3 : Écrire les tests qui échouent** (`tests/ProcessorTests.cpp`)

```cpp
TEST_CASE ("le processeur s'appelle LaVoix")            // getName() == "LaVoix"
TEST_CASE ("dispositions de bus acceptées")              // mono→mono, mono→stéréo, stéréo→stéréo : true
TEST_CASE ("dispositions de bus refusées")               // stéréo→mono, 0 canal, 3 canaux : false
TEST_CASE ("latence déclarée nulle à l'étape 1")         // getLatencySamples() == 0
TEST_CASE ("signal intact, toutes fréquences et tailles")// pour sr ∈ {44100, 48000, 96000, 192000}
                                                         // et bloc ∈ {1, 64, 480, 4096} : sortie == entrée, bit à bit
TEST_CASE ("tailles de bloc variables dans une même session") // suite 7, 1, 512, 0, 33, 4096 après un seul prepareToPlay(…, 4096)
                                                         // sortie == entrée, aucun plantage
TEST_CASE ("mono vers stéréo : le canal est recopié")    // L == R == entrée
```

Un utilitaire de test `makeNoise (int channels, int samples, uint32 seed)` fournit un bruit déterministe dans [−0,5 ; 0,5].

- [ ] **Step 4 : Vérifier que les tests échouent**

Run : `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_SOURCE_DIR_JUCE=<clone local de JUCE> && cmake --build build --target lavoix_tests`
Attendu : échec de compilation, `LaVoixProcessor` n'existe pas.

- [ ] **Step 5 : Écrire `LaVoixProcessor` et `LaVoixEditor`**

`isBusesLayoutSupported` : entrée ∈ {mono, stéréo}, sortie ∈ {mono, stéréo}, canaux de sortie ≥ canaux d'entrée. `processBlock` : `ScopedNoDenormals`, recopie du canal d'entrée vers les canaux de sortie supplémentaires, rien d'autre. `createPluginFilter()` renvoie `new LaVoixProcessor()`.

- [ ] **Step 6 : Vérifier que les tests passent, et que le VST3 se construit**

Run : `cmake --build build --target lavoix_tests LaVoix_VST3 && ./build/tests/lavoix_tests`
Attendu : `All tests passed`, et `build/LaVoix_artefacts/Release/VST3/LaVoix.vst3` existe.

- [ ] **Step 7 : Ajouter `LICENSE` (texte AGPLv3 officiel) et `.gitignore` (`build/`), puis commit**

```bash
git add CMakeLists.txt LICENSE .gitignore src tests
git commit -m "Add plugin skeleton with transparent processor"
```

---

### Task 2 : Paramètres et état sauvegardé

**Files:**
- Create: `src/params/ParamIDs.h`, `src/params/ParameterLayout.h`, `src/params/ParameterLayout.cpp`, `tests/ParameterTests.cpp`
- Modify: `src/PluginProcessor.h`, `src/PluginProcessor.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `LaVoixProcessor` (tâche 1).
- Produces:
  - `namespace ParamIDs` : une constante `inline constexpr const char*` par paramètre, du même nom que l'identifiant (ex. `ParamIDs::tuneSpeed` vaut `"tuneSpeed"`), et `ParamIDs::all` (tableau des 60 identifiants dans l'ordre du tableau ci-dessous) ;
  - `juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();`
  - `juce::AudioProcessorValueTreeState& LaVoixProcessor::getState();`
  - `int LaVoixProcessor::getCustomNotes() const;` et `void setCustomNotes (int mask);` — masque de 12 bits (bit 0 = Do), jamais nul, enregistré dans l'état sous la propriété `customNotes` ;
  - version d'état : propriété `stateVersion` = 1.

**Les 60 paramètres** (identifiant · libellé · type · plage · défaut). Tous de version 1 (`juce::ParameterID { id, 1 }`).

| Identifiant | Libellé | Type | Plage | Défaut |
|---|---|---|---|---|
| `inGain` | Gain entrée | float dB | −24 … +24 | 0 |
| `outGain` | Gain sortie | float dB | −24 … +24 | 0 |
| `deessOn` | De-esser | bool | | oui |
| `deessAmount` | Quantité | float % | 0 … 100 | 50 |
| `deessSoft` | Douceur | float % | 0 … 100 | 50 |
| `deessListen` | Écoute | bool | | non |
| `tuneOn` | Autotune | bool | | oui |
| `tuneSpeed` | Vitesse | float % | 0 … 100 (100 = instantané) | 50 |
| `tuneHuman` | Humaniser | float % | 0 … 100 | 50 |
| `tuneAmount` | Quantité | float % | 0 … 100 | 100 |
| `tuneKey` | Tonique | choix | Do, Do♯, Ré, Mi♭, Mi, Fa, Fa♯, Sol, La♭, La, Si♭, Si | Do |
| `tuneScale` | Gamme | choix | Majeure, Mineure, Mineure harmonique, Pentatonique majeure, Pentatonique mineure, Blues, Dorien, Mixolydien, Chromatique, Personnalisée | Majeure |
| `tuneLock` | Verrou | bool | non = Écoute | non |
| `harmOn` | Harmonies | bool | | non |
| `harm1Int`, `harm2Int`, `harm3Int` | Voix 1/2/3 | choix | Octave ↓, Sixte ↓, Quinte ↓, Quarte ↓, Tierce ↓, Tierce ↑, Quarte ↑, Quinte ↑, Sixte ↑, Octave ↑ | Tierce ↑, Quinte ↑, Octave ↓ |
| `harm1Lvl`, `harm2Lvl`, `harm3Lvl` | Niveau 1/2/3 | float % | 0 … 100 | 60, 40, 0 |
| `harmWidth` | Largeur | float % | 0 … 100 | 70 |
| `dblOn` | Doubleur | bool | | non |
| `dblAmount` | Quantité | float % | 0 … 100 | 50 |
| `dblDetune` | Désaccord | float cents | 0 … 30 | 10 |
| `dblWidth` | Largeur | float % | 0 … 100 | 100 |
| `fmtOn` | Formant | bool | | non |
| `fmtShift` | Formant | float demi-tons | −12 … +12 | 0 |
| `satOn` | Saturation | bool | | non |
| `satType` | Type | choix | Bande, Lampe, Fuzz | Bande |
| `satDrive` | Drive | float % | 0 … 100 | 30 |
| `satTone` | Ton | float % | −100 … +100 | 0 |
| `satMix` | Mix | float % | 0 … 100 | 100 |
| `lofiOn` | Lo-fi | bool | | non |
| `lofiBand` | Bande | float % | 0 … 100 | 60 |
| `lofiCrush` | Crush | float % | 0 … 100 | 20 |
| `lofiMix` | Mix | float % | 0 … 100 | 100 |
| `modOn` | Modulation | bool | | non |
| `modType` | Type | choix | Chorus, Flanger, Phaser | Chorus |
| `modRate` | Vitesse | float Hz | 0,05 … 10 (échelle log, centre 1) | 0,8 |
| `modDepth` | Profondeur | float % | 0 … 100 | 50 |
| `modMix` | Mix | float % | 0 … 100 | 50 |
| `stutOn` | Stutter | bool | | non |
| `stutMode` | Mode | choix | Répétition, Tape-stop, Hachage | Répétition |
| `stutDiv` | Division | choix | 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/64 | 1/16 |
| `stutTrig` | Déclencher | bool | | non |
| `revOn` | Reverse | bool | | non |
| `revLen` | Durée | choix | 1/4, 1/2, 1 mesure | 1/2 |
| `revMix` | Mix | float % | 0 … 100 | 50 |
| `dlyOn` | Delay | bool | | non |
| `dlyDiv` | Division | choix | 1/2, 1/4 pointée, 1/4, 1/8 pointée, 1/4T, 1/8, 1/8T, 1/16 | 1/4 |
| `dlyFb` | Feedback | float % | 0 … 95 | 40 |
| `dlyFilter` | Filtre | float % | 0 … 100 | 50 |
| `dlyPing` | Ping-pong | bool | | oui |
| `dlyThrow` | Throw | bool | oui = la voix entre dans le délai | oui |
| `dlyMix` | Mix | float % | 0 … 100 | 30 |
| `rvbOn` | Reverb | bool | | non |
| `rvbSize` | Taille | float % | 0 … 100 | 50 |
| `rvbDecay` | Durée | float s | 0,3 … 12 (échelle log, centre 2,5) | 2,5 |
| `rvbShimmer` | Shimmer | float % | 0 … 100 | 0 |
| `rvbMix` | Mix | float % | 0 … 100 | 25 |

Les valeurs s'affichent avec leur unité (`dB`, `%`, `Hz`, `s`, `cents`, `dt`), une décimale au plus.

- [ ] **Step 1 : Écrire les tests qui échouent** (`tests/ParameterTests.cpp`)

```cpp
TEST_CASE ("60 paramètres, 64 au plus")            // getParameters().size() == 60, <= 64
TEST_CASE ("identifiants uniques et tous présents")// chaque entrée de ParamIDs::all existe dans l'état, sans doublon
TEST_CASE ("valeurs par défaut du tableau")        // inGain 0, tuneAmount 100, tuneScale index 0, dlyThrow true,
                                                   // rvbDecay 2.5, harm2Int index 7 (Quinte ↑), stutDiv index 3 (1/16)
TEST_CASE ("l'état fait l'aller-retour")           // modifier tuneSpeed=73, satType=2, dlyPing=false, customNotes=0x0AB5 ;
                                                   // getStateInformation → nouvelle instance → setStateInformation ;
                                                   // les quatre valeurs sont retrouvées
TEST_CASE ("état illisible : valeurs par défaut, pas de plantage")
                                                   // bloc vide, 3 octets aléatoires, XML tronqué à la moitié,
                                                   // XML d'un autre plugin (balise racine "AUTRE")
TEST_CASE ("état d'une version future : paramètres inconnus ignorés, connus chargés")
TEST_CASE ("customNotes ne peut pas être nul")     // setCustomNotes(0) laisse la valeur précédente ; 0x1FFF est ramené à 12 bits
TEST_CASE ("inGain +6 dB double presque l'amplitude") // après 200 ms, gain mesuré = 1.995 ± 0.005
TEST_CASE ("saut de gain sans clic")               // inGain alterné −24/+24 dB à chaque bloc de 64 pendant 1 s, entrée constante 0.25 :
                                                   // sortie finie, |y[n] − y[n−1]| < 0.02 partout
```

- [ ] **Step 2 : Vérifier que les tests échouent**

Run : `cmake --build build --target lavoix_tests && ./build/tests/lavoix_tests "[params]"`
Attendu : échec de compilation (`ParamIDs` inconnu).

- [ ] **Step 3 : Écrire `ParamIDs.h` et `createParameterLayout()`** selon le tableau.

- [ ] **Step 4 : Brancher l'état dans le processeur**

Le processeur possède l'`AudioProcessorValueTreeState` (type de racine `"LAVOIX"`). `getStateInformation` écrit l'arbre en XML binaire, avec `stateVersion` et `customNotes`. `setStateInformation` ignore tout ce qui n'est pas un XML de racine `"LAVOIX"`. Les gains d'entrée et de sortie sont appliqués avec un lissage linéaire de 20 ms (`juce::SmoothedValue`), valeur cible lue une fois par bloc.

- [ ] **Step 5 : Vérifier que tous les tests passent**

Run : `cmake --build build --target lavoix_tests && ./build/tests/lavoix_tests`
Attendu : `All tests passed` (tâches 1 et 2).

- [ ] **Step 6 : Commit**

```bash
git add src tests CMakeLists.txt
git commit -m "Add the 60 parameters and saved state"
```

---

### Task 3 : Gammes

**Files:**
- Create: `src/music/Scales.h`, `src/music/Scales.cpp`, `tests/ScalesTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces (namespace `scales`) :
  - `enum class Type { major, minor, harmonicMinor, majorPentatonic, minorPentatonic, blues, dorian, mixolydian, chromatic, custom };` — même ordre que le paramètre `tuneScale` ;
  - `using Mask = std::uint16_t;` — 12 bits, bit 0 = Do ;
  - `Mask maskFor (int key, Type type, Mask customNotes);` — `key` de 0 (Do) à 11 (Si) ; pour `custom`, renvoie `customNotes` tel quel ;
  - `Mask toggled (Mask mask, int note);` — inverse la note, mais renvoie `mask` inchangé si cela viderait la gamme ;
  - `bool contains (Mask mask, int note);`
  - `juce::String noteName (int note);` — « Do », « Do♯ », « Ré », « Mi♭ », « Mi », « Fa », « Fa♯ », « Sol », « La♭ », « La », « Si♭ », « Si » ;
  - `juce::String typeName (Type type);` — libellés du paramètre `tuneScale` ;
  - `juce::String displayName (int key, Type type);` — « La mineure », « Do majeure », « Mi♭ blues », « Chromatique », « Personnalisée ».

- [ ] **Step 1 : Écrire les tests qui échouent**

```cpp
TEST_CASE ("Do majeure = touches blanches")           // maskFor(0, major, 0) == 0b101010110101
TEST_CASE ("La mineure a les mêmes notes que Do majeure")
TEST_CASE ("transposition = rotation du masque")      // maskFor(k, t) == rotation de k de maskFor(0, t), k = 0..11, tous types sauf custom
TEST_CASE ("nombre de notes par gamme")               // 7,7,7,5,5,6,7,7,12
TEST_CASE ("chromatique = 12 notes quelle que soit la tonique")
TEST_CASE ("custom renvoie le masque fourni")
TEST_CASE ("toggled n'accepte pas de vider la gamme") // toggled(0b1, 0) == 0b1 ; toggled(0b11, 0) == 0b10
TEST_CASE ("noms affichés")                           // displayName(9, minor) == "La mineure" ; displayName(3, blues) == "Mi♭ blues"
```

- [ ] **Step 2 : Vérifier l'échec** — Run : `cmake --build build --target lavoix_tests`. Attendu : `scales` inconnu.

- [ ] **Step 3 : Écrire `Scales.h/.cpp`**

Intervalles depuis la tonique, en demi-tons : majeure 0 2 4 5 7 9 11 · mineure 0 2 3 5 7 8 10 · mineure harmonique 0 2 3 5 7 8 11 · pentatonique majeure 0 2 4 7 9 · pentatonique mineure 0 3 5 7 10 · blues 0 3 5 6 7 10 · dorien 0 2 3 5 7 9 10 · mixolydien 0 2 4 5 7 9 10.

- [ ] **Step 4 : Vérifier que les tests passent** — Run : `./build/tests/lavoix_tests "[scales]"`. Attendu : `All tests passed`.

- [ ] **Step 5 : Commit** — `git commit -m "Add scale definitions"`

---

### Task 4 : Mesure de niveau

**Files:**
- Create: `src/dsp/LevelMeter.h`, `tests/LevelMeterTests.cpp`
- Modify: `src/PluginProcessor.h`, `src/PluginProcessor.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces :
  - `class LevelMeter { public: void push (const float* samples, int count) noexcept; float read() noexcept; };` — `push` (fil audio) retient la plus grande valeur absolue vue depuis la dernière lecture ; `read` (fil d'interface) renvoie cette crête et la remet à zéro. Un seul `std::atomic<float>`, sans verrou.
  - `LevelMeter& LaVoixProcessor::getInputMeter();` et `getOutputMeter();` — crête sur tous les canaux, entrée mesurée après le gain d'entrée, sortie après le gain de sortie.

- [ ] **Step 1 : Tests qui échouent**

```cpp
TEST_CASE ("crête d'une sinusoïde à 0.5")     // read() == 0.5 ± 0.001
TEST_CASE ("read remet à zéro")               // deuxième read() == 0
TEST_CASE ("valeurs négatives comptées")      // push({-0.8f}) → read() == 0.8
TEST_CASE ("count nul sans effet")
TEST_CASE ("le processeur alimente les deux vumètres") // entrée 0.25, outGain −6 dB, après 200 ms : entrée 0.25 ± 0.01, sortie 0.125 ± 0.01
```

- [ ] **Step 2 : Vérifier l'échec** — `LevelMeter` inconnu.
- [ ] **Step 3 : Écrire `LevelMeter.h` et l'appeler depuis `processBlock`.**
- [ ] **Step 4 : Vérifier que les tests passent** — `./build/tests/lavoix_tests`. Attendu : `All tests passed`.
- [ ] **Step 5 : Commit** — `git commit -m "Add level meters"`

---

### Task 5 : Interface

**Files:**
- Create: `src/ui/Theme.h/.cpp`, `src/ui/Controls.h/.cpp`, `src/ui/ModuleCatalog.h/.cpp`, `src/ui/HeaderBar.h/.cpp`, `src/ui/DeEsserPanel.h/.cpp`, `src/ui/AutotunePanel.h/.cpp`, `src/ui/ScaleKeyboard.h/.cpp`, `src/ui/PitchTrace.h/.cpp`, `src/ui/EffectsRack.h/.cpp`, `tools/Snapshot.cpp`, `tests/EditorTests.cpp`
- Modify: `src/PluginEditor.h/.cpp`, `src/PluginProcessor.h/.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `ParamIDs`, `LaVoixProcessor::getState()`, `getCustomNotes()` / `setCustomNotes()`, `getInputMeter()` / `getOutputMeter()`, namespace `scales`.
- Produces :
  - `struct ModuleDef { const char* name; const char* onParam; std::vector<const char*> controls; };`
  - `const ModuleDef& deEsserModule(); const ModuleDef& autotuneModule(); const std::vector<ModuleDef>& effectModules();` — les dix effets dans l'ordre d'affichage : Harmonies, Doubleur, Formant, Saturation, Lo-fi, Modulation, Stutter, Reverse, Delay, Reverb ;
  - `int LaVoixProcessor::getSelectedEffect() const; void setSelectedEffect (int index);` — 0 à 9, enregistré dans l'état (propriété `selectedEffect`), défaut 0 ;
  - cible CMake `lavoix_snapshot` : `lavoix_snapshot <sortie.png> [index d'effet]` écrit la fenêtre en PNG à l'échelle 2.

**Disposition** (fenêtre de 960 × 600, redimensionnable de 720 × 450 à 1440 × 900 en gardant le rapport 16:10 ; tout le contenu est mis à l'échelle) :

```
┌───────────────────────────────────────────────────────────┐ 56
│ LAVOIX   [bandeau d'étape]                    In ▮  Out ▮ │
├──────────────┬────────────────────────────────────────────┤
│ DE-ESSER  ⏻  │ AUTOTUNE  ⏻   Gamme : …  [Écoute|Verrou]   │
│ ◉ Quantité   │ [Tonique ▾] [Gamme ▾]                      │ 300
│ ◉ Douceur    │ ◉ Vitesse   ◉ Humaniser   ◉ Quantité       │
│ ▮ réduction  │ [mini-clavier 12 notes]                    │
│ [Écoute]     │ [zone de la courbe]                        │
├──────────────┴────────────────────────────────────────────┤
│ EFFETS CRÉATIFS                                           │
│ [Harmonies][Doubleur][Formant][Saturation][Lo-fi]         │ 244
│ [Modulation][Stutter][Reverse][Delay][Reverb]             │
│  réglages de l'effet sélectionné                          │
└───────────────────────────────────────────────────────────┘
  240                         720
```

**Décisions visuelles** (`Theme`) :
- Couleurs : fond `#14161A`, panneau `#1D2026`, bordure `#2A2E36`, texte `#E8EAED`, texte secondaire `#8B93A1` ; accents : de-esser `#2DD4BF`, autotune `#7C5CFF`, effets `#FF8A3D`, avertissement `#F5B942`.
- Police sans empattement par défaut du système. Titres de panneau en capitales espacées, 13 px ; libellés 12 px ; valeurs 11 px.
- `Knob` : arc de 270°, piste `#2A2E36`, arc de valeur dans la couleur d'accent du panneau, libellé dessous, valeur avec unité affichée au survol ou pendant le geste ; double-clic = valeur par défaut.
- `Toggle` : pastille, pleine dans la couleur d'accent quand actif.
- Tuile d'effet : nom + interrupteur ; bordure d'accent quand l'effet est sélectionné, texte atténué quand il est éteint.
- Un module éteint garde ses réglages visibles, atténués à 45 %.

**Comportements :**
- Bandeau d'étape, en couleur d'avertissement : `v0.1 · étape 1 : interface seule, le son n'est pas encore traité`.
- Vumètres : barres verticales rafraîchies à 30 Hz, échelle de −60 à 0 dB, retombée de 24 dB par seconde.
- Libellé de gamme : en Verrou, `Gamme : ` + `scales::displayName` ; en Écoute, `Écoute… verrouille avant d'exporter`.
- Le bouton `[Écoute|Verrou]` pilote `tuneLock`.
- Mini-clavier : douze touches disposées comme un piano ; les notes de la gamme courante sont allumées. Un clic sur une touche passe `tuneScale` à Personnalisée et applique `scales::toggled` à la gamme alors affichée.
- Zone de la courbe et indicateur de réduction : dessinés vides (lignes de repère seulement) ; ils seront alimentés à l'étape 2.
- Clic sur une tuile : sélectionne l'effet (`setSelectedEffect`) et affiche ses réglages. Clic sur son interrupteur : bascule le paramètre `…On` sans changer la sélection.
- Chaque contrôle est lié à son paramètre par un attachement JUCE (automation et annulation gérées par l'hôte).

- [ ] **Step 1 : Tests qui échouent** (`tests/EditorTests.cpp`)

```cpp
TEST_CASE ("le catalogue couvre chaque paramètre exactement une fois")
    // union de deEsserModule, autotuneModule, effectModules (onParam + controls) + {inGain, outGain}
    // == ensemble de ParamIDs::all, sans doublon
TEST_CASE ("dix effets, dans l'ordre du document de conception")
TEST_CASE ("la fenêtre fait 960 × 600 à l'ouverture")
TEST_CASE ("ouvrir et fermer la fenêtre vingt fois")          // aucune fuite signalée, aucun plantage
TEST_CASE ("deux instances avec leur fenêtre en même temps")
TEST_CASE ("sélectionner chaque effet affiche ses réglages")  // pour i = 0..9 : setSelectedEffect(i) ;
                                                              // le panneau montre effectModules()[i].controls.size() contrôles
TEST_CASE ("la sélection d'effet survit à la sauvegarde")
TEST_CASE ("clic sur une touche du mini-clavier")             // Do majeure, clic sur Fa♯ → tuneScale == Personnalisée,
                                                              // customNotes == masque de Do majeure | bit 6
TEST_CASE ("le mini-clavier ne vide jamais la gamme")         // customNotes = 0b1, clic sur Do → inchangé
```

Les tests de fenêtre tournent avec un `juce::ScopedJuceInitialiser_GUI` ; sous Linux, lancés par `xvfb-run`.

- [ ] **Step 2 : Vérifier l'échec** — `ModuleDef` inconnu.

- [ ] **Step 3 : Écrire `ModuleCatalog`, `Theme`, `Controls`.** Réglages par module = ceux du tableau de la tâche 2, dans l'ordre du tableau, hors paramètre `…On`.

- [ ] **Step 4 : Écrire les panneaux et assembler `LaVoixEditor`.**

- [ ] **Step 5 : Écrire `tools/Snapshot.cpp`** — crée un processeur et sa fenêtre, appelle `createComponentSnapshot` à l'échelle 2, écrit le PNG.

- [ ] **Step 6 : Vérifier que les tests passent**

Run : `cmake --build build --target lavoix_tests lavoix_snapshot && xvfb-run -a ./build/tests/lavoix_tests`
Attendu : `All tests passed`.

- [ ] **Step 7 : Contrôle visuel**

Run : `xvfb-run -a ./build/lavoix_snapshot /tmp/…/lavoix-0.png 0`, puis pour les index 6 (Stutter) et 8 (Delay).
Regarder chaque image : aucun texte coupé ni superposé, les dix tuiles visibles, alignements propres, contraste lisible. Corriger et recommencer jusqu'à ce que ce soit le cas.

- [ ] **Step 8 : Commit** — `git commit -m "Add the plugin interface"`

---

### Task 6 : Fabrication GitHub, publication, notice d'installation

**Files:**
- Create: `.github/workflows/build.yml`, `packaging/INSTALLATION.txt`
- Modify: `README.md`

**Interfaces:**
- Consumes: cibles `LaVoix_VST3`, `LaVoix_AU`, `lavoix_tests`, `lavoix_snapshot`.
- Produces: à chaque envoi de code, une publication GitHub d'étiquette `dernier-build` contenant `LaVoix-macOS.zip`, `LaVoix-Windows.zip` et `apercu.png`.

**Décisions (`build.yml`) :**
- Déclencheurs : `push` sur toutes les branches, et `workflow_dispatch`. `concurrency` par branche, avec annulation de l'exécution précédente.
- Trois tâches de fabrication, toutes en `Release` :
  - `linux` sur `ubuntu-24.04` : paquets de `docs/Linux Dependencies.md` + `xvfb` ; construit `lavoix_tests`, `lavoix_snapshot`, `LaVoix_VST3` ; lance les tests sous `xvfb-run` ; génère `apercu.png`.
  - `macos` sur `macos-15` : `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` ; construit tests, VST3 et AU ; lance les tests ; signature ad hoc (`codesign --force --deep -s -`) des deux bundles ; archive avec `ditto -c -k`.
  - `windows` sur `windows-2025` : construit tests et VST3 ; lance les tests ; archive avec `Compress-Archive`.
- Validation par pluginval v1.0.4 (`https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_<Linux|macOS|Windows>.zip`), options `--strictness-level 10 --validate-in-process`, tests d'interface actifs (sous `xvfb-run` pour Linux) : le VST3 sur les trois systèmes, l'AU sur macOS après copie dans `~/Library/Audio/Plug-Ins/Components` et `killall -9 AudioComponentRegistrar`.
- Cache du dossier `build/_deps` (clé : système + hachage de `CMakeLists.txt`).
- Chaque archive contient le ou les bundles et `INSTALLATION.txt`. Dossier racine de l'archive : `LaVoix-macOS` ou `LaVoix-Windows`.
- Tâche `publier` (après les trois, `permissions: contents: write`) : supprime la publication et l'étiquette `dernier-build` si elles existent, puis recrée la publication sur le commit courant, marquée pré-version, avec les deux archives et `apercu.png`. Titre : `LaVoix — dernière fabrication`. Le texte indique la branche, le commit et renvoie à `INSTALLATION.txt`.

**`packaging/INSTALLATION.txt` et `README.md`** (français) contiennent :
- macOS, un seul bloc à coller dans le Terminal après avoir décompressé l'archive dans Téléchargements :

```bash
cd ~/Downloads/LaVoix-macOS && mkdir -p ~/Library/Audio/Plug-Ins/VST3 ~/Library/Audio/Plug-Ins/Components && cp -R LaVoix.vst3 ~/Library/Audio/Plug-Ins/VST3/ && cp -R LaVoix.component ~/Library/Audio/Plug-Ins/Components/ && xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/LaVoix.vst3 ~/Library/Audio/Plug-Ins/Components/LaVoix.component && echo "LaVoix est installé"
```

- Windows : copier le dossier `LaVoix.vst3` dans `C:\Program Files\Common Files\VST3`.
- Ableton : Préférences → Plug-Ins → activer les dossiers VST3 et Audio Units → « Rescanner » ; le plugin apparaît sous Plug-Ins → LaVoix.
- Mise à jour : refaire la même manipulation avec la nouvelle archive.
- Enregistrement : s'écouter sans le plugin pendant la prise (à partir de l'étape 2, le plugin ajoute un retard).
- Le `README.md` ajoute une présentation courte, l'état d'avancement (étape 1 sur 5) et le lien vers la page Releases.

- [ ] **Step 1 : Écrire `build.yml`, `INSTALLATION.txt`, `README.md`.**

- [ ] **Step 2 : Valider localement ce qui peut l'être**

Run : `python3 -c "import yaml,sys; yaml.safe_load(open('.github/workflows/build.yml'))"` → aucune erreur.
Run : pluginval Linux v1.0.4 sur `build/LaVoix_artefacts/Release/VST3/LaVoix.vst3` sous `xvfb-run`, niveau 10. Attendu : `SUCCESS`.

- [ ] **Step 3 : Commit et envoi**

```bash
git add .github packaging README.md
git commit -m "Add GitHub build, release publishing and install guide"
git push -u origin claude/lavoix-plugin
```

- [ ] **Step 4 : Suivre la fabrication jusqu'au bout**

Interroger `https://api.github.com/repos/17BenJ/LaVoix/actions/runs?branch=claude/lavoix-plugin` jusqu'à ce que l'exécution soit terminée. En cas d'échec : lire le journal de la tâche fautive, corriger, renvoyer, recommencer. Attendu : les quatre tâches en `success`.

- [ ] **Step 5 : Vérifier ce qui est publié**

Télécharger les deux archives depuis la publication `dernier-build` et contrôler :
- `LaVoix-macOS.zip` contient `LaVoix-macOS/LaVoix.vst3`, `LaVoix-macOS/LaVoix.component`, `LaVoix-macOS/INSTALLATION.txt` ; les deux exécutables sont des binaires universels (en-tête Mach-O « fat » avec les architectures `x86_64` et `arm64`).
- `LaVoix-Windows.zip` contient `LaVoix-Windows/LaVoix.vst3/Contents/x86_64-win/LaVoix.vst3` (PE 64 bits) et `INSTALLATION.txt`.
- `apercu.png` s'ouvre et montre l'interface.

- [ ] **Step 6 : Remettre à l'utilisateur**

Donner le lien de la publication et le bloc d'installation, et demander de confirmer que LaVoix s'ouvre dans Ableton (VST3 et AU), que la fenêtre s'affiche correctement et que les vumètres bougent.
