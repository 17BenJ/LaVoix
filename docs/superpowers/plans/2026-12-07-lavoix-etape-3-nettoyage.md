# LaVoix — Étape 3 : Nettoyage — Plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Le plugin répond 200 ms plus tard qu'il n'entend, ce qui lui laisse voir chaque son avant de le jouer, et s'en sert pour trois nouveaux nettoyages : anti-pop, respirations, bruits de bouche. Livré en deux temps : d'abord le nouveau retard seul (plugin de l'étape 2, 200 ms), puis les trois modules et leur colonne « Nettoyage ».

**Architecture:** L'analyse (`VoiceAnalyzer`) écoute le son dès son arrivée. Le son attend ensuite `foresight` échantillons (≈ 155 ms) : pendant cette attente, trois détecteurs écrivent d'avance, échantillon par échantillon, ce qu'il faudra retirer ; à la sortie de l'attente, trois applicateurs le retirent. Le de-esser et le moteur de hauteur de l'étape 2 suivent, inchangés : ils lisent l'analyse à travers une vue retardée (`VoiceView`) et leurs réglages à travers une ligne du temps (`Timeline`), si bien qu'ils se comportent exactement comme à l'étape 2, `foresight` plus tard.

**Tech Stack:** inchangée (C++17, JUCE 9.0.6, CMake, Catch2 v3.16.1, pluginval v1.0.4, GitHub Actions).

**Spec:** `docs/superpowers/specs/2026-12-07-lavoix-nettoyage-design.md` (sections 5, 7, 8 ; la section 6, presets, appartient aux étapes 4 et 5), complément de `docs/superpowers/specs/2026-12-07-lavoix-design.md`.

## Global Constraints

- Tout ce qui valait aux étapes 1 et 2 vaut toujours : VST3 + AU, Live 11/12, macOS universel et Windows 64 bits, JUCE 9 sous AGPLv3, libellés en français, texte non ASCII via `theme::utf8`, commentaires de code en anglais, noms de tests en français, `juce::exactlyEqual` plutôt que `==` entre flottants.
- **Aucune allocation mémoire, aucun verrou, aucun accès disque** dans le traitement audio.
- **Latence fixe : 200 ms**, soit `llround (fréquence × 200 / 1000)` échantillons (8820 à 44,1 kHz, 9600 à 48 kHz, 19200 à 96 kHz, 38400 à 192 kHz), identique quels que soient les réglages et les interrupteurs, déclarée à l'hôte.
- **Module éteint = signal inchangé.** Les trois nouveaux modules éteints : la sortie est celle de l'étape 2, bit pour bit, retardée de 155 ms de plus. Seule exception voulue : le de-esser sur un bruit de fond seul (tâche 4).
- **63 paramètres automatisables** (64 au plus) : les 60 existants, identifiants et ordre inchangés, puis `popAmount`, `breathAmount`, `mouthSens` ajoutés à la fin.
- Un projet enregistré avant cette étape se recharge avec les trois modules éteints ; un plugin neuf les a allumés.
- 44,1 à 192 kHz ; mono → mono, mono → stéréo, stéréo → stéréo ; les autres fréquences ne doivent pas planter. Les détecteurs travaillent sur la somme mono, le même traitement va aux deux canaux.
- Avec des réglages fixes, le résultat ne dépend pas de la taille des blocs.
- Coût : les trois modules ensemble ajoutent moins de la moitié du coût de l'étape 2 (donc moins que l'autotune seul).
- Les tests passent en Release et en Debug, sans « JUCE Assertion » ni « Leaked objects » ; pluginval niveau 10 passe sur les trois systèmes.
- Aucun enregistrement de l'utilisateur dans le dépôt sans son accord explicite.
- Chaque commit se termine par les deux lignes d'attribution de la session ; aucun nom de modèle dans le dépôt.

## Review Focus

1. **`reset()` au milieu d'un événement** (lecture relancée en pleine respiration, anneaux d'anticipation pleins) : rien de ce qui précède ne doit ressortir ni laisser une baisse fantôme ; après `reset()`, une voyelle seule ressort comme à l'étape 2. → test en tâche 9.
2. **Tailles de bloc** (1, 7, 64, 480, 4096 échantillons) avec les trois modules allumés : mêmes échantillons en sortie. → test en tâche 9.
3. **Fréquences d'échantillonnage** : un pop, un souffle et un clic sont traités de la même façon à 44,1, 96 et 192 kHz (réductions à ±3 dB de celles mesurées à 48 kHz). → un test par module, tâches 6, 7, 8.
4. **Prise très faible ou très forte** : la détection ne dépend pas du niveau ; les mêmes signaux 30 dB plus bas donnent les mêmes réductions à ±1 dB. → un test par module, tâches 6, 7, 8.
5. **Automation brutale des nouveaux réglages** (Quantités et Sensibilité changées à chaque bloc, interrupteurs et Écoute basculés pendant une respiration et un pop) : sortie finie, aucun saut d'échantillon plus grand que celui de l'entrée × 1,5. → test en tâche 9.

## Décisions de conception (à lire avant toute tâche)

**Deux retards.** `timing::engineLatencySamples (rate)` (45 ms, l'ancien `latencySamples` : de-esser + moteur de hauteur, inchangé) et `timing::pluginLatencySamples (rate)` (200 ms). `SignalPath::prepare` en tire : `foresight` = (plugin − moteur) arrondi **vers le bas à un multiple de `analyzer.getFrameInterval()`** (7424 échantillons à 48 kHz, où une trame vaut 128 échantillons ; 6726 à 44,1 kHz, où elle en vaut 118) et `tail` = plugin − moteur − foresight (moins d'une trame, ≤ 2,7 ms), simple retard posé tout au bout de la chaîne pour tomber juste sur 200 ms. Le multiple de trame est ce qui rend la vue retardée exacte (ci-dessous).

**Vue retardée de l'analyse.** Si le même son était arrivé `D` échantillons plus tard (`D` multiple d'une trame), l'analyse aurait produit les mêmes trames et le même signal décimé, décalés de `D`, précédés de silence. `VoiceView (analyzer, D)` rend donc : les mêmes compteurs et les mêmes temps que l'analyse réelle (les deux ont reçu autant d'échantillons), mais des contenus pris `D` plus tôt — trame `k − D / intervalle` (la trame du silence si négatif), échantillon décimé `i − D / décimation` (0 si négatif). Les limites vues restent celles de l'étape 2 (64 trames, 4096 échantillons décimés) ; la mémoire réelle passe à 256 trames et 16384 échantillons. `PitchShifter` et la détection de gamme lisent cette vue : ils voient exactement ce qu'ils voyaient à l'étape 2. L'indice de sifflance et la fréquence des sifflantes, un par échantillon, passent par un simple retard de `D` (initialisé à 0 et 6500 Hz).

**Réglages en face du son.** `Timeline<Value>` garde les changements de réglage avec leur temps d'entrée (1024 au plus ; au-delà, le plus ancien est oublié). À chaque bloc commençant au temps `t0` : les **détecteurs** lisent les réglages courants (ils entendent le son du temps `t0`) ; les **applicateurs**, le de-esser, le correcteur, la gamme et le fondu de l'interrupteur Autotune lisent ceux du temps `t0 − foresight` (étape 2 retardée, à l'identique) ; le **gain de sortie** lit celui du temps `t0 − latence`. Le gain d'entrée reste immédiat. Précision : un bloc.

**Affichages.** Ce qui agit à la sortie de l'attente (applicateurs, de-esser, courbe de l'autotune) sort 45 à 48 ms plus tard : dans la tolérance de 50 ms, rien à retarder — à condition que les modules signalent leur activité au moment où ils **appliquent**, pas où ils décident. Le vumètre d'entrée, lui, serait en avance de 200 ms : ses crêtes passent par `LatePeak`.

**Décider d'avance.** `Ahead` est un anneau d'une valeur par échantillon d'entrée, inscriptible tant que l'échantillon n'a pas quitté l'attente : le détecteur y écrit (en ne gardant que le plus fort) ce qu'il faudra retirer, y compris pour des instants déjà passés ; l'applicateur lit la case de l'échantillon qu'il joue. Forme commune des trois modules : `hear()` une fois par échantillon juste après `analyzer.push()` ; `process()` sur l'échantillon du temps `maintenant − foresight`. Éteint (fondu d'interrupteur terminé) ou sans rien à retirer : `sortie = entrée`, bit pour bit. Interrupteur : fondu de 10 ms sur ce qui est retiré. Écoute : `sortie = entrée − sortie normale`, fondu de 5 ms.

