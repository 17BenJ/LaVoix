# LaVoix — Étape 2 : De-esser et Autotune — Plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Le plugin traite réellement le son : une analyse de la voix partagée, un de-esser sans seuil, un autotune qui trouve la gamme (Écoute / Verrou) et corrige les notes de façon musicale, le tout avec un retard fixe déclaré à Ableton, et l'affichage en direct de ce que fait le plugin.

**Architecture:** Tout le traitement vit dans `src/dsp/SignalPath` (sans dépendance à l'hôte) : `VoiceAnalyzer` écoute la somme mono (note, voisement, sifflance) ; `DeEsser` atténue une cloche centrée sur les sifflantes ; `PitchShifter` (TD-PSOLA, grains synchrones aux cycles de la voix) change la hauteur d'après le rapport que lui donne `PitchCorrector`, lui-même guidé par la gamme (verrouillée, ou trouvée par `KeyDetector`). Le processeur ne fait que relier paramètres, état et fenêtre. Toute l'horloge interne est comptée en échantillons d'entrée, jamais en blocs : le résultat ne dépend pas de la taille des blocs de l'hôte.

**Tech Stack:** inchangée (C++17, JUCE 9.0.6, CMake, Catch2 v3.16.1, pluginval v1.0.4, GitHub Actions). `juce::dsp::FFT` pour l'autocorrélation.

**Spec:** `docs/superpowers/specs/2026-12-07-lavoix-design.md` (sections 5.1 à 5.4, 5.6, 7).

Ce plan couvre l'étape 2 de la section 8. Les harmonies, le doubleur et le
formant (étape 3) réutiliseront `VoiceAnalyzer` et `PitchShifter` sans ajouter
de retard.

## Global Constraints

- Tout ce qui valait à l'étape 1 vaut toujours : VST3 + AU, Live 11/12, macOS universel et Windows 64 bits, JUCE 9 sous AGPLv3, libellés en français, La = 440 Hz, pas de signature Apple.
- **Aucune allocation mémoire, aucun verrou, aucun accès disque** dans `processBlock` (ni dans `processBlockBypassed`).
- **Latence fixe : 45 ms**, soit `lround(0.045 × fréquence)` échantillons, identique quels que soient les réglages et les modules actifs, déclarée à l'hôte.
- **Module éteint = signal inchangé**, au retard fixe près : de-esser éteint et autotune éteint ⇒ sortie = entrée retardée, bit pour bit.
- 60 paramètres, identifiants inchangés ; aucun paramètre ajouté à cette étape.
- 44,1 à 192 kHz ; mono → mono, mono → stéréo, stéréo → stéréo. Les autres fréquences ne doivent pas planter.
- Plage de note : 60 à 1100 Hz (détection tolérée de 58 à 1150 Hz).
- Le résultat ne dépend pas de la taille des blocs (même entrée, mêmes réglages ⇒ mêmes échantillons).
- Texte non ASCII : toujours via `theme::utf8` / `juce::String::fromUTF8`.
- Les tests passent en Release et en Debug, sans « JUCE Assertion » ni « Leaked objects » ; pluginval niveau 10 passe sur les trois systèmes.
- Chaque commit se termine par les deux lignes d'attribution de la session ; aucun nom de modèle dans le dépôt.

## Review Focus

1. **Voix irrégulière** (cycles de durée aléatoire ±15 %, « vocal fry ») : l'autotune doit se dégrader en douceur — sortie finie, niveau à ±3 dB de l'entrée, aucun grain en retard. → test en tâche 7.
2. **Échantillons invalides** (NaN, infini, valeurs énormes venant d'un plugin en amont) : le traitement redevient normal ensuite, la sortie reste finie. → test en tâche 8.
3. **Stéréo en opposition de phase** (gauche = −droite : la somme mono est nulle, l'analyse n'entend rien) : le son doit ressortir intact, retardé. → test en tâche 8.
4. **Automation brutale** (interrupteurs de-esser / autotune / écoute et tonique changés à chaque bloc pendant une voyelle) : sortie finie, aucun saut d'échantillon plus grand que 0,25 pleine échelle. → test en tâche 8.
5. **Changement de fréquence d'échantillonnage en cours de session et `reset()`** (`prepareToPlay` rappelé à 96 kHz après 44,1 kHz) : latence mise à jour, aucun reste de l'ancien son, aucune allocation en traitement. → test en tâche 8.

## Décisions de conception (à lire avant toute tâche)

**Horloge.** Le « temps d'entrée » d'un échantillon est son rang depuis `prepare()`/`reset()` (`int64`). Tous les modules se parlent en temps d'entrée.

**Budget de retard (45 ms).** Le de-esser retarde le son de 5 ms (anticipation). Le changement de hauteur a besoin, pour sortir l'instant *t* : du grain centré jusqu'à un cycle plus tard, dont la fin exige le cycle suivant, soit ≈ 2,5 cycles (≤ 17,2 ms chacun) plus l'attente du signal décimé (< 1 ms), et la trame d'analyse centrée (fenêtre de 40 ms ⇒ 20 ms + un pas). Ces besoins courent en parallèle ; 45 ms les couvre de justesse à 58 Hz : mesuré, la hauteur est exacte et aucun grain n'est en retard à partir de 58,3 Hz (La♯1) ; à 58,0 Hz pile, une partie des cycles n'est pas suivie. Un compteur `getLateGrainCount()` doit rester à 0 : c'est la preuve que le budget tient.

**Détection de note.** Somme mono → passe-bas FIR (4,5 kHz) → décimation par une puissance de deux (cadence d'analyse entre 20 et 40 kHz : 22,05 ou 24 kHz aux fréquences usuelles) → passe-haut 45 Hz → fenêtre de 40 ms, une trame tous les ≈ 2,7 ms (`lround(cadence / 375)` échantillons décimés). Méthode MPM : différence carrée normalisée (NSDF) par FFT, premier maximum ≥ 0,9 × le plus haut, interpolation parabolique ; `clarté` = hauteur de ce maximum. Continuité : si la trame précédente était voisée et qu'un maximum à ±6 % de son cycle atteint 0,8 × le plus haut, on le garde (évite les sauts d'octave). Voisé = clarté ≥ 0,6, niveau ≥ −60 dBFS, note dans la plage. Une maquette (hors dépôt) donne une erreur < 0,2 cent sur voyelle de synthèse stable.

**Sifflance.** (Révisé en tâche 4 : la première version, seuils 0,20 / 0,55 au-dessus de 3,5 kHz avec pénalité de voisement, n'entendait pas un « s » mêlé à une voyelle, cas exigé par la section 7 de la spec.) Sur la somme mono, à pleine cadence : `p` = énergie au-dessus de 4,5 kHz (Butterworth ordre 4) / énergie totale, lissées sur 3 ms. Indice brut = `clamp((p − 0,10) / (0,30 − 0,10))` : au-dessus de 4,5 kHz une voyelle chantée n'a presque rien (moins de 10 % même pour une dent de scie), une consonne presque tout, une consonne mêlée à une voyelle aussi forte qu'elle environ un tiers. Seul ce qui dure 1 ms compte (un clic n'est pas un « s »). Porte relative : l'indice est multiplié par une rampe de 0 à 1 entre −50 et −40 dB sous le niveau récent de la voix (suiveur de crête de l'énergie, relâchement 5 s), pour ne pas « dé-esser » le souffle entre deux phrases. Fréquence des sifflantes : passages par zéro du signal filtré pendant que l'indice dépasse 0,5 (moyenne glissante 0,25 s), bornée à 4–10 kHz, 6,5 kHz au départ.

**De-esser.** `sortie = x − k·bande`, `bande` = passe-bande d'ordre 2 à gain de crête unité (Q = 0,8) centré sur la fréquence des sifflantes : c'est exactement une cloche de profondeur `1 − k` ; `k·bande` est ce qu'on entend en mode Écoute. Réduction visée (dB) = `18 × Quantité × lissage(indice)` ; lissage = `smoothstep` entre `0,35·(1 − Douceur)` et `0,65 + 0,35·Douceur` ; attaque `1 + 2·Douceur` ms, relâchement `25 + 100·Douceur` ms (un pôle, en dB). Réduction nulle ⇒ `k = 0` ⇒ sortie = entrée retardée, exactement. La réduction visée est tenue pendant la durée de l'anticipation (le maximum des 5 dernières ms) : elle est en place avant le « s » et reste jusqu'à ce qu'il soit sorti. Éteint : relâchement en 5 ms, Écoute sans effet. Écoute : fondu de 5 ms.

**Repères de cycle.** `PitchShifter` pose un repère par cycle de la voix sur le signal décimé. Pour chaque repère il attend la trame d'analyse centrée au plus près, puis cherche le repère suivant à `τ*` du précédent : `τ*` maximise la ressemblance (corrélation normalisée) entre un cycle de son centré sur le repère (une moitié avant, une moitié après) et le même son `τ` plus tard, cherché à ±12 % du cycle annoncé par la trame. (Révisé en tâche 8 : comparé avant le repère, le cycle mesuré était celui d'une demi-période plus tôt, et une correction dure laissait 13 à 17 % d'un vibrato.) Ce qu'il faut attendre du signal décimé au-delà du repère est vérifié cycle par cycle contre ce qui reste du retard ; la recherche est raccourcie s'il le faut, et un cycle qui ne pourrait pas être mesuré en entier n'est pas suivi. Un cycle dont l'énergie est à plus de 15 dB sous le niveau de la trame n'est pas un cycle de voix (silence ou queue de filtre juste avant une attaque, que la trame de 40 ms annonce déjà comme une note). La longueur exacte du cycle est affinée entre deux échantillons : ressemblance recalculée par quarts d'échantillon (signal lu par interpolation sinc), puis parabole — une simple parabole sur les décalages entiers laissait une erreur de 0,03 échantillon par cycle, et les repères dérivaient puis sautaient. Ressemblance < 0,5 ⇒ cycle non voisé. Les repères sont ramenés vers la pointe d'énergie du cycle (énergie locale sur ≈ 0,8 ms ; correction seulement si l'énergie au repère est < 0,8 × le maximum ; pas ≤ +5 % ou ≥ −30 % du cycle) : un grain centré sur l'impulsion glottale garde le timbre, un grain centré entre deux impulsions creuse le spectre (la maquette le confirme : −5 dB contre −1 dB). Chaque repère retient de combien il a été déplacé. Hors voix : un repère tous les 4 ms. Le plus long cycle suivi est plafonné pour que le budget de retard tienne quoi qu'il arrive (deux cycles + l'attente du son, ou un cycle + l'attente de la trame, ≤ latence) ; au-delà, la voix est traitée comme non voisée. La note annoncée au `CycleListener` vient de `τ*`, la durée de l'écart entre repères.

**Synthèse (TD-PSOLA).** Chaque grain va du repère précédent au repère suivant, fenêtré en demi-cosinus carrés complémentaires (la somme des fenêtres vaut 1). Repères de synthèse espacés de `(cycle de la voix) / rapport`, le cycle étant l'écart entre repères moins le déplacement du repère suivant ; quand la synthèse passe un repère déplacé, elle se décale d'autant (sans cela, un repère recalé faisait sauter un grain : un cycle de sortie trop long, audible à l'attaque d'une note) ; chacun rejoue le grain du dernier repère d'analyse situé à ou avant lui, placé à une position fractionnaire par interpolation sinc fenêtrée (16 points, fenêtre de Kaiser β = 6, 128 phases, phase 0 = copie exacte ; 16 points plutôt que 8 : erreur < −60 dB jusqu'à 18 kHz au lieu de −30 dB à 15 kHz, pour un coût négligeable). Rapport = 1 et repères confondus ⇒ reconstruction exacte. Dans les passages non voisés, les repères de synthèse se recalent sur ceux d'analyse (10 % de l'écart par grain, puis accrochage) : un bruit ressort inchangé. Un grain posé trop tard est tronqué et compté (`getLateGrainCount()`, remis à zéro par `prepare()` seulement).

**Correction.** Une décision par cycle. Note de décision = note du cycle lissée (25 ms). Cible = note de la gamme la plus proche, avec hystérésis : on ne change de cible que si la voix dépasse le milieu entre les deux notes de plus de 15 % de leur écart (écart à la cible > 0,65 × la distance jusqu'à l'autre note). Début de note (ajout de la relecture finale) : après tout cycle non voisé, ou dès qu'un cycle est lu à plus d'un demi-ton de la note suivie, la note est « surveillée » pendant 30 ms : pas de lissage ni d'hystérésis, la note retenue est le cycle le plus récent si les trois derniers s'accordent à 0,5 demi-ton près, sinon celui du milieu des trois, et la cible est la note de la gamme la plus proche. Les premiers cycles d'une note sont les plus mal mesurés (la bouche met une dizaine de ms à résonner) : ainsi un cycle mal lu ne déplace rien, et une note qui suit une consonne brève ou un saut n'est jamais tirée vers la précédente. Vitesse : constante de temps `0,4 × (1 − Vitesse)^2,5` s (0 = instantané à 100 %). Humaniser `h` : correction voulue = `(1 − h)·(cible − note) + h·(−écart)`, où `écart` est la distance moyenne du chanteur à sa cible (moyenne lente, 120 ms), apprise seulement tant que la note du cycle ne quitterait pas la cible, et conservée d'une note à la suivante : à `h = 1` la note est déplacée en bloc (vibrato et glissés intacts), un changement de note chanté juste n'est pas déformé. La cible ne glisse pas. Quantité : facteur sur la correction. Correction bornée à ±12 demi-tons. Silence de plus de 60 ms : cible, écart et correction oubliés. Pendant un cycle non voisé, `getSungNote()` et `getCorrectedNote()` valent −1 ; `getTargetNote()` garde la cible jusqu'à l'oubli.

**Gamme.** `KeyDetector` cumule le temps passé sur chaque note (trames voisées de clarté ≥ 0,7, note stable : pente du centre < 4 demi-tons/s ; poids triangulaire selon l'écart au demi-ton). Ensemble de notes = la gamme diatonique qui contient le plus de temps ; nom majeur ou mineur relatif = corrélation avec les profils de Krumhansl-Kessler. Confiance : *aucune* (< 1,5 s), *sûre* (≥ 6 s, ≥ 92 % du temps dans la gamme, ≥ 7 points d'avance sur toute autre gamme, ≥ 5 notes à ≥ 3 %), sinon *probable*. Une fois sûre, la gamme le reste tant que ≥ 85 % du temps y tient et qu'elle garde ≥ 3 points d'avance (révisé en tâche 8 : sans cela, une seule fausse note — celle-là même que la gamme sert à corriger — faisait retomber la correction en chromatique). En Écoute, la correction n'utilise la gamme trouvée que si elle est sûre ; sinon chromatique. Au verrouillage, la gamme trouvée (sûre ou probable) est recopiée dans Tonique et Gamme.

## Structure des fichiers

```
src/dsp/Timing.h                  constantes de retard et de plage (en-tête seul)
src/dsp/Decimator.h/.cpp          passe-bas FIR + décimation
src/dsp/PitchDetector.h/.cpp      note d'une fenêtre (MPM)
src/dsp/VoiceAnalyzer.h/.cpp      analyse partagée : trames, signal décimé, sifflance
src/dsp/DeEsser.h/.cpp
src/music/KeyDetector.h/.cpp      gamme la plus probable
src/dsp/PitchCorrector.h/.cpp     note visée et correction, cycle par cycle
src/dsp/PitchShifter.h/.cpp       repères de cycle + synthèse PSOLA
src/dsp/PitchHistory.h            file sans verrou audio → fenêtre (en-tête seul)
src/dsp/SignalPath.h/.cpp         la chaîne complète et ses données d'affichage
src/PluginProcessor.h/.cpp        (modifié) latence, réglages, verrou, bypass
src/ui/DeEsserPanel, AutotunePanel, ScaleKeyboard, PitchTrace, HeaderBar  (modifiés)
tests/support/VoiceSynth.h        voix de synthèse (en-tête seul)
tests/support/Measure.h           instruments de mesure (en-tête seul)
tests/support/AllocationGuard.h/.cpp   compte les allocations d'un fil
tests/SupportTests.cpp, PitchDetectorTests.cpp, VoiceAnalyzerTests.cpp,
tests/DeEsserTests.cpp, KeyDetectorTests.cpp, PitchCorrectorTests.cpp,
tests/PitchShifterTests.cpp, VoiceTests.cpp (bout en bout), ProcessorTests.cpp (modifié)
tools/Render.cpp                  lavoix_render : fichier → traitement → mesures, spectrogramme
```

Commandes (depuis `/home/user/lavoix`) :

- compiler : `cmake --build build --target lavoix_tests`
- un groupe : `xvfb-run -a build/tests/lavoix_tests "[étiquette]"`
- tout : `xvfb-run -a ctest --test-dir build --output-on-failure`

Signal de référence des tests, sauf mention : 48 kHz, voyelle de synthèse
« a » (`testing::synthVoice`), crête 0,25.

---

### Task 1 : Voix de synthèse et instruments de mesure

**Files:**
- Create: `tests/support/VoiceSynth.h`, `tests/support/Measure.h`, `tests/SupportTests.cpp`
- Modify: `tests/CMakeLists.txt` (source ajoutée ; dossier `tests` dans les chemins d'inclusion)

**Interfaces:**
- Consumes: rien.
- Produces (namespace `testing`, tout `inline`) :
  - `double midiToHz (double midi)`, `double hzToMidi (double hz)`, `double centsBetween (double hz, double referenceHz)`.
  - `struct VoiceSpec { double sampleRate = 48000.0; std::function<double (double seconds)> midiNote; std::function<double (double seconds)> gain; float peak = 0.25f; float breath = 0.0f; double maxPartialHz = 9000.0; juce::uint32 seed = 1; };` — `midiNote` obligatoire ; `gain` facultatif (enveloppe 0..1) ; `breath` = bruit blanc ajouté, en proportion de la crête.
  - `juce::AudioBuffer<float> synthVoice (const VoiceSpec&, int numSamples)` — mono. Somme d'harmoniques `A_h·cos(h·φ + θ_h)` ; `A_h`, `θ_h` = module et phase, à `h·f0`, d'une cascade de trois résonateurs à deux pôles (700/90, 1200/110, 2600/160 Hz) divisée par `h` ; harmoniques au-dessus de `maxPartialHz` ou de 0,45 × fréquence omis ; normalisé à `peak` avant enveloppe.
  - `juce::AudioBuffer<float> synthSibilant (double sampleRate, int numSamples, double centreHz, float peak, juce::uint32 seed)` — bruit blanc filtré passe-bande (Q = 1,5) autour de `centreHz`.
  - `juce::AudioBuffer<float> synthPulses (double sampleRate, int numSamples, double meanHz, double jitter, juce::uint32 seed)` — train d'impulsions filtré par les mêmes résonateurs, chaque cycle allongé ou raccourci au hasard de ±`jitter`.
  - `double measureFrequency (const float* x, int length, double sampleRate, double nearHz)` — fréquence du partiel le plus proche de `nearHz` : démodulation complexe à `nearHz` sur deux moitiés fenêtrées (Hann), différence de phase.
  - `std::vector<double> trackFrequency (const float* x, int length, double sampleRate, double nearHz, int window, int hop)` — même mesure sur fenêtres glissantes.
  - `double levelDb (const float* x, int length)` (RMS, −200 si nul), `double bandLevelDb (const float* x, int length, double sampleRate, double lowHz, double highHz)` (FFT double précision, fenêtre de Hann), `double offHarmonicDb (const float* x, int length, double sampleRate, double fundamentalHz, double maxHz)` (énergie à plus de 4 cases FFT d'un harmonique, rapportée à l'énergie entre `0,5·f0` et `maxHz`).
  - `int measureDelay (const float* reference, const float* delayed, int length, int maxDelay)` — retard qui maximise la corrélation.
  - `juce::AudioBuffer<float> delayed (const juce::AudioBuffer<float>&, int samples)` — même taille, zéros en tête.
  - `double maxDifferenceDb (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, int from, int to)` — plus grand écart absolu, en dB pleine échelle (−200 si identiques).

- [ ] **Step 1 : écrire les tests** (`[support]`) :
  - `synthVoice` à La3 (MIDI 57) : `measureFrequency(..., 220)` = 220 Hz à ±0,5 cent ; crête = 0,25 ± 0,001.
  - Vibrato `57 + 0,5·sin(2π·5,5·t)` : `trackFrequency` (fenêtre 1440, pas 240) suit la note vraie à ±3 cents RMS entre 0,2 et 0,8 s.
  - Timbre : `bandLevelDb(600–800)` dépasse `bandLevelDb(1500–2200)` d'au moins 6 dB.
  - `bandLevelDb` d'une sinusoïde 1 kHz d'amplitude 0,5 dans 900–1100 Hz = −9,03 ± 0,1 dB ; hors bande < −80 dB.
  - `synthSibilant (48000, 4800, 6500, 0,2)` : ≥ 90 % de l'énergie entre 4 et 10 kHz.
  - `synthPulses` jitter 0 à 110 Hz : `measureFrequency` = 110 ± 2 cents ; jitter 0,15 : niveau fini et non nul.
  - `measureDelay` retrouve 1234 échantillons sur un bruit ; `offHarmonicDb` d'une voyelle stable < −40 dB, d'un bruit blanc > −3 dB.
- [ ] **Step 2 : compiler — attendu : échec** (en-têtes absents).
- [ ] **Step 3 : écrire `VoiceSynth.h` et `Measure.h`.**
- [ ] **Step 4 : `[support]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add a synthetic voice and measuring tools for the sound tests`.

---

### Task 2 : Détection de note

**Files:**
- Create: `src/dsp/Timing.h`, `src/dsp/Decimator.h/.cpp`, `src/dsp/PitchDetector.h/.cpp`, `tests/PitchDetectorTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces :
  - `namespace timing { inline constexpr double latencySeconds = 0.045, deEsserLookaheadSeconds = 0.005, analysisWindowSeconds = 0.040, minPitchHz = 58.0, maxPitchHz = 1150.0; int latencySamples (double sampleRate) noexcept; int deEsserLookaheadSamples (double sampleRate) noexcept; }` (`lround`).
  - `class Decimator { void prepare (double sampleRate); void reset() noexcept; int getFactor() const noexcept; double getOutputRate() const noexcept; int getDelaySamples() const noexcept; bool push (float input, float& output) noexcept; };` — facteur = plus grande puissance de deux gardant la cadence de sortie ≥ 20 kHz (1 sous 40 kHz) ; FIR sinc fenêtré (Blackman), `12 × facteur + 1` coefficients, coupure 4,5 kHz ; retard = `6 × facteur` échantillons d'entrée ; `push` rend `true` une fois sur `facteur`, la première au premier appel.
  - `class PitchDetector { struct Result { float frequencyHz = 0.0f; float clarity = 0.0f; }; void prepare (double analysisRate); int getWindowSize() const noexcept; Result analyse (const float* window, float previousHz) noexcept; };` — fenêtre = `lround(0.040 × cadence)` ; `previousHz` = note de la trame précédente si elle était voisée, sinon 0.

- [ ] **Step 1 : tests** (`[decimator]`, `[pitch]`) :
  - Facteurs : 44 100→2, 48 000→2, 88 200→4, 96 000→4, 176 400→8, 192 000→8, 32 000→1, 22 050→1, 384 000→16 ; retard = 6 × facteur.
  - Décimateur à 48 et 192 kHz : une sinusoïde à 500 Hz passe à ±1 dB ; des sinusoïdes dont le repli tomberait sur 500, 2000 et 5000 Hz sont atténuées d'au moins 50 dB ; une impulsion ressort centrée sur le retard annoncé.
  - Voyelle stable, tous les 3 demi-tons de MIDI 35 à 84, plus 1100 Hz, à 44,1 et 48 kHz (via `Decimator`) : erreur ≤ 3 cents, clarté ≥ 0,9.
  - Sinusoïde pure à 60, 110, 440, 1100 Hz : erreur ≤ 3 cents.
  - Fondamentale absente (harmoniques 2 à 8 de 150 Hz) : 150 Hz ± 3 cents.
  - Bruit blanc : clarté < 0,5. Silence : fréquence 0, clarté 0.
  - Même voyelle 50 dB plus bas : même note à ±1 cent.
  - Continuité : voyelle à 220 Hz dont une impulsion sur deux est affaiblie de 25 % (`gain`), `previousHz = 220` ⇒ 220 Hz ± 10 cents ; voyelle propre à 110 Hz avec `previousHz = 220` ⇒ 110 Hz ± 3 cents.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `Timing.h`, `Decimator`, `PitchDetector`** (NSDF de type II : autocorrélation par FFT avec bourrage de zéros, normalisation par somme cumulée des carrés ; aucune allocation dans `analyse`).
- [ ] **Step 4 : `[decimator]` et `[pitch]` passent ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add pitch detection`.

---

### Task 3 : Analyse de la voix partagée

**Files:**
- Create: `src/dsp/VoiceAnalyzer.h/.cpp`, `tests/VoiceAnalyzerTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `Decimator`, `PitchDetector`, `timing`.
- Produces :
  ```cpp
  struct VoiceFrame { float frequencyHz = 0.0f; float clarity = 0.0f; float levelDb = -120.0f; bool voiced = false; };

  class VoiceAnalyzer
  {
  public:
      static constexpr float voicedClarity = 0.6f;
      static constexpr float voicedLevelDb = -60.0f;

      void prepare (double sampleRate);
      void reset() noexcept;
      void push (float monoSample) noexcept;                      // temps d'entrée = nombre d'appels précédents

      int getFrameInterval() const noexcept;                      // échantillons d'entrée entre deux trames
      std::int64_t getNewestFrameTime() const noexcept;           // centre de la dernière trame ; négatif avant la première
      std::int64_t getFrameCount() const noexcept;                // trames produites depuis reset
      VoiceFrame getFrameAt (std::int64_t inputTime) const noexcept;   // trame au centre le plus proche (64 gardées)

      int getDecimation() const noexcept;
      std::int64_t getNewestDecimatedIndex() const noexcept;      // l'indice i correspond au temps d'entrée i × getDecimation()
      float getDecimated (std::int64_t index) const noexcept;     // 0 hors des 4096 derniers

      float getSibilance() const noexcept;                        // 0..1, pour l'échantillon qui vient d'être poussé
      float getSibilantFrequencyHz() const noexcept;              // 4000..10000
  };
  ```
  Le retard du filtre de décimation est compensé dans l'indexation : `getDecimated (i)` vaut le signal filtré à l'instant d'entrée `i × D`. Une trame est calculée tous les `lround(cadence / 375)` échantillons décimés, sur les `fenêtre` derniers ; son temps est le centre de cette fenêtre.

- [ ] **Step 1 : tests** (`[analyzer]`) :
  - Au moins 300 trames par seconde à 44,1, 48, 96 et 192 kHz ; `getNewestFrameTime` croît de `getFrameInterval()` à chaque trame.
  - Horodatage : glissando linéaire de MIDI 50 à 62 en 0,5 s (24 demi-tons/s) ; pour chaque trame voisée entre 0,1 et 0,4 s, la note de la trame est à ±6 cents de la note vraie à `temps de la trame / fréquence`.
  - Alignement du signal décimé : une impulsion à l'instant 4800 donne le maximum de `|getDecimated|` à l'indice `4800 / D` ± 1.
  - Voyelle : voisée, note juste à ±3 cents ; bruit blanc : non voisé ; silence : non voisé, niveau ≤ −100 dB ; voyelle + composante continue de 0,2 : note juste à ±3 cents.
  - Sifflance : `synthSibilant` 6,5 kHz ⇒ indice ≥ 0,9 après 20 ms ; voyelle ⇒ ≤ 0,05 ; voyelle soufflée (`breath = 0,05`) ⇒ ≤ 0,2 ; les mêmes signaux 40 dB plus bas ⇒ mêmes indices à ±0,05 ; silence ⇒ 0.
  - Porte relative : 0,5 s de voyelle à 0,25 puis 0,5 s de bruit blanc à −60 dB sous elle ⇒ indice ≤ 0,05 sur le bruit.
  - Fréquence des sifflantes : après 0,3 s de sifflante centrée sur 5 kHz, valeur entre 4,2 et 6 kHz ; centrée sur 8 kHz, entre 6,8 et 9,6 kHz ; avant toute sifflante, 6500.
  - `reset()` remet les compteurs et l'état à zéro : deux rendus successifs du même signal sont identiques.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `VoiceAnalyzer`.**
- [ ] **Step 4 : `[analyzer]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add the shared voice analysis`.

---

### Task 4 : De-esser

**Files:**
- Create: `src/dsp/DeEsser.h/.cpp`, `tests/DeEsserTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `VoiceAnalyzer::getSibilance()`, `getSibilantFrequencyHz()`, `timing::deEsserLookaheadSamples`.
- Produces :
  ```cpp
  class DeEsser
  {
  public:
      static constexpr float maxReductionDb = 18.0f;
      static constexpr int maxChannels = 2;
      struct Settings { bool on = true; float amount = 0.5f; float softness = 0.5f; bool listen = false; };

      void prepare (double sampleRate, int numChannels);
      void reset() noexcept;
      void setSettings (const Settings&) noexcept;
      int getDelaySamples() const noexcept;
      /** Un échantillon par canal ; rend celui d'il y a getDelaySamples(), sifflantes réduites. */
      void process (const float* input, float* output, int numChannels, float sibilance, float sibilantHz) noexcept;
      float getReductionDb() const noexcept;       // réduction en cours, ≥ 0
  };
  ```

- [ ] **Step 1 : tests** (`[deesser]`, à travers un `VoiceAnalyzer` réel) — signal : 1,2 s de voyelle à 220 Hz ; de 0,5 à 0,7 s, une sifflante (6,5 kHz, crête 0,2) s'y ajoute :
  - Quantité 100 %, Douceur 0 : niveau 5–8 kHz entre 0,55 et 0,68 s réduit d'au moins 10 dB par rapport à l'entrée ; Quantité 50 % : entre 5 et 10 dB ; Quantité 0 : sortie = entrée retardée, exactement.
  - La voyelle ne bouge pas : hors de la sifflante (0,1–0,45 s et 0,8–1,1 s), `maxDifferenceDb` avec l'entrée retardée ≤ −60 dB ; pendant la sifflante, niveau 100–2000 Hz à ±0,5 dB de l'entrée.
  - Anticipation : sur les 2 premières millisecondes de la sifflante, réduction 5–8 kHz ≥ 60 % (en dB) de la réduction en régime établi.
  - Indépendance du niveau : même signal 30 dB plus bas ⇒ même réduction à ±0,5 dB.
  - Voyelle soufflée seule (`breath = 0,05`) : `getReductionDb()` ne dépasse jamais 1 dB.
  - Écoute : sortie (écoute) + sortie (normale) = entrée retardée à −80 dB près ; pendant la voyelle seule, sortie (écoute) ≤ −60 dBFS.
  - Douceur : après la fin de la sifflante, la réduction retombe sous 1 dB en moins de 80 ms à Douceur 0 et en plus de 120 ms à Douceur 100 %.
  - Éteint : sortie = entrée retardée de `getDelaySamples()`, bit pour bit ; l'allumer et l'éteindre en plein signal ne produit aucun saut > 0,05 entre deux échantillons d'une sinusoïde 6 kHz d'amplitude 0,2.
  - Stéréo : même gain sur les deux canaux (un canal = voix, l'autre = voix × 0,5 ⇒ sortie droite = 0,5 × sortie gauche à −80 dB près).
  - Retard = `timing::deEsserLookaheadSamples` à 44,1, 48, 96, 192 kHz ; sortie finie à toutes ces fréquences.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `DeEsser`.**
- [ ] **Step 4 : `[deesser]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add the de-esser`.

---

### Task 5 : Détection de la gamme

**Files:**
- Create: `src/music/KeyDetector.h/.cpp`, `tests/KeyDetectorTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `scales::maskFor`, `scales::Type`.
- Produces :
  ```cpp
  class KeyDetector
  {
  public:
      enum class Confidence { none, probable, sure };
      struct Estimate { Confidence confidence = Confidence::none; int tonic = 0; bool minor = false; scales::Mask mask = scales::allNotes; };

      void reset() noexcept;
      /** Une trame d'analyse : `seconds` de chant sur `midiNote` (ou de silence si !voiced). */
      void push (bool voiced, float midiNote, float clarity, float seconds) noexcept;
      Estimate getEstimate() const noexcept;
      float getListenedSeconds() const noexcept;     // temps retenu, toutes notes confondues
  };
  ```
  `mask` = notes de la gamme trouvée (identique pour un majeur et son relatif mineur) ; `allNotes` tant que la confiance est `none`.

- [ ] **Step 1 : tests** (`[key]`) — mélodies simulées trame par trame (pas de 2,7 ms, clarté 0,95), notes tenues 0,3 s, 10 ms non voisées entre deux notes :
  - Gamme de Do majeur montante et descendante puis arpège, terminée par 1 s de Do : masque = Do majeur, tonique 0, majeur, confiance sûre.
  - Les mêmes notes, mélodie centrée sur La (débute et finit par 1 s de La, Mi insistant) : masque identique, tonique 9, mineur.
  - Mi♭ majeur et Fa♯ mineur (transpositions) : bon masque, bonne tonique.
  - Chaque note chantée 20 cents trop bas, avec vibrato ±30 cents : même résultat.
  - Mélodie pentatonique (Do Ré Mi Sol La), 20 s : confiance jamais sûre ; masque contient les cinq notes.
  - Moins de 1,5 s de chant : confiance aucune, masque `allNotes`.
  - Glissandos seuls (24 demi-tons/s) : `getListenedSeconds()` reste < 0,2 s.
  - `reset()` : confiance aucune, temps 0.
  - Trames non voisées ou de clarté 0,5 : ignorées.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `KeyDetector`** (`push` sans allocation ni boucle longue ; `getEstimate` : 12 gammes × 12 notes).
- [ ] **Step 4 : `[key]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add key detection`.

---

### Task 6 : Note visée et correction

**Files:**
- Create: `src/dsp/PitchCorrector.h/.cpp`, `tests/PitchCorrectorTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `scales::Mask`, `scales::contains`.
- Produces :
  ```cpp
  class PitchCorrector
  {
  public:
      struct Settings { float speed = 0.5f; float humanize = 0.5f; float amount = 1.0f; scales::Mask mask = scales::allNotes; };

      void reset() noexcept;
      void setSettings (const Settings&) noexcept;
      /** Un cycle de la voix (voiced = false : consonne, souffle, silence). Rend la correction en demi-tons. */
      float process (bool voiced, float midiNote, float seconds) noexcept;
      float getTargetNote() const noexcept;       // note MIDI visée, −1 s'il n'y en a pas
      float getSungNote() const noexcept;         // note chantée lissée, −1 hors voix
      float getCorrectedNote() const noexcept;    // note chantée + correction, −1 hors voix
  };
  ```

- [ ] **Step 1 : tests** (`[corrector]`, cycles de 5 ms sauf mention) :
  - Vitesse 100 %, Humaniser 0, chromatique, note 68,65 : première correction = +0,35 ± 0,001 ; cible 69.
  - Vitesse 50 % (constante ≈ 71 ms) : après 71 ms, correction entre 0,55 et 0,70 × 0,35 ; après 400 ms, ≥ 0,99 × 0,35. Vitesse 0 (400 ms) : après 400 ms, entre 0,55 et 0,70 × 0,35.
  - Hystérésis : note alternant 69,4 / 69,6 toutes les 100 ms pendant 2 s ⇒ la cible ne change jamais après la première ; 69,7 tenu ⇒ cible 70 ; retour à 69,4 ⇒ reste 70 ; 69,3 ⇒ 69.
  - Vibrato `69,1 + 0,4·sin(2π·5,5·t)`, Humaniser 100 %, Vitesse 100 % : après 0,5 s, l'amplitude crête à crête de (note + correction) ≥ 0,9 × 0,8 et sa moyenne = 69 ± 0,03. Humaniser 0, Vitesse 100 % : (note + correction) = 69 ± 0,001 à chaque cycle.
  - Quantité 50 % : correction = moitié de celle à 100 % (±1 %) en régime établi. Quantité 0 : correction exactement 0.
  - Non voisé : rend 0 ; après plus de 60 ms non voisées, `getTargetNote()` = −1 et `getSungNote()` = −1 ; une interruption de 20 ms garde la cible affichée et la correction en cours (Vitesse, écart appris par Humaniser), mais ce qui est chanté ensuite est une nouvelle note : cible = note la plus proche, sans hystérésis.
  - Gamme : masque Do majeur, note 61,2 ⇒ cible 62 ; 60,8 ⇒ 60. Masque d'une seule note (La) : note 64 ⇒ cible 69. La correction ne sort jamais de ±12.
  - Changement de masque en cours de note : si la cible n'appartient plus à la gamme, elle est rechoisie au cycle suivant.
  - Indépendance de la cadence : le même contour (note 68,65, Vitesse 50 %) en cycles de 2 ms et de 8 ms donne la même correction à ±5 % à 50, 100 et 200 ms.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `PitchCorrector`.**
- [ ] **Step 4 : `[corrector]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add target note selection and correction`.

---

### Task 7 : Changement de hauteur

**Files:**
- Create: `src/dsp/PitchShifter.h/.cpp`, `tests/PitchShifterTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `VoiceAnalyzer` (trames, signal décimé), `timing`.
- Produces :
  ```cpp
  class PitchShifter
  {
  public:
      static constexpr int maxChannels = 2;

      /** Informé de chaque cycle de la voix, dans l'ordre ; répond par le rapport de hauteur à lui appliquer. */
      class CycleListener
      {
      public:
          virtual ~CycleListener() = default;
          virtual float cycleFound (bool voiced, float midiNote, float seconds) noexcept = 0;
      };

      void prepare (double sampleRate, int numChannels, int inputDelaySamples, int latencySamples);
      void reset() noexcept;
      void setListener (CycleListener* listenerToUse) noexcept;     // nullptr : rapport 1 partout
      /** Une fois par échantillon d'entrée, juste après analyzer.push().
          input : échantillon du temps d'entrée (maintenant − inputDelaySamples) ;
          shifted et dry : échantillons du temps d'entrée (maintenant − latencySamples). */
      void process (const VoiceAnalyzer& analyzer, const float* input,
                    float* shifted, float* dry, int numChannels) noexcept;
      int getLateGrainCount() const noexcept;                       // doit rester à 0
  };
  ```
  Pour un cycle non voisé, la réponse du `CycleListener` est ignorée (rapport 1). Rapport borné à [0,5 ; 2].

- [ ] **Step 1 : tests** (`[shifter]` ; banc : `VoiceAnalyzer` + `PitchShifter`, `inputDelaySamples = 0`, latence `timing::latencySamples`) :
  - Sans `CycleListener` : `dry` = entrée retardée de la latence, bit pour bit ; `shifted` = la même à −100 dB près, pour une voyelle (110, 220, 880 Hz), un bruit blanc et du silence (zéros exacts), à 44,1, 48, 96 et 192 kHz.
  - Rapport fixe sur les cycles voisés : voyelle à 220 Hz, rapports `2^(1/12)`, `2^(−2/12)`, `2^(4/12)` ⇒ fondamentale de la sortie (mesurée entre 0,3 et 0,9 s) = 220 × rapport à ±2 cents ; de même à 110, 440 et 880 Hz pour `2^(1/12)`.
  - Timbre : voyelle à 110 Hz, rapports `2^(1/12)` et `2^(−2/12)` ⇒ niveaux des bandes 300–1000, 1000–2000 et 2000–3500 Hz à ±2,5 dB de ceux de l'entrée, une fois retranché `10·log10(rapport)`.
  - Pureté : voyelle à 220 Hz, rapport `2^(1/12)` ⇒ `offHarmonicDb` de la sortie ≤ −35 dB (jusqu'à 6 kHz).
  - Vibrato (`57 + 0,5·sin(2π·5,5·t)`), rapport `2^(1/12)` : la courbe de la sortie = celle de l'entrée + 100 cents, à ±6 cents RMS (retard compensé).
  - Bruit blanc, `CycleListener` demandant 1,06 : `shifted` = entrée retardée à −100 dB près.
  - Voyelle – bruit – voyelle (0,4 s chacun), rapport 1,06 sur le voisé : au cœur du bruit (0,5–0,75 s), `shifted` = entrée retardée à −80 dB près.
  - Alignement : voyelle dont le gain passe de 0 à 1 à 0,300 s ⇒ l'énergie de la sortie (fenêtres de 5 ms) franchit la moitié de sa valeur finale à 0,300 s + latence, à ±10 ms.
  - `CycleListener` de contrôle : pour la voyelle à 220 Hz, les cycles voisés annoncés ont une note à ±10 cents de 220 Hz et une durée à ±2 % de 1/220 s ; pour le bruit, aucun cycle voisé.
  - Budget : `getLateGrainCount() == 0` pour une voyelle à 58, 60, 110 et 1100 Hz, un glissando 60→240 Hz, la suite voyelle – bruit – voyelle, aux quatre fréquences d'échantillonnage.
  - **Review Focus 1** : `synthPulses` (110 Hz, jitter 0,15), rapport 1,06 ⇒ sortie finie, niveau à ±3 dB de l'entrée, `getLateGrainCount() == 0`.
  - `reset()` au milieu d'un signal puis reprise : sortie finie, puis de nouveau conforme après 0,2 s.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `PitchShifter`** (anneaux alloués dans `prepare` ; `process` sans allocation).
- [ ] **Step 4 : `[shifter]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add pitch shifting by voice-synchronous grains`.

---

### Task 8 : La chaîne complète dans le plugin

**Files:**
- Create: `src/dsp/PitchHistory.h`, `src/dsp/SignalPath.h/.cpp`, `tests/support/AllocationGuard.h/.cpp`, `tests/VoiceTests.cpp`
- Modify: `src/PluginProcessor.h/.cpp`, `src/params/ParamIDs.h` (commentaire : l'ordre des listes de choix est figé), `tests/ProcessorTests.cpp`, `tests/TestHelpers.h`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: tout ce qui précède.
- Produces :
  ```cpp
  struct PitchPoint { float sung = -1.0f; float corrected = -1.0f; };   // notes MIDI ; < 0 : pas de note

  class PitchHistory     // un écrivain (audio), un lecteur (fenêtre), sans verrou
  {
  public:
      static constexpr int pointsPerSecond = 100;
      void push (PitchPoint point) noexcept;
      int pull (PitchPoint* destination, int maxPoints) noexcept;
      void clear() noexcept;
  };

  class SignalPath
  {
  public:
      struct Settings
      {
          bool deEsserOn = true, deEsserListen = false;
          float deEsserAmount = 0.5f, deEsserSoftness = 0.5f;       // 0..1
          bool tuneOn = true;
          float tuneSpeed = 0.5f, tuneHumanize = 0.5f, tuneAmount = 1.0f;   // 0..1
          bool scaleLocked = false;
          scales::Mask lockedMask = scales::allNotes;
      };

      void prepare (double sampleRate, int numChannels);
      void reset() noexcept;                    // efface le son en cours, garde ce qui a été appris de la gamme
      void restartListening() noexcept;         // tout fil : oublier la gamme apprise
      void process (float* const* channels, int numChannels, int numSamples, const Settings&) noexcept;
      int getLatencySamples() const noexcept;

      float readDeEsserReductionDb() noexcept;  // plus forte réduction depuis le dernier appel
      KeyDetector::Estimate getKeyEstimate() const noexcept;
      float getSungNote() const noexcept;       // −1 hors voix
      float getTargetNote() const noexcept;     // −1 si l'autotune est éteint ou hors voix
      PitchHistory& getPitchHistory() noexcept;
      int getLateGrainCount() const noexcept;
  };
  ```
  Dans `LaVoixProcessor` : `void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;` `void reset() override;` `SignalPath& getSignalPath() noexcept;` `void lockScale (bool copyDetected);` (fil des messages : recopie d'abord la gamme entendue dans `tuneKey`/`tuneScale` si `copyDetected` et confiance ≠ aucune, puis met `tuneLock` à 1) ; `void restartListening();`.
- Règles :
  - Trajet : entrée assainie (tout échantillon non fini ou de module > 100 devient 0) → copie mono→stéréo → gain d'entrée → vumètre → `SignalPath` → gain de sortie → vumètre.
  - `prepareToPlay` : `setLatencySamples (timing::latencySamples (sampleRate))`.
  - Autotune allumé/éteint : fondu de 20 ms entre `shifted` et `dry` ; éteint depuis plus de 20 ms ⇒ `dry` seul (bit pour bit).
  - Gamme utilisée : verrou ⇒ `lockedMask` (paramètres + notes personnalisées) ; Écoute ⇒ gamme trouvée si sûre, sinon chromatique. Le `KeyDetector` n'écoute qu'en Écoute ; il est remis à zéro au passage Verrou → Écoute, sur `restartListening()` et au chargement d'un état.
  - Verrou engagé depuis l'hôte (panneau d'Ableton, automation) : un `juce::Timer` du processeur (20 Hz, fil des messages) voit le front montant et appelle la même recopie. Un choix manuel de tonique, de gamme ou de touche passe par `lockScale (false)`.
  - `processBlockBypassed` : même trajet, modules et gains neutralisés ⇒ entrée retardée de la latence.
  - `processBlock` ne suppose pas que le tampon reçu a autant de canaux que les bus : il traite `min (canaux du tampon, canaux de sortie)` et ne lit jamais au-delà.
  - `setStateInformation` : valeurs illisibles (texte, NaN) d'un état par ailleurs bien formé ⇒ valeur par défaut du paramètre concerné.
  - Un point `PitchHistory` tous les `fréquence / 100` échantillons.

- [ ] **Step 1 : mettre à jour les tests de l'étape 1** (`tests/ProcessorTests.cpp`) : « latence déclarée » = `lround(0.045 × fréquence)` aux quatre fréquences ; « signal intact » devient « modules éteints : entrée retardée de la latence, bit pour bit » (toutes fréquences, tailles de bloc, dispositions) ; idem blocs variables et mono → stéréo. Ajouter à `TestHelpers.h` : `void setParam (juce::AudioProcessor&, const char* id, float plainValue)` et `float getParam (...)`.
- [ ] **Step 2 : écrire `tests/VoiceTests.cpp`** (`[voice]`, à travers `LaVoixProcessor`, de-esser éteint sauf mention) :
  - **Note fausse ramenée** : voyelle 1,5 s à La3 − 35 cents, Verrou, La mineur, Vitesse 100 %, Humaniser 0 ⇒ fondamentale de la sortie entre 0,4 et 1,3 s = 220 Hz ± 3 cents. Vitesse 50 % ⇒ ± 6 cents entre 0,8 et 1,3 s.
  - **Gamme respectée** : Do♯4 + 20 cents, Verrou, Do majeur ⇒ Ré4 ± 3 cents ; Tonique changée de Do à Ré (Ré majeur contient Do♯) au milieu ⇒ la seconde moitié revient à Do♯4 ± 5 cents.
  - **Quantité 50 %** : La3 − 40 cents ⇒ sortie à −20 ± 4 cents de La3.
  - **Vibrato conservé** : `57,2 + 0,5·sin(2π·5,5·t)`, Humaniser 100 %, Vitesse 90 % ⇒ amplitude du vibrato de la sortie ≥ 85 % de celle de l'entrée, centre = La3 ± 6 cents. Humaniser 0, Vitesse 100 % ⇒ amplitude ≤ 10 %.
  - **Bruit non voisé inchangé** : bruit blanc filtré sous 2 kHz ⇒ sortie = entrée retardée à −80 dB près (autotune allumé).
  - **Latence mesurée = latence déclarée** : `measureDelay` sur ce bruit et sur une voyelle (Quantité 0) = `getLatencySamples()`, aux quatre fréquences.
  - **Écoute** : mélodie de synthèse en La mineur (≥ 12 s, notes de 0,3 s) ⇒ `getKeyEstimate()` sûr, masque de Do majeur, tonique 9, mineur ; puis Do♯4 + 20 cents est ramené à Ré4. Avant d'être sûr : une note à +40 cents d'un demi-ton hors gamme est ramenée à ce demi-ton (chromatique).
  - **Verrou** : `lockScale (true)` après cette mélodie ⇒ `tuneKey` = 9, `tuneScale` = mineure, `tuneLock` = 1 ; sans rien d'entendu ⇒ `tuneKey`/`tuneScale` inchangés. `lockScale (false)` ne touche pas à la tonique. Front montant de `tuneLock` posé directement sur le paramètre ⇒ même recopie après avoir laissé tourner la boucle de messages. Retour en Écoute ⇒ `getKeyEstimate()` redevient « aucune ». `restartListening()` aussi.
  - **De-esser de bout en bout** : signal de la tâche 4, réglages par défaut ⇒ niveau 5–8 kHz pendant la sifflante réduit d'au moins 5 dB ; `readDeEsserReductionDb()` ≥ 5 puis 0 au second appel sans son.
  - **Silence** : 1 s de zéros après une voyelle ⇒ zéros exacts après latence + 50 ms. Sortie sans NaN partout.
  - **Indépendance des blocs** : voyelle + sifflante, tout allumé, gain de sortie −6 dB ⇒ sorties identiques bit pour bit pour les motifs `{1}`, `{64}`, `{7, 1, 512, 0, 33, 4096}`.
  - **Aucune allocation** : `AllocationGuard` autour de `processBlock` (2 s de voix, blocs de 480) ⇒ 0 allocation ; de même pour `processBlockBypassed`.
  - **Bypass de l'hôte** : `processBlockBypassed` ⇒ entrée retardée de la latence, bit pour bit, en mono → stéréo sur les deux canaux.
  - **Review Focus 2** : 100 échantillons NaN, 100 infinis, 100 à 1e30 au milieu d'une voyelle ⇒ sortie finie partout, et de nouveau conforme (note juste à ±5 cents) 0,3 s plus tard ; les vumètres retombent.
  - **Review Focus 3** : gauche = voyelle, droite = −gauche ⇒ sortie = entrée retardée à −80 dB près sur les deux canaux.
  - **Review Focus 4** : `deessOn`, `tuneOn`, `deessListen` inversés et `tuneKey` incrémentée à chaque bloc de 64 pendant 1 s de voyelle à crête 0,25 ⇒ sortie finie, aucun écart > 0,25 entre deux échantillons successifs.
  - **Review Focus 5** : 0,5 s à 44,1 kHz, `prepareToPlay (96000, 512)`, 0,5 s de silence ⇒ latence 4320, sortie de zéros exacts ; `reset()` en plein son ⇒ zéros exacts pour une entrée ensuite nulle.
  - **État** : un état dont `tuneSpeed` vaut « abc » se charge avec `tuneSpeed` = 50 ; le reste est restauré.
  - `PitchHistory` : après 1 s de voyelle, entre 90 et 110 points, notes chantées à ±0,1 de la note vraie.
- [ ] **Step 3 : compiler — attendu : échec** (`SignalPath`, `AllocationGuard`, `lockScale` absents).
- [ ] **Step 4 : écrire `PitchHistory.h`, `AllocationGuard`** (remplace `operator new`/`delete` dans l'exécutable de tests ; compte par fil, seulement entre `AllocationGuard` et sa destruction), **`SignalPath`, puis brancher le processeur.**
- [ ] **Step 5 : `[voice]` et `[processor]` passent ; toute la suite passe (Release). Compiler et lancer aussi la suite en Debug : aucune ligne « JUCE Assertion » ni « Leaked objects ».**
- [ ] **Step 6 : pluginval** : `xvfb-run -a /tmp/claude-0/s/115907286521/scratchpad/pluginval/pluginval --strictness-level 10 --validate-in-process --validate build/LaVoix_artefacts/Release/VST3/LaVoix.vst3` ⇒ `SUCCESS`.
- [ ] **Step 7 : commit** — `Process the voice: de-esser and autotune in the signal path`.

---

### Task 9 : Outil de mesure en ligne de commande

**Files:**
- Create: `tools/Render.cpp`
- Modify: `CMakeLists.txt` (cible `lavoix_render`, liée comme `lavoix_snapshot`, avec `tests` dans ses chemins d'inclusion), `.github/workflows/build.yml` (compilation de l'outil et essai de fumée sous Linux)

**Interfaces:**
- Consumes: `LaVoixProcessor`, `testing::synthVoice`, `testing::synthSibilant`.
- Produces : exécutable `lavoix_render <entrée.wav | demo> <sortie.wav> [id=valeur …] [--spectrogramme fichier.png]`.
  - `demo` : phrase de synthèse de 6 s à 48 kHz — cinq notes de La mineur chantées de 20 à 45 cents à côté, vibrato sur la dernière, trois sifflantes.
  - `id=valeur` : identifiant de paramètre et valeur affichée (ex. `tuneLock=1 tuneKey=9 tuneScale=1 tuneSpeed=100`). Identifiant inconnu ⇒ message et code de sortie 2.
  - Traitement par blocs de 512, retard compensé (la sortie est alignée sur l'entrée, même durée).
  - Affiche sur la sortie standard, une ligne chacune : `fréquence`, `latence` (échantillons et ms), `vitesse` (× temps réel), `crête entrée`, `crête sortie`, `gamme entendue`, `réduction de-esser max`, `écart moyen au demi-ton avant` / `après` (cents, sur les trames voisées), `grains en retard`.
  - `--spectrogramme` : PNG, entrée au-dessus, sortie au-dessous ; axe des fréquences logarithmique de 60 Hz à 16 kHz, 80 dB de dynamique.
  - Fichier illisible ou absent ⇒ message et code de sortie 1.

- [ ] **Step 1 : écrire l'outil** (pas de test unitaire : c'est un instrument de développement ; il est vérifié par l'essai ci-dessous et par l'essai de fumée de la fabrication).
- [ ] **Step 2 : essai** : `build/lavoix_render demo /tmp/…/demo.wav tuneLock=1 tuneKey=9 tuneScale=1 tuneSpeed=100 --spectrogramme /tmp/…/demo.png` ⇒ code 0 ; `écart moyen … après` < 5 cents et < `avant` ; `grains en retard : 0` ; `vitesse` ≥ 10 × ; regarder le spectrogramme : harmoniques nettes, sifflantes atténuées dans la sortie, pas de trait vertical (clic).
- [ ] **Step 3 : essai des erreurs** : fichier absent ⇒ code 1 ; `truc=1` ⇒ code 2.
- [ ] **Step 4 : fabrication** : ajouter `lavoix_render` aux cibles Linux et l'étape « Essai du traitement » (`build/lavoix_render demo demo.wav --spectrogramme spectrogramme.png`, puis `grep -q "grains en retard : 0"`).
- [ ] **Step 5 : commit** — `Add a command-line tool to run and measure the processing`.

---

### Task 10 : La fenêtre montre ce que fait le plugin

**Files:**
- Modify: `src/ui/DeEsserPanel.h/.cpp`, `src/ui/AutotunePanel.h/.cpp`, `src/ui/ScaleKeyboard.h/.cpp`, `src/ui/PitchTrace.h/.cpp`, `src/ui/HeaderBar.cpp`, `src/PluginEditor.cpp`, `src/BuildInfo.h/.cpp`, `tools/Snapshot.cpp`, `tests/EditorTests.cpp`, `CMakeLists.txt` (version 0.2.0), `README.md`, `packaging/INSTALLATION.txt`, `.github/workflows/build.yml` (texte de la publication, `LICENSE` dans les archives)

**Interfaces:**
- Consumes: `SignalPath` (lecture), `LaVoixProcessor::lockScale`, `restartListening`.
- Produces :
  - `DeEsserPanel (LaVoixProcessor&)` ; `float DeEsserPanel::getShownReductionDb() const` ; la barre monte d'un coup et retombe de 36 dB/s ; pleine largeur = 18 dB.
  - `void ScaleKeyboard::setLiveNotes (float sungNote, float targetNote)` ; `int getSungKey() const`, `int getTargetKey() const` (0–11 ou −1). La touche chantée porte un point, la touche visée un contour clair.
  - `void PitchTrace::addPoints (const PitchPoint*, int count)` ; `int getNumPoints() const` ; `void clear()`. 4 s d'historique (400 points) ; deux courbes (chantée : terne ; corrigée : couleur de l'autotune) ; 12 demi-tons de haut, centrés sur la note récente ; lignes horizontales sur les notes de la gamme ; message d'attente tant qu'il n'y a aucun point.
  - Libellé de gamme (`scaleLabel`) : Verrou ⇒ `Gamme : La mineur` ; Écoute sans rien d'entendu ⇒ `Écoute… verrouille avant d'exporter` ; probable ⇒ `Écoute… La mineur ? · verrouille avant d'exporter` ; sûre ⇒ `Écoute… La mineur · verrouille avant d'exporter`.
  - Clavier en Écoute : gamme trouvée si sûre, sinon les douze notes.
  - Clic sur « Verrou » ⇒ `lockScale (true)` ; clic sur « Écoute » alors qu'on y est déjà ⇒ `restartListening()` ; choix de tonique, de gamme ou de touche ⇒ `lockScale (false)`.
  - `const char* buildInfo::version()` (version du projet CMake) ; bandeau : `v0.2 · étape 2 : de-esser et autotune actifs, effets créatifs à venir`.
  - Les notes personnalisées modifiées signalent à l'hôte que le projet a changé (`updateHostDisplay`).
  - Fenêtre marquée opaque.

- [ ] **Step 1 : tests** (`tests/EditorTests.cpp`, `[editor]`) :
  - Après 0,5 s de voyelle + sifflante traitée par le processeur et un tic de la fenêtre : `getShownReductionDb()` > 3 ; sans son, elle retombe à 0 en moins de 1 s de tics.
  - Pendant une voyelle à La3 − 30 cents (Verrou, chromatique) : `getSungKey()` = 9, `getTargetKey()` = 9 ; `PitchTrace::getNumPoints()` > 20 ; hors voix, les deux touches valent −1.
  - Libellés : les quatre états ci-dessus, obtenus en faisant entendre au processeur rien, 3 s de mélodie, puis 15 s de mélodie en La mineur, puis en cliquant « Verrou » (le libellé devient `Gamme : La mineur`, `tuneKey` = 9, `tuneScale` = mineure).
  - Clic sur « Écoute » déjà en Écoute ⇒ l'estimation redevient « aucune ». Choisir la tonique Ré en Écoute, une gamme ayant été entendue ⇒ `tuneKey` = 2 (la tonique choisie n'est pas écrasée) et `tuneLock` = 1.
  - Clavier en Écoute sûre : le masque affiché est celui de la gamme entendue.
  - Le bandeau contient « étape 2 » et ne contient plus « pas encore traité » ; aucun texte mal décodé.
  - Dessin : la fenêtre se dessine dans une image (`createComponentSnapshot`) sans assertion, voix en cours.
- [ ] **Step 2 : attendu : échec de compilation ou tests rouges.**
- [ ] **Step 3 : écrire le code de la fenêtre.**
- [ ] **Step 4 : `[editor]` passe ; toute la suite passe en Release et en Debug (ni « JUCE Assertion » ni « Leaked objects »).**
- [ ] **Step 5 : contrôle visuel** : `lavoix_snapshot` (mode `demo` étendu : fait entendre une voix au processeur avant la capture) ⇒ regarder l'image : barre de réduction, touche chantée et visée, courbes, libellé non tronqué.
- [ ] **Step 6 : notices** : `README.md` et `packaging/INSTALLATION.txt` décrivent l'étape 2 (ce qui marche, comment utiliser Écoute / Verrou, verrouiller avant d'exporter, enregistrer sans s'écouter à travers le plugin : 45 ms de retard), paquets Linux pour compiler, « Audio Units v2 » ; la commande Mac reste identique dans les deux fichiers (`tests/install_command_test.sh` passe).
- [ ] **Step 7 : fabrication** : texte de publication « étape 2 sur 5 » ; `LICENSE` copié dans les deux archives ; pluginval local ⇒ `SUCCESS`.
- [ ] **Step 8 : commit** — `Show the de-esser and the autotune at work in the window`, puis pousser la branche et vérifier que la fabrication GitHub est verte sur les quatre travaux.