**Anti-pop.** *(ajusté pendant la construction : la règle prévue au départ — part du grave sous 150 Hz dans le total — ne voyait pas un pop posé sur une note grave et se serait déclenchée sur une note grave fredonnée.)* Détection, à pleine cadence : `profond` = somme mono sous 50 Hz (passe-bas d'ordre 8, plat) — aucune voix ne chante là. Énergies lissées sur 8 ms du profond et du tout ; `récent` = le tout, gardé 50 ms quand il retombe (une note qui commence ou s'arrête net laisse un petit choc en bas : à côté de la note, il ne compte pas) ; `habituel` = le profond lissé sur 150 ms, figé pendant une salve (plancher −76 dBFS). Une **salve** commence quand le profond dépasse l'habituel de 6 dB et vaut plus de −20 dB du récent ; elle finit quand il est retombé 20 dB sous son propre sommet, ou au bout de 150 ms (ce qui dure n'est pas un pop : c'est le nouvel habituel). Force = `limite ((sommet / habituel en dB − 6) / 6) × limite ((profond / récent en dB + 20) / 6) × limite ((profond / sommet en dB + 20) / 6)`, écrite dans `Ahead` à l'instant `maintenant − 36 ms` (le temps de réponse des filtres). Application : la force est lue 12 ms en avance et son maximum gardé 12 ms ; l'ouverture la suit en ligne droite (3 ms pour monter, 40 ms pour redescendre, donc exactement nulle ensuite) ; `k` = ouverture × profondeur (Quantité, glissée sur 10 ms) ; deux sections en série `y = x − k·PB1 (x)` (passe-bas d'ordre 1, donc un plateau de `20·log10 (1 − k)` par section) ; profondeur totale = 24 dB × Quantité. Coupure des deux passe-bas : 300 Hz hors note, `min (300, 0,5 × f0)` quand la trame de l'instant joué est voisée — sauf à l'intérieur d'une salve, où une « note » lue sous 150 Hz peut être le pop lui-même et n'est pas crue ; glissée sur 4 ms. Conséquence assumée : sous le pop, le bas d'une note chantée en même temps baisse avec lui ; juste avant et juste après, il est protégé. Limite connue : un pop sans rien sous 60 Hz environ (prise passée par un coupe-bas raide) n'est pas vu.

**Bruits de bouche.** *(ajusté pendant la construction : la réparation prévue au départ — deux passe-haut d'ordre 1 à 1 kHz — abîmait le médium de la voyelle autant qu'elle retirait le clic ; elle est remplacée par une séparation grave / aigu à phase linéaire, qui garde le son 2 ms.)* Détection : `aigu` = somme mono au-dessus de 2 kHz (passe-haut d'ordre 2) ; enveloppe à montée immédiate et descente 0,5 ms ; sa crête est notée par cases d'environ 1/8000 s, 2048 cases gardées. Avec 110 ms de recul : une case `P`, la plus haute de son voisinage (±1 ms), au-dessus de −100 dBFS, dont l'étendue (cases voisines > `P / 4`) ne dépasse pas `4 + 16 × Sensibilité` ms, est un clic si `P / max (crêtes des 15 ms d'avant, crêtes des 15 ms d'après)` — en sautant 2 ms de garde de chaque côté — atteint le seuil `6 − 4 × Sensibilité` (6 près de 0, 4 à 50 %, 2 à 100 %) ; Sensibilité 0 : rien. Comparer aux **crêtes** voisines, pas aux moyennes : les impulsions de la glotte dans l'aigu d'une voyelle se ressemblent toutes, un clic dépasse. Écartés : (a) la voix qui craque — au moins deux autres pointes d'au moins `P / 2` à moins de 60 ms, avant et après confondus ; (b) le début d'un mot ou d'une syllabe — une trame voisée entre 5 et 80 ms après la pointe, plus forte d'au moins 6 dB que la trame la plus faible des 30 à 5 ms d'avant (un silence, ou la voix qui s'arrête un instant : « a-ta ») ; (c) la fin d'un mot — plus de voix dans les 30 ms qui suivent la pointe, et la voix s'est arrêtée depuis moins de `250 − 190 × Sensibilité` ms (155 ms à 50 %, 60 ms à 100 %) : le « t » ou le « k » qui ferme un mot est aussi court et aussi sec qu'un clic. Réparation écrite dans `Ahead` sur l'étendue + 0,5 ms avant et 1 ms après, bords en cosinus de 0,5 ms, profondeur `k = min (0,97, r² / (r² + 1))` avec `r` le rapport (le meilleur gain unique : ce qui reste est au plus près du son sans le clic) ; deux anneaux : hors voix (aucune trame voisée dans les 30 ms qui suivent la pointe) tout le son baisse, `y = x·(1 − k)` ; sous une voix seul l'aigu baisse, `y = x − k·(x − grave (x))`, où `grave` est un passe-bas à phase linéaire (sinus cardinal, fenêtre de Hamming, 1,4 kHz, long de 4 ms + 1 échantillon), calculé seulement pendant un clic. Le module garde donc le son 2 ms (`getDelaySamples()`) : son `foresightSamples` compte jusqu'à la **sortie** de `process()`, et on lui donne chaque échantillon 2 ms plus tôt (Task 9 : l'attente du son fait `foresight − 2 ms`, l'anti-pop placé avant lui est préparé avec `foresight − 2 ms`, les respirations placées après avec `foresight`). Hors clic, la sortie est l'entrée retardée, bit pour bit. Mesuré : −30 dB dans un silence ; sur une voyelle, 15 à 21 dB plus près de la voyelle seule (ce qui reste : la part du clic sous 1,4 kHz et un trou de 3 ms dans l'aigu de la voyelle). Limites connues : un clic à moins de 80 ms avant une note qui démarre, ou dans les 155 ms (à 50 %) qui suivent la fin d'un mot, est pris pour une consonne et reste ; une rafale de trois clics de même force en moins de 60 ms est prise pour une voix qui craque et reste.

**Respirations.** *(tel que construit ; les écarts au premier plan sont au journal d'exécution.)* Par pas de 2 ms. Le module écoute au-dessus de 300 Hz (passe-haut d'ordre 4 : un grondement grave ne compte pas). Niveau d'un pas `L` = énergie moyenne des 30 ms qui l'entourent, en dB ; sifflance moyenne sur la même durée ; voisement = trame de l'analyse au centre du pas (connu 30 ms plus tard). Un pas est **chanté** si l'analyse le dit voisé et si son niveau dépasse `N + 3 dB` (un grondement que l'analyse prend pour une note grave n'est pas du chant) ; un **mot** est du chant qui dure depuis au moins 20 ms. Deux repères appris tout seuls, gardés à travers `reset()`, oubliés par `prepare()` : `S`, niveau du chant (suit les mots : monte en 50 ms, redescend de 1 dB/s pendant le chant seulement) et `N`, bruit de fond (le pas le plus calme des 3 dernières secondes sans chant, par blocs de 0,25 s). Un pas est **candidat** s'il n'est pas chanté, si `S` est connu, si `N + 3 dB < L < S − 6 dB` et si sa sifflance est sous la limite. Une **suite** est une série de candidats (trous ≤ 10 ms tolérés). Un pas d'une suite est **respiration** — décidé 130 ms après avoir été entendu, donc en voyant 100 ms plus loin — si la suite compte au moins `duréeMin` de pas « forts » (énergie propre du pas au-dessus de `N + 3 dB` et à moins de 20 dB du plus fort de la suite), si son pas le plus fort dépasse `N + marge`, et s'il n'est pas protégé : (a) fin de mot : rien pendant `gardeAprès` après le dernier mot, puis la réduction arrive en 40 ms ; (b) avant une note, dans `gardeAvant` : rien dans les 10 dernières ms ; rien si la suite a pris une bosse (un pas 4 dB au-dessus de la moyenne de la suite jusque-là) dans `gardeAvant` avant la note ; rien si le bruit est encore là quand la note commence (énergie des 40 à 16 ms avant la note à moins de 6 dB de la moyenne de la suite) — c'est la consonne de la note ; un souffle qui s'éteint avant la note reste baissé jusqu'à 10 ms d'elle ; (c) presque aussi fort que le chant : le poids descend de 1 à 0 entre `S − 12 dB` et `S − 6 dB`, pour que rien ne bascule d'un coup. Sensibilité 0 → 50 → 100 % : `duréeMin` 100 → 90 → 50 ms, `gardeAvant` 100 → 90 → 40 ms, `gardeAprès` 300 → 200 → 60 ms, marge 12 → 8 → 4 dB, limite de sifflance 0,6 → 0,8 → 0,95. Réduction d'un pas = poids × `min (max (0, L − (S − 100·Quantité^1,5)), L − N, 80 dB)` ; Quantité 0 : rien. Quantité est appliquée à la lecture (elle glisse en 10 ms) ; entre les milieux de deux pas la réduction va en ligne droite : elle est en place dès le premier instant du souffle. Marche/arrêt glisse en 10 ms, Écoute en 5 ms.

**De-esser et bruit de fond.** Dans `VoiceAnalyzer::followSibilance`, un plancher de l'énergie aiguë : énergie aiguë lissée sur 50 ms ; plancher = son minimum, qui remonte de 12 dB/s ; pendant les 100 premières millisecondes après `reset()`, il monte aussi vite que l'énergie (ce qui est là au départ est le fond). L'indice de sifflance est multiplié par `limite ((énergie aiguë en dB − plancher − 6) / 6)` : exactement 1 dès 12 dB au-dessus du plancher, donc rien ne change sur une sifflante normale.

**Réglages non automatisables.** Interrupteurs des trois modules, Sensibilité des respirations, ligne sélectionnée : propriétés de l'état, comme `customNotes` (`popOn`, `breathOn`, `mouthOn`, `breathSens`, `selectedCleaner`), `stateVersion` passe à 2 ; un état sans version 2 charge les trois interrupteurs à « éteint ». Les trois Écoute vivent en mémoire seulement. Allumer un Écoute éteint les trois autres (celui du de-esser par son paramètre).

**Tempo.** Aucun effet n'est calé sur le tempo à cette étape ; la règle de la spec (se caler sur la position du son reçu, pas de celui qui entre) s'appliquera aux étapes 4 et 5.

Toutes les constantes ci-dessus sont des points de départ : les tests font foi. Une constante ajustée pendant la construction est notée dans cette section.

## Structure des fichiers

```
src/dsp/Timing.h                 (modifié) engineLatency*, pluginLatency*
src/dsp/VoiceAnalyzer.h/.cpp     (modifié) mémoire longue, VoiceView, plancher de l'aigu
src/dsp/PitchShifter.h/.cpp      (modifié) lit un VoiceView
src/dsp/Timeline.h               réglages datés (en-tête seul)
src/dsp/LatePeak.h               crêtes retardées pour le vumètre d'entrée (en-tête seul)
src/dsp/Ahead.h                  anneau des décisions prises d'avance (en-tête seul)
src/dsp/AntiPop.h/.cpp
src/dsp/MouthCleaner.h/.cpp
src/dsp/BreathControl.h/.cpp
src/dsp/SignalPath.h/.cpp        (modifié) attente, modules, réglages retardés
src/dsp/LevelMeter.h             (modifié) pushPeak
src/params/ParamIDs.h, ParameterLayout.cpp   (modifiés) 63 paramètres
src/PluginProcessor.h/.cpp       (modifié) latence, réglages locaux, état v2
src/ui/Controls.h/.cpp           (modifié) LocalKnob, LocalSwitch
src/ui/CleaningPanel.h/.cpp      remplace DeEsserPanel.h/.cpp (supprimés)
src/ui/ModuleCatalog.h/.cpp, src/PluginEditor.h/.cpp   (modifiés)
tests/support/Noises.h           pops, souffles, clics de synthèse (en-tête seul)
tests/support/CleanBench.h       fait tourner un module derrière une analyse et une attente (en-tête seul)
tests/support/Stage2Chain.h      la chaîne de l'étape 2 câblée comme avant : la référence (en-tête seul)
tests/TimelineTests.cpp, AntiPopTests.cpp, MouthCleanerTests.cpp, BreathControlTests.cpp, CleaningTests.cpp
tests/*.cpp existants            (modifiés là où ils citent la latence ou le panneau du de-esser)
tools/Render.cpp                 (modifié) réglages locaux
README.md, packaging/INSTALLATION.txt, CMakeLists.txt (version 0.3.0)
```

Commandes (depuis `/home/user/lavoix`) :

- compiler : `cmake --build build --target lavoix_tests LaVoix_VST3 lavoix_render lavoix_snapshot`
- un groupe : `xvfb-run -a build/tests/lavoix_tests "[étiquette]"`
- tout : `xvfb-run -a ctest --test-dir build --output-on-failure`

Signal de référence des tests, sauf mention : 48 kHz, mono, voyelle de synthèse (`testing::synthVoice` / `synthPulses`) à 220 Hz, crête 0,25. « Aligné » = sortie remise en face de l'entrée (retard retiré).

---

### Task 1 : Deux retards et une vue retardée de l'analyse

**Files:**
- Modify: `src/dsp/Timing.h`, `src/dsp/VoiceAnalyzer.h/.cpp`, `src/dsp/PitchShifter.h/.cpp`, `src/dsp/SignalPath.cpp`, `tests/VoiceAnalyzerTests.cpp`, `tests/PitchDetectorTests.cpp`, `tests/PitchShifterTests.cpp`, `tests/VoiceTests.cpp`

**Interfaces:**
- Produces :
  ```cpp
  namespace timing
  {
  inline constexpr double engineLatencySeconds = 0.045;   // renamed from latencySeconds
  inline constexpr double pluginLatencySeconds = 0.200;
  inline int engineLatencySamples (double sampleRate) noexcept;   // renamed from latencySamples
  inline int pluginLatencySamples (double sampleRate) noexcept;   // llround (rate × 200 / 1000)
  }

  /** The analysis as it would be had the same sound arrived `samplesLater`
      later: same counts and times, contents taken that much earlier. */
  class VoiceView
  {
  public:
      VoiceView (const VoiceAnalyzer& analyzer, int samplesLater = 0) noexcept;   // implicit on purpose
      int getFrameInterval() const noexcept;
      std::int64_t getNewestFrameTime() const noexcept;
      std::int64_t getFrameCount() const noexcept;
      VoiceFrame getFrameAt (std::int64_t inputTime) const noexcept;
      int getDecimation() const noexcept;
      std::int64_t getNewestDecimatedIndex() const noexcept;
      int getDecimatedWait() const noexcept;
      float getDecimated (std::int64_t index) const noexcept;
  };
  ```
  `VoiceAnalyzer` : `static constexpr int maxViewFrames = 192` (retard maximal d'une vue, en trames) ; `samplesLater` doit être un multiple de `getFrameInterval()` et ne pas dépasser `maxViewFrames` trames (`jassert`). `PitchShifter::process (const VoiceView& voice, const float* input, float* shifted, float* dry, int numChannels)` : les appels existants `process (analyzer, …)` compilent tels quels.
- À cette tâche le plugin ne change pas : `SignalPath` utilise `engineLatencySamples` et une vue sans retard.

- [ ] **Step 1 : tests** (`[analyzer]`) — « une vue retardée montre ce qu'aurait entendu une analyse nourrie plus tard » : à 44,1, 48 et 96 kHz, `D` = 58 trames ; son : une voix `synthVoice` de 2 s à la fréquence voulue, avec 0,3 s de silence au milieu ; analyse A nourrie de ce son, analyse B nourrie du même son précédé de `D` zéros. Après chaque échantillon : `VoiceView (A, D)` et B donnent le même `getFrameCount()`, `getNewestFrameTime()`, `getNewestDecimatedIndex()` ; tous les 64 échantillons, `getFrameAt (t)` identique champ par champ pour `t` de `maintenant − 12000` à `maintenant + 2000` par pas de 97, et `getDecimated (i)` identique pour `i` de `plus récent − 5000` à `plus récent + 50` par pas de 7 (égalité exacte). « une vue sans retard est l'analyse elle-même » : mêmes comparaisons entre `VoiceView (A)` et A.
  `[timing]` (dans `PitchDetectorTests.cpp`, à la place des quatre `CHECK` existants) : `engineLatencySamples` = 1985, 2160, 4320, 8640 ; `pluginLatencySamples` = 8820, 9600, 19200, 38400.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : renommer** `latencySeconds` / `latencySamples` en `engineLatency…` partout (`src`, `tests`, `tools`) ; ajouter `pluginLatency…`.
- [ ] **Step 4 : `VoiceAnalyzer`** : compter les échantillons reçus ; mémoire de 256 trames et 16384 échantillons décimés ; la trame du silence calculée une fois dans `prepare()` ; `VoiceView` ; les accesseurs de `VoiceAnalyzer` gardent leur comportement (ce sont ceux d'une vue sans retard).
- [ ] **Step 5 : `PitchShifter`** lit un `VoiceView`.
- [ ] **Step 6 : toute la suite passe** (243 cas + les nouveaux), sans autre changement de test que le renommage.
- [ ] **Step 7 : commit** — `Let the analysis be read as if the sound had come later`.

---

### Task 2 : Réglages datés et crêtes retardées

**Files:**
- Create: `src/dsp/Timeline.h`, `src/dsp/LatePeak.h`, `tests/TimelineTests.cpp`
- Modify: `src/dsp/LevelMeter.h`, `tests/LevelMeterTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces :
  ```cpp
  /** What a setting was worth at any recent input time. Value needs operator==. */
  template <typename Value>
  class Timeline
  {
  public:
      static constexpr int capacity = 1024;
      void reset (const Value& value) noexcept;                    // worth `value` at all times
      void set (std::int64_t time, const Value& value) noexcept;   // from `time` on; ignored if equal to the newest
      const Value& at (std::int64_t time) const noexcept;          // before the oldest change kept: the oldest
  };

  /** Keeps the peaks of the input until the same sound comes out. */
  class LatePeak
  {
  public:
      void prepare (double sampleRate, int delaySamples);
      void reset() noexcept;
      /** Takes the peak of the block that starts at input time `time`; returns the highest
          peak of the input that was heard between (time − delay) and (time − delay + numSamples). */
      float push (float blockPeak, std::int64_t time, int numSamples) noexcept;
  };
  ```
  `LevelMeter::pushPeak (float peak) noexcept` : comme `push`, pour une crête déjà mesurée.

- [ ] **Step 1 : tests** (`[timeline]`) :
  - `Timeline<int>` : après `reset (3)`, `at (−5)` et `at (10⁶)` valent 3 ; après `set (100, 4)`, `set (200, 5)` : `at (99)` = 3, `at (100)` = 4, `at (199)` = 4, `at (200)` = 5 ; `set (300, 5)` n'ajoute rien (`at (250)` = 5 et 1022 autres changements tiennent encore) ; 2000 changements d'affilée : `at` du plus ancien temps rend la valeur du plus ancien gardé, sans plantage ; `reset` oublie tout.
  - `LatePeak` à 48 kHz, retard 9600 : une crête 0,8 poussée au temps 4800 (bloc de 480) ressort, et seulement là, pour l'appel dont `[time − 9600, time − 9600 + n)` contient 4800 à 4 ms près ; même résultat avec des blocs de 1, 64 et 4096 ; `reset()` : plus rien ne ressort.
  - `LevelMeter::pushPeak` : `read()` rend la plus forte des crêtes poussées, NaN ignoré.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `Timeline`, `LatePeak` (cases de 1 ms), `pushPeak`.**
- [ ] **Step 4 : `[timeline]` et `[levelmeter]` passent ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add dated settings and late peaks`.

---

### Task 3 : Le plugin répond 200 ms plus tard (première livraison)

**Files:**
- Create: `tests/support/Stage2Chain.h`, `tests/CleaningTests.cpp`
- Modify: `src/dsp/SignalPath.h/.cpp`, `src/PluginProcessor.h/.cpp`, `tests/ProcessorTests.cpp`, `tests/VoiceTests.cpp`, `tests/EditorTests.cpp`, `tests/CMakeLists.txt`, `tools/Render.cpp` (affichage de la latence), `README.md`, `packaging/INSTALLATION.txt`

**Interfaces:**
- Consumes: `VoiceView`, `Timeline`, `LatePeak`, `timing::pluginLatencySamples`.
- Produces : `SignalPath::getLatencySamples()` = `pluginLatencySamples (rate)` ; `int SignalPath::getForesightSamples() const noexcept` ; `bool operator== (const SignalPath::Settings&, const SignalPath::Settings&)` ; `SignalPath::process` inchangé de signature.
  `tests/support/Stage2Chain.h` :
  ```cpp
  namespace testing
  {
  /** The de-esser and the autotune wired as they were at stage 2 (45 ms). */
  struct Stage2Chain final : private PitchShifter::CycleListener
  {
      void prepare (double sampleRate, int numChannels);
      void process (float* const* channels, int numChannels, int numSamples, const SignalPath::Settings&) noexcept;
      int latency = 0;
  };
  }
  ```
  (copie du câblage actuel de `SignalPath::process`, sans les données d'affichage).

- [ ] **Step 1 : tests** (`[cleaning]`, `CleaningTests.cpp`) :
  - « modules de nettoyage absents : l'étape 2, plus tard » — pour `demoPhrase()`, `phraseWithSibilant()` et `tuneInAMinor()`, en mono et en stéréo (droite = 0,5 × gauche), avec quatre jeux de réglages (défauts ; verrou La mineur, Vitesse 100, Humaniser 0 ; Écoute du de-esser ; de-esser et autotune éteints) : `SignalPath` et `Stage2Chain` reçoivent la même entrée par blocs de 480 ; `sortie SignalPath [n + (latence − latence étape 2)]` = `sortie Stage2Chain [n]`, **égalité exacte**, sur toute la durée. Même chose quand les réglages changent en route (au bloc 100 : Quantité du de-esser 50 → 100, Vitesse 50 → 100, verrou posé sur La mineur) : la chaîne de référence reçoit le changement au même bloc.
  - « latence : 200 ms, quoi qu'on allume » — une impulsion ressort à `pluginLatencySamples` exactement, de-esser et autotune éteints, à 44,1, 48, 96 et 192 kHz ; `foresight` multiple de l'intervalle de trame et `0 ≤ latence − 45 ms − foresight < intervalle`.
  - « le gain de sortie agit en face du son » (processeur, blocs de 64) : entrée continue 0,5 ; `outGain` passe de 0 à −12 dB au bloc qui commence au temps `T` = 24000 ; la sortie vaut encore 0,5 (±1 %) jusqu'à `T + latence − 64` et 0,5 × 0,251 (±2 %) à partir de `T + latence + 64 + 20 ms`. « le gain d'entrée aussi » : même mesure avec `inGain`, mêmes instants.
  - « le vumètre d'entrée montre le son qui sort » : silence, puis une salve de 10 ms à 0,8 au temps `T` ; lu après chaque bloc de 64, `getInputMeter().read()` dépasse 0,5 pour la première fois entre `T + latence − 50 ms` et `T + latence + 50 ms`, comme `getOutputMeter().read()`.
  - « la barre du de-esser bouge quand le s sort » : `phraseWithSibilant()` ; lu après chaque bloc de 64, `readDeEsserReductionDb()` dépasse 3 dB pour la première fois entre (début du premier « s » + latence − 60 ms) et (+ latence + 50 ms).
  - `ProcessorTests` / `VoiceTests` : les tests de latence attendent 200 ms (8820 à 44,1 kHz) ; les autres ne changent pas.
- [ ] **Step 2 : attendu : échec** (latence 45 ms, égalité décalée fausse).
- [ ] **Step 3 : `SignalPath`** : attente de `foresight` par canal, sifflance et fréquence des sifflantes retardées d'autant, `VoiceView (analyzer, foresight)` pour le moteur et la gamme, `Timeline<Settings>` lue à `t0 − foresight`, retard `tail` en bout de chaîne. `reset()` vide tout cela.
- [ ] **Step 4 : `LaVoixProcessor`** : `setLatencySamples (signalPath.getLatencySamples())` ; horloge en échantillons depuis `prepareToPlay` / `reset()` ; `Timeline<float>` pour le gain de sortie (lu à `t0 − latence`) ; crêtes d'entrée par `LatePeak`.
- [ ] **Step 5 : `[cleaning]` passe ; toute la suite passe** (adapter seulement les tests qui citent 45 ms).
- [ ] **Step 6 : contrôle local** — `build/lavoix_render demo x.wav …` avec les cinq jeux de réglages des références (`/tmp/claude-0/s/115907286521/scratchpad/ref2/*.wav`, rendues par l'étape 2 avant les travaux) : `md5sum` identiques. Si le dossier a disparu : le régénérer depuis un arbre de travail au commit `d784194`.
  Expected : cinq sommes identiques ; « latence : 9600 échantillons (200.0 ms) ».
- [ ] **Step 7 : notice** — `README.md` et `packaging/INSTALLATION.txt` : 45 millièmes de seconde → 0,2 seconde ; un bouton tourné s'entend 0,2 s plus tard ; enlever LaVoix de la piste (ou geler la piste) pour enregistrer en s'écoutant ; avec « Latence réduite à l'écoute », une automation enregistrée sur une piste armée est mal placée.
- [ ] **Step 8 : pluginval** niveau 10 sur le VST3 local : SUCCESS.
- [ ] **Step 9 : commit et envoi** — `Answer 200 ms late, with every setting facing its sound` ; pousser ; attendre la fabrication verte ; prévenir l'utilisateur que le plugin « retard seul » est à essayer, puis continuer sans attendre sa réponse.

---

### Task 4 : Le de-esser ne réagit plus au bruit de fond seul

**Files:**
- Modify: `src/dsp/VoiceAnalyzer.h/.cpp`, `tests/VoiceAnalyzerTests.cpp`, `tests/DeEsserTests.cpp`

- [ ] **Step 1 : tests** — `[analyzer]` « un bruit de fond seul n'est pas une sifflante » : bruit blanc dès le premier échantillon, 4 s, à −60 dBFS puis à −40 dBFS : `getSibilance()` vaut 0 d'un bout à l'autre ; silence numérique de 0,5 s puis le même bruit : 0 à partir de 4 s après le début du bruit. « une sifflante sur un fond de bruit reste une sifflante » : bruit blanc à −60 dBFS en continu, `phraseWithSibilant()` par-dessus : pendant chaque « s », l'indice atteint 1 ; entre les mots il vaut 0.
  `[deesser]` « bruit de fond seul : aucune réduction » : à travers `VoiceAnalyzer` + `DeEsser`, bruit blanc à −60 dBFS, 4 s, Quantité 100 % : `getReductionDb()` reste à 0.
- [ ] **Step 2 : attendu : échec** (indice > 0 sur le bruit seul).
- [ ] **Step 3 : plancher de l'énergie aiguë** dans `followSibilance` (voir Décisions).
- [ ] **Step 4 : les nouveaux tests passent ; `[analyzer]`, `[deesser]`, `[voice]`, `[cleaning]` passent sans autre changement** (en particulier l'égalité exacte avec `Stage2Chain` et le contrôle local de la tâche 3, étape 6, refait).
- [ ] **Step 5 : commit** — `Stop taking background hiss for a sibilant`.

---

### Task 5 : Bruits de synthèse et banc d'essai des modules

**Files:**
- Create: `tests/support/Noises.h`, `tests/support/CleanBench.h`, `src/dsp/Ahead.h`
- Modify: `tests/SupportTests.cpp`, `tests/TimelineTests.cpp`

**Interfaces:**
- Produces :
  ```cpp
  /** Decisions about samples heard but not yet played: one value per input sample, 0 until written. */
  class Ahead
  {
  public:
      void prepare (int lengthSamples);            // how far back from the newest sample can still be written
      void reset() noexcept;
      void advance() noexcept;                     // once per input sample; the first call makes time 0
      std::int64_t getNow() const noexcept;        // -1 before the first advance()
      void raise (std::int64_t time, float value) noexcept;   // keeps the larger; ignored outside [now − length + 1, now]
      float read (std::int64_t time) const noexcept;          // 0 outside
  };

  namespace testing
  {
  juce::AudioBuffer<float> synthPop (double sampleRate, double seconds, double lowHz, double highHz, float peak, juce::uint32 seed = 1);
  juce::AudioBuffer<float> synthBreath (double sampleRate, double seconds, float peak, juce::uint32 seed = 1);
  juce::AudioBuffer<float> synthClick (double sampleRate, double seconds, double centreHz, float peak, juce::uint32 seed = 1);
  void mixIn (juce::AudioBuffer<float>& whole, const juce::AudioBuffer<float>& part, double atSeconds, double sampleRate);
  int foresightFor (double sampleRate);   // as SignalPath computes it

  /** Runs `module` behind a real analysis and a wait of foresightFor (rate); returns the output
      aligned with `input`. `eachSample (inputTime)` is called before each sample. */
  template <typename Module>
  juce::AudioBuffer<float> runCleaner (Module& module, const juce::AudioBuffer<float>& input, double sampleRate,
                                       const std::function<void (std::int64_t)>& eachSample = nullptr);
  }
  ```
  `synthPop` : bruit limité à `[lowHz, highHz]`, enveloppe en cosinus relevé. `synthBreath` : bruit dont l'essentiel est entre 300 Hz et 3,5 kHz, montée sur 40 % de la durée, descente sur le reste. `synthClick` : bruit d'une octave autour de `centreHz`, fenêtre de Hann. `runCleaner` appelle `module.hear (x, analyzer)` puis `module.process (…)` (avec l'analyse en dernier argument quand le module la demande).

- [ ] **Step 1 : tests** (`[support]`) : un pop 40–120 Hz a au moins 90 % de son énergie sous 200 Hz ; un souffle de 0,4 s : aucune trame voisée, indice de sifflance moyen < 0,3, moins de 10 % d'énergie au-dessus de 4,5 kHz, crête atteinte entre 30 et 50 % de sa durée ; un clic de 2 ms à 3 kHz : 90 % de son énergie entre 1,5 et 6 kHz, nul hors de ses 2 ms ; `mixIn` ajoute sans déborder ; `foresightFor (48000)` = 7424.
  (`[timeline]`) `Ahead` de longueur 100 : `read` = 0 avant toute écriture ; `raise (now − 99, 0,5)` puis `raise (now − 99, 0,2)` : `read` = 0,5 ; écrire à `now − 100` ou à `now + 1` est sans effet ; après 100 `advance()` la case est de nouveau à 0 ; `reset()` remet tout à 0 et le temps à −1.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire les trois en-têtes.**
- [ ] **Step 4 : `[support]` et `[timeline]` passent.**
- [ ] **Step 5 : commit** — `Add synthetic pops, breaths and clicks, and a bench to clean them on`.

---

### Task 6 : Anti-pop

**Files:**
- Create: `src/dsp/AntiPop.h/.cpp`, `tests/AntiPopTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `Ahead`, `VoiceAnalyzer`, `runCleaner`, `synthPop`.
- Produces :
  ```cpp
  class AntiPop
  {
  public:
      static constexpr float maxReductionDb = 24.0f;
      static constexpr int maxChannels = 2;
      struct Settings { bool on = true; float amount = 0.5f; bool listen = false; };

      void prepare (double sampleRate, int numChannels, int foresightSamples);
      void reset() noexcept;
      void setSettings (const Settings&) noexcept;
      /** Once per input sample, right after analyzer.push(). */
      void hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept;
      /** The samples of input time (now − foresight) in; the same out, pops lowered. */
      void process (const float* input, float* output, int numChannels, const VoiceAnalyzer& analyzer) noexcept;
      /** The cut being applied below the pop, in dB (0 or more). */
      float getReductionDb() const noexcept;
  };
  ```

- [ ] **Step 1 : tests** (`[antipop]`) — scène : silence 0,3 s ; pop (`synthPop` 40–120 Hz, 50 ms, crête 0,5) à 0,30 s ; voyelle 220 Hz de 0,33 à 1,0 s :
  - Quantité 100 % : niveau 30–150 Hz entre 0,30 et 0,35 s réduit d'au moins 12 dB ; sur les 10 premières millisecondes du pop, au moins 12 dB aussi (la coupe est en place dès le début). Quantité 50 % : entre 5 et 12 dB. Quantité 0 : sortie alignée = entrée, exactement.
  - La voyelle ne bouge pas : de 0,45 à 0,95 s, `maxDifferenceDb` avec l'entrée ≤ −60 dB ; `getReductionDb()` y vaut 0.
  - Rien à retirer : note tenue de 1 s à 70, 85 et 100 Hz (attaque comprise), voyelle 220 Hz seule, `phraseWithSibilant()` : sortie alignée = entrée à −60 dB près d'un bout à l'autre.
  - Ronflement : sinusoïde 50 Hz à −30 dBFS pendant 3 s, voyelle par-dessus de 1 à 2 s : sortie = entrée à −60 dB près à partir de 0,5 s.
  - Voix grave : pop à l'attaque d'une note de 90 Hz (pop à 0,30 s, note dès 0,31 s) : le pop est réduit d'au moins 8 dB (30–60 Hz, 0,30–0,35 s) et la fondamentale de la note (80–100 Hz, 0,40–0,60 s) ne perd pas plus de 0,5 dB.
  - Niveau : la scène 30 dB plus bas donne les mêmes réductions à ±1 dB. Fréquences : à 44,1, 96 et 192 kHz, la réduction du pop est à ±3 dB de celle mesurée à 48 kHz.
  - Écoute : sortie (écoute) + sortie (normale) = entrée à −80 dB près ; pendant la voyelle, sortie (écoute) ≤ −60 dBFS.
  - Éteint : sortie = entrée, bit pour bit ; allumer puis éteindre au milieu du pop : aucun saut entre deux échantillons plus grand que 1,5 × le plus grand saut de l'entrée.
  - Stéréo : droite = 0,5 × gauche en entrée ⇒ en sortie aussi, à −80 dB près.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `AntiPop`** (voir Décisions).
- [ ] **Step 4 : `[antipop]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add the anti-pop`.

---

### Task 7 : Bruits de bouche

**Files:**
- Create: `src/dsp/MouthCleaner.h/.cpp`, `tests/MouthCleanerTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces :
  ```cpp
  class MouthCleaner
  {
  public:
      static constexpr int maxChannels = 2;
      struct Settings { bool on = true; bool listen = false; };

      void prepare (double sampleRate, int numChannels, int foresightSamples);
      void reset() noexcept;
      void setSettings (const Settings&) noexcept;
      /** 0 to 1; read by hear(). 0: nothing is taken for a click. */
      void setSensitivity (float sensitivity) noexcept;
      void hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept;
      void process (const float* input, float* output, int numChannels) noexcept;
      /** True while a click is being erased. */
      bool isErasing() const noexcept;
  };
  ```

- [ ] **Step 1 : tests** (`[mouth]`) — clics : `synthClick` de 2 ms, crête 0,2, à 3 kHz et à 6 kHz ; fond : bruit blanc à −70 dBFS sur toute la scène :
  - Dans un silence (clics à 0,40 et 0,70 s) : Sensibilité 50 % et 100 % : énergie de la sortie sur les 4 ms autour de chaque clic réduite d'au moins 12 dB ; hors de ±5 ms autour des clics, sortie = entrée exactement. Sensibilité 0 : sortie = entrée exactement partout.
  - Par-dessus une voyelle tenue (220 Hz, 0,2 à 1,2 s ; clics à 0,5 et 0,9 s) : énergie de (sortie − voyelle seule) sur les 4 ms autour de chaque clic réduite d'au moins 12 dB par rapport à celle du clic ; hors de ±5 ms autour des clics, sortie = entrée exactement ; niveau 100–800 Hz de la sortie pendant les clics à ±0,5 dB de l'entrée.
  - Consonne d'attaque : salve de bruit aigu (3–9 kHz) de 15 ms, crête 0,2, suivie de 30 ms du même bruit 10 dB plus bas, puis la voyelle : à Sensibilité 50 %, énergie de la salve à ±1 dB de l'entrée.
  - Rien à retirer, à Sensibilité 50 % puis 100 % : voyelles tenues de 2 s à 100, 220 et 440 Hz (`synthPulses`, irrégularité 3 %), `phraseWithSibilant()`, un souffle (`synthBreath` 0,4 s) : sortie = entrée exactement et `isErasing()` jamais vrai.
  - Clic plus long : 8 ms à 4 kHz dans un silence : réduit d'au moins 12 dB à 50 %. Bruit de 40 ms : intact.
  - Niveau : scène 30 dB plus bas (fond compris) : mêmes réductions à ±1 dB. Fréquences : à 44,1, 96 et 192 kHz, réductions à ±3 dB de celles à 48 kHz.
  - Écoute : sortie (écoute) + sortie (normale) = entrée à −80 dB près.
  - Éteint : sortie = entrée, bit pour bit. Stéréo : droite = 0,5 × gauche ⇒ pareil en sortie à −80 dB près.
  - `isErasing()` est vrai pendant que le clic sort, et seulement là (±5 ms).
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `MouthCleaner`** (voir Décisions).
- [ ] **Step 4 : `[mouth]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add the mouth-noise cleaner`.

---

### Task 8 : Respirations

**Files:**
- Create: `src/dsp/BreathControl.h/.cpp`, `tests/BreathControlTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces :
  ```cpp
  class BreathControl
  {
  public:
      static constexpr float maxReductionDb = 80.0f;
      static constexpr int maxChannels = 2;
      struct Settings { bool on = true; float amount = 0.4f; bool listen = false; };

      void prepare (double sampleRate, int numChannels, int foresightSamples);
      /** Forgets the sound in progress; the levels learnt of the voice and of the room stay. */
      void reset() noexcept;
      void setSettings (const Settings&) noexcept;
      /** 0 to 1; read by hear(). */
      void setSensitivity (float sensitivity) noexcept;
      void hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept;
      void process (const float* input, float* output, int numChannels) noexcept;
      /** The reduction being applied, in dB (0 or more). */
      float getReductionDb() const noexcept;
  };
  ```

- [ ] **Step 1 : tests** (`[breath]`) — scène de base : voyelle 220 Hz (crête 0,25) de 0,2 à 1,0 s ; souffle de 0,45 s à partir de 1,3 s, 20 dB sous la voyelle (en RMS) ; voyelle de 2,0 à 2,8 s ; Sensibilité 50 % sauf mention :
  - Quantité 100 % : niveau du souffle réduit d'au moins 40 dB sur toute sa durée, y compris ses 20 premières millisecondes (mesurées seules). Quantité 0 : sortie = entrée exactement.
  - Plafond : à Quantité 50 %, le souffle à −20 dB est réduit de 10 à 20 dB ; le même souffle à −40 dB sous la voyelle ne bouge pas (≤ 1 dB). Plus la Quantité monte, plus la réduction du souffle à −20 dB est forte (25, 50, 75, 100 % : strictement croissante).
  - Les voyelles ne bougent pas : sortie = entrée exactement pendant les deux voyelles, quelle que soit la Quantité.
  - Bruit de fond : bruit blanc à −60 dBFS sous toute la scène : à 100 %, le souffle descend au niveau du bruit (à ±3 dB), pas plus bas ; dans les silences sans souffle (1,05–1,25 s et 1,8–1,95 s) le niveau de sortie est celui de l'entrée à ±1 dB. Bruit de fond seul pendant 4 s après une voyelle : aucune réduction.
  - Consonne collée avant la note : souffle de 100 ms (même spectre, 15 dB sous la voyelle) finissant où la voyelle commence : ≤ 1 dB de perte. Fin de mot : le même, commençant où la voyelle finit : ≤ 1 dB. Sifflante seule entre deux voyelles (`synthSibilant` 6,5 kHz, 150 ms) : ≤ 1 dB.
  - Souffle puis consonne puis note : souffle de 0,4 s, puis sans silence 80 ms du même bruit 8 dB plus fort, puis la voyelle : à 100 %, le souffle est réduit d'au moins 30 dB et les 80 ms de la consonne perdent au plus 1,5 dB.
  - Souffle qui va droit dans la note : souffle de 0,4 s finissant où la voyelle commence, sans bosse : à 100 %, réduit d'au moins 20 dB jusqu'à 30 ms avant la voyelle ; les 30 premières millisecondes de la voyelle perdent au plus 1 dB.
  - Avant toute note chantée : un souffle seul en début de piste ne bouge pas (rien n'est connu du chant).
  - `reset()` garde les niveaux appris : après la scène de base puis `reset()`, un souffle seul est réduit comme dans la scène.
  - Sensibilité : un souffle bref de 70 ms isolé (0,3 s après et avant les voyelles) ne bouge pas à 0 et à 50 %, est réduit d'au moins 10 dB à 100 % (Quantité 100 %).
  - Niveau : scène 30 dB plus bas : mêmes réductions à ±1 dB. Fréquences : à 44,1, 96 et 192 kHz, réduction du souffle (Quantité 50 %) à ±3 dB de celle à 48 kHz.
  - Écoute : sortie (écoute) + sortie (normale) = entrée à −80 dB près. Éteint : bit pour bit. Stéréo : droite = 0,5 × gauche ⇒ pareil en sortie.
  - `getReductionDb()` : > 20 dB pendant que le souffle sort à 100 %, 0 pendant les voyelles.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : écrire `BreathControl`** (voir Décisions).
- [ ] **Step 4 : `[breath]` passe ; toute la suite passe.**
- [ ] **Step 5 : commit** — `Add the breath control`.

---

### Task 9 : Les trois modules dans le plugin

**Files:**
- Modify: `src/dsp/SignalPath.h/.cpp`, `src/params/ParamIDs.h`, `src/params/ParameterLayout.cpp`, `src/PluginProcessor.h/.cpp`, `tools/Render.cpp`, `tests/CleaningTests.cpp`, `tests/ParameterTests.cpp`, `tests/ProcessorTests.cpp`, `tests/VoiceTests.cpp`

**Interfaces:**
- Consumes: `AntiPop`, `MouthCleaner`, `BreathControl`, `Timeline`.
- Produces :
  ```cpp
  // SignalPath::Settings, added (all off: a SignalPath left alone is stage 2)
  bool popOn = false, popListen = false;       float popAmount = 0.5f;
  bool mouthOn = false, mouthListen = false;   float mouthSensitivity = 0.5f;
  bool breathOn = false, breathListen = false; float breathAmount = 0.4f, breathSensitivity = 0.5f;

  // SignalPath, for the window (any thread)
  float readPopReductionDb() noexcept;      // strongest since the last call
  float readBreathReductionDb() noexcept;
  bool readMouthClick() noexcept;           // a click was being erased since the last call

  // ParamIDs, appended after rvbMix; `all` has 63 entries
  inline constexpr const char* popAmount = "popAmount";       // "Anti-pop Quantité", « Quantité », 50 %
  inline constexpr const char* breathAmount = "breathAmount"; // "Respirations Quantité", « Quantité », 40 %
  inline constexpr const char* mouthSens = "mouthSens";       // "Bouche Sensibilité", « Sensibilité », 50 %

  // LaVoixProcessor
  enum class Cleaner { deEsser = 0, antiPop, breaths, mouth };
  static constexpr int numCleaners = 4;
  bool isCleanerOn (Cleaner) const noexcept;
  void setCleanerOn (Cleaner, bool on);              // the de-esser's goes to its parameter
  bool isCleanerListening (Cleaner) const noexcept;
  void setCleanerListening (Cleaner, bool on);       // switching one on switches the three others off
  float getBreathSensitivity() const noexcept;       // 0 to 100
  void setBreathSensitivity (float percent);
  int getSelectedCleaner() const noexcept;           // 0 to 3
  void setSelectedCleaner (int index) noexcept;
  ```
  Ordre dans la chaîne : attente → `AntiPop` → `MouthCleaner` → `BreathControl` → `DeEsser` → moteur. État : `stateVersion` = 2, propriétés `popOn`, `breathOn`, `mouthOn`, `breathSens`, `selectedCleaner`. `lavoix_render` accepte en plus `popOn=`, `breathOn=`, `mouthOn=` (0/1), `breathSens=` (0–100), `popListen=`, `breathListen=`, `mouthListen=` (0/1), et affiche les réductions maximales des trois modules.
- Le banc `Plugin` de `VoiceTests.cpp` éteint les trois modules à sa construction (les tests de l'étape 2 mesurent l'étape 2) ; les nouveaux tests les allument.

- [ ] **Step 1 : tests** — `[params]` : 63 paramètres, les 60 premiers inchangés (identifiants, ordre, valeurs par défaut), noms d'hôte et libellés des trois nouveaux ; `ParamIDs::all.size() == 63`.
  `[processor]` : plugin neuf : les quatre nettoyages allumés, Sensibilité des respirations 50, aucun Écoute, ligne 0 ; aller-retour d'état (interrupteurs, Sensibilité 73, ligne 2 conservés ; les Écoute reviennent éteints) ; un état de l'étape 2 (version 1, sans les nouvelles propriétés ni les trois paramètres) : les trois modules éteints, les trois paramètres à leur défaut ; `setCleanerListening` : un seul à la fois, celui du de-esser passe par `deessListen` ; `setCleanerOn (deEsser, …)` écrit `deessOn` ; chaque changement d'un réglage local prévient l'hôte (`updateHostDisplay`) ; valeurs hors plage bornées.
  `[cleaning]` (processeur, scène : `demoPhrase()` avec un pop devant la première note, un souffle de 0,4 s dans un silence, deux clics dont un sur une note tenue) :
  - les trois allumés, Quantités 100 %, Sensibilités 50 % : pop réduit ≥ 12 dB (30–150 Hz), souffle réduit ≥ 30 dB, clics réduits ≥ 12 dB ; les notes : écart moyen au demi-ton après correction comme sans les modules (±1 cent) ; `readPopReductionDb()`, `readBreathReductionDb()`, `readMouthClick()` signalent chacun leur événement entre (événement + latence − 60 ms) et (+ latence + 50 ms).
  - les trois éteints : sortie identique, bit pour bit, à celle du même plugin avant cette tâche (égalité avec `Stage2Chain` décalée, comme en tâche 3).
  - latence : une impulsion ressort à `pluginLatencySamples` pour les 8 combinaisons d'interrupteurs.
  - réglages en face du son : `popAmount` passe de 0 à 100 % au temps `T` placé entre deux pops identiques distants de 0,5 s : le premier ressort intact, le second réduit ≥ 12 dB. `breathAmount` de même entre deux souffles.
  - Écoute de chaque module : on n'entend que ce qu'il retire (somme avec la sortie normale = sortie sans ce module, à −60 dB près, de-esser et autotune éteints).
  - Review Focus 1 : `reset()` au milieu du souffle puis une voyelle seule : sortie = celle d'un plugin neuf nourri de la voyelle seule, sauf les niveaux appris (comparaison avec Quantités à 0 : égalité exacte ; avec Quantités 100 % : `maxDifferenceDb` ≤ −60 dB sur la voyelle).
  - Review Focus 2 : blocs de 1, 7, 64, 480, 4096 : sorties identiques, les trois allumés.
  - Review Focus 5 : `popAmount`, `breathAmount`, `mouthSens` tirés au hasard à chaque bloc de 64, les trois interrupteurs et les trois Écoute basculés tous les 5 blocs, sur la scène précédée de 20 ms de fondu : sortie finie, plus grand saut ≤ 1,5 × le plus grand saut de l'entrée.
  - aucune allocation dans `processBlock`, modules allumés (`AllocationGuard`).
  - coût (`[cout]`, vérifié en Release seulement, meilleur de 5 essais sur 10 s de scène) : temps (trois allumés) − temps (trois éteints) < 0,5 × temps (trois éteints) ; le rapport est affiché.
- [ ] **Step 2 : attendu : échec de compilation, puis échecs.**
- [ ] **Step 3 : paramètres** (`ParamIDs`, `ParameterLayout`).
- [ ] **Step 4 : `SignalPath`** : les trois modules, leurs réglages (détecteurs : réglages courants ; applicateurs : réglages retardés), leurs lectures pour la fenêtre.
- [ ] **Step 5 : `LaVoixProcessor`** : réglages locaux, état version 2, remplissage de `SignalPath::Settings`.
- [ ] **Step 6 : `lavoix_render`.**
- [ ] **Step 7 : tout passe ; contrôle local** : les cinq rendus de référence avec `popOn=0 breathOn=0 mouthOn=0` : `md5sum` identiques à `ref2/` ; `lavoix_render demo x.wav` (défauts, modules allumés) : notes corrigées comme avant (écart moyen après à ±0,5 cent de 7,8), 0 grain en retard.
- [ ] **Step 8 : pluginval** niveau 10 : SUCCESS.
- [ ] **Step 9 : commit** — `Put the three cleaners in the plugin`.

---

### Task 10 : La colonne « Nettoyage »

**Files:**
- Create: `src/ui/CleaningPanel.h/.cpp`
- Delete: `src/ui/DeEsserPanel.h/.cpp`
- Modify: `src/ui/Controls.h/.cpp`, `src/ui/ModuleCatalog.h/.cpp`, `src/PluginEditor.h/.cpp`, `CMakeLists.txt`, `tests/EditorTests.cpp`, `tools/Snapshot.cpp` (si besoin)

**Interfaces:**
- Consumes: `LaVoixProcessor::Cleaner` et ses accesseurs, `SignalPath::read…`.
- Produces :
  ```cpp
  /** A knob for a setting kept with the project but hidden from the host. Looks and behaves as Knob. */
  class LocalKnob final : public juce::Component
  {
  public:
      LocalKnob (const juce::String& componentID, const juce::String& label, float defaultPercent, juce::Colour accent,
                 std::function<float()> get, std::function<void (float)> set);
      void refresh();                    // follows the value when it changed elsewhere
      juce::String getValueText() const; // "50 %"
      void setValueFromUser (float percent);
  };

  /** An on/off pill for such a setting. */
  class LocalSwitch final : public juce::Component
  {
  public:
      enum class LabelPlacement { none, right };
      LocalSwitch (const juce::String& componentID, const juce::String& label, juce::Colour accent, LabelPlacement,
                   std::function<bool()> get, std::function<void (bool)> set);
      void refresh();
      bool isOn() const;
      void click();                      // as the user would
  };

  class CleaningPanel final : public juce::Component
  {
  public:
      static constexpr float fullScaleDb = 18.0f;        // a row's bar is full at this much
      static constexpr float fallDbPerSecond = 36.0f;
      explicit CleaningPanel (LaVoixProcessor& owner);
      void tick (float secondsElapsed);                  // reads what the modules report
      void refresh();
      float getShownReductionDb (LaVoixProcessor::Cleaner) const noexcept;   // mouth: 18 while its dot is lit, else 0
      void showReduction (LaVoixProcessor::Cleaner, float reductionDb, float secondsElapsed);
  };
  ```
  Identifiants de composant : `cleaningPanel` ; lignes `cleaner-0` … `cleaner-3` ; interrupteurs `deessOn` (paramètre), `popOn`, `breathOn`, `mouthOn` ; réglages `deessAmount`, `deessSoft`, `popAmount`, `breathAmount`, `breathSens`, `mouthSens` ; Écoute `deessListen` (paramètre), `popListen`, `breathListen`, `mouthListen`. Titres : « NETTOYAGE » ; lignes « De-esser », « Anti-pop », « Respirations », « Bouche ». La colonne garde la place et la largeur de l'ancien panneau.

- [ ] **Step 1 : tests** (`[editor]`) :
  - la colonne montre quatre lignes dans l'ordre, chacune avec son interrupteur ; un clic sur une ligne affiche ses réglages et son Écoute, et rien de plus : de-esser → Quantité, Douceur, Écoute ; anti-pop → Quantité, Écoute ; respirations → Quantité, Sensibilité, Écoute ; bouche → Sensibilité, Écoute. Jamais plus de deux boutons rotatifs visibles.
  - la ligne choisie est retenue (`getSelectedCleaner`), et une fenêtre rouverte la retrouve.
  - les interrupteurs des lignes suivent et commandent `isCleanerOn` ; une ligne éteinte a ses réglages estompés (`theme::offAlpha`).
  - Sensibilité des respirations : le bouton écrit `setBreathSensitivity`, suit une valeur changée ailleurs, affiche « 73 % » au survol, double-clic → 50.
  - Écoute : en allumer un éteint les autres, y compris celui du de-esser ; changer de ligne laisse l'Écoute tel quel.
  - barres : `showReduction` monte d'un coup et retombe de 36 dB par seconde, pour chacune des trois barres ; le point de la bouche s'allume sur un clic et s'éteint 150 ms après.
  - en lecture (les trois tests existants de la barre du de-esser, adaptés à sa ligne) : la barre du de-esser monte avec les sifflantes ; de-esser éteint, elle reste vide ; plus : la barre des respirations monte pendant un souffle (scène de la tâche 8 jouée dans le plugin), celle de l'anti-pop pendant un pop, le point de la bouche sur un clic.
  - les tests existants de la fenêtre (taille, redimensionnement, 60 → 63 réglages présents dans l'hôte, libellés) passent, adaptés là où ils nommaient `deEsserPanel`.
- [ ] **Step 2 : attendu : échec de compilation.**
- [ ] **Step 3 : `LocalKnob`, `LocalSwitch`** (le dessin est partagé avec `Knob` et `PillButton`).
- [ ] **Step 4 : `CleaningPanel`**, branchement dans `LaVoixEditor`, suppression de `DeEsserPanel`.
- [ ] **Step 5 : `[editor]` passe ; toute la suite passe ; `lavoix_snapshot`** produit l'aperçu : le regarder (quatre lignes lisibles, rien ne déborde, aux largeurs 720, 960 et 1440).
- [ ] **Step 6 : commit** — `Show the cleaning column`.

---

### Task 11 : Notice, version et vérifications de fin

**Files:**
- Modify: `README.md`, `packaging/INSTALLATION.txt`, `CMakeLists.txt` (`VERSION 0.3.0`), `tests/install_command_test.sh` (si la notice change les commandes : non attendu)

- [ ] **Step 1 : notice** (les deux fichiers, même contenu) : la colonne Nettoyage et ses quatre modules, un paragraphe chacun, en clair ; pour chaque bouton, ce qu'on entend en le tournant ; Écoute (jamais enregistré, un à la fois) ; ce qui s'automatise (une Quantité ou une Sensibilité par module ; à 0 le module ne fait rien) et ce qui ne s'automatise pas (interrupteurs, Sensibilité des respirations) ; les trois modules éteints dans un ancien projet ; la limite des passages chuchotés (baisser Quantité à 0) ; rappel du retard de 0,2 s.
- [ ] **Step 2 : version 0.3.0** ; `bash tests/install_command_test.sh bash` : 19/19.
- [ ] **Step 3 : suite Release** : tout passe. **Suite Debug** (`cmake --build build-debug --target lavoix_tests && xvfb-run -a build-debug/tests/lavoix_tests`, en arrière-plan) : tout passe, aucune « JUCE Assertion », aucun « Leaked ».
- [ ] **Step 4 : pluginval** niveau 10 : SUCCESS. **Contrôle local** des cinq rendus de référence (modules éteints) : identiques.
- [ ] **Step 5 : commit et envoi** — `Tell how to clean a voice with LaVoix` ; pousser ; fabrication verte sur Linux, macOS (pluginval + auval) et Windows ; publication mise à jour.
