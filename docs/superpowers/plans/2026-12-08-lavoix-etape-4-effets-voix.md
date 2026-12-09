# LaVoix — Étape 4 : effets liés à la voix — Plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Les trois effets qui se servent de l'analyse de la voix deviennent audibles — Formant, Harmonies (trois voix calées dans la gamme), Doubleur (deux copies désaccordées à gauche et à droite) — et le bandeau reçoit le menu des presets avec ses huit premiers presets.

**Architecture:** Le moteur de hauteur (`PitchShifter`) pose déjà la voix grain par grain, un grain par cycle. Il apprend deux choses : lire un grain plus ou moins vite (le timbre monte ou descend, la note ne bouge pas : c'est le Formant), et poser les mêmes grains une deuxième, troisième… sixième fois à un autre rythme, ailleurs dans la stéréo (ce sont les voix en plus : trois harmonies, deux moitiés du doubleur). `VoiceStack` décide, à partir des réglages, du niveau, de la place et de la note de chaque voix en plus ; `SignalPath` branche le tout au bout de l'attente, là où se trouvait l'autotune seul. Les presets sont une table de valeurs appliquée aux réglages de style par le processeur.

**Tech Stack:** inchangée (C++17, JUCE 9.0.6, CMake, Catch2 v3.16.1, pluginval v1.0.4, GitHub Actions).

**Spec:** `docs/superpowers/specs/2026-12-07-lavoix-design.md` (sections 5.1, 5.5 lignes 1 à 3, 5.6, 7) et `docs/superpowers/specs/2026-12-07-lavoix-nettoyage-design.md` (section 6, presets ; section 5.2, réglages en face du son). Le complément `2026-12-08-lavoix-modes-design.md` ne concerne pas cette étape, sauf sa liste d'étapes (sept au lieu de six).

## Global Constraints

- Tout ce qui valait aux étapes 1 à 3 vaut toujours : VST3 + AU, Live 11/12, macOS universel et Windows 64 bits, JUCE 9 sous AGPLv3, libellés en français, texte non ASCII via `theme::utf8`, commentaires de code en anglais, noms de tests en français, `juce::exactlyEqual` plutôt que `==` entre flottants, zéro avertissement de compilation.
- **Aucune allocation mémoire, aucun verrou, aucun accès disque** dans le traitement audio.
- **Latence fixe : 200 ms**, inchangée, quels que soient les réglages et les interrupteurs.
- **Module éteint = signal inchangé.** Harmonies, Doubleur et Formant éteints : la sortie est celle de l'étape 3, bit pour bit (les cinq rendus de référence restent identiques).
- **Aucun paramètre ajouté, retiré ni renommé** : les 63 existent depuis l'étape 1 (`harmOn` … `fmtShift`), identifiants, ordre, plages et valeurs par défaut inchangés.
- **Projets existants** : un état enregistré avant cette étape se recharge avec Harmonies, Doubleur et Formant éteints, quoi qu'il contienne (leurs interrupteurs existaient déjà sans rien faire) ; un plugin neuf les a éteints aussi.
- Chaque effet : pas de valeur aberrante, niveau borné, le silence en entrée donne le silence en sortie une fois la queue passée, réglages en face du son (un réglage changé à un instant de l'entrée agit sur la sortie à cet instant plus la latence, à 50 ms près).
- 44,1 à 192 kHz ; mono → mono, mono → stéréo, stéréo → stéréo ; les autres fréquences ne doivent pas planter. Avec des réglages fixes, le résultat ne dépend pas de la taille des blocs.
- **Presets** : un preset règle les dix effets en entier et le caractère de l'autotune (`tuneOn`, `tuneSpeed`, `tuneHuman`, `tuneAmount`) ; il ne touche jamais la gamme (`tuneKey`, `tuneScale`, `tuneLock`, notes personnalisées), la colonne Nettoyage, les gains. Le choix d'un preset n'est pas automatisable ; son nom est retenu avec le projet.
- Coût : les trois effets allumés ensemble (cinq voix en plus et le formant) coûtent moins que tout le reste du plugin. Mesuré après la relecture finale, au réglage le plus cher (Formant à −12, trois harmonies à l'octave du dessus à 100 %, doubleur, stéréo, voix tenue à 220 Hz) : 0,6 fois le reste à 48 kHz, 0,9 à 96 kHz, 1,2 à 192 kHz ; aux réglages usuels : 0,1 à 0,35. La contrainte tient donc de 44,1 à 96 kHz ; à 192 kHz elle ne tient qu'en dehors de ce réglage extrême. Ces chiffres sont ceux de Linux et de Windows. Sur Mac le reste du plugin coûte trois fois moins (l'analyse y passe par la bibliothèque de calcul d'Apple) : mesuré par la fabrication à 48 kHz sur 5 s de son, 51,7 ms pour le reste, 16 ms de plus pour les effets aux réglages usuels (0,3 fois) et 67,9 ms au réglage le plus cher (1,3 fois) — soit 2,4 % d'un cœur en tout. Le test vérifie donc : moins que le reste aux réglages usuels, moins du double au réglage le plus cher.
- Les tests passent en Release et en Debug, sans « JUCE Assertion » ni « Leaked objects » ; pluginval niveau 10 passe sur les trois systèmes.
- Chaque commit se termine par les deux lignes d'attribution de la session ; aucun nom de modèle dans le dépôt.

## Review Focus

1. **Voix très graves et très aiguës, formant à fond et harmonies à l'octave** (58 à 1100 Hz, formant ×0,5 et ×2, rapports 0,5 et 2 ensemble) : aucun grain en retard, sortie finie, pas de trou. → tests en tâches 2 et 3.
2. **Entrée vraiment stéréo** (deux canaux différents, ou en opposition de phase) : les voix en plus chantent la somme mono ; en opposition de phase elles se taisent et la voix elle-même ressort intacte. → tests en tâches 3 et 4.
3. **Gamme qui change en pleine note** (Écoute qui devient sûre, tonique automatisée) **et gammes à trous** (pentatonique, personnalisée à une seule note) : les harmonies restent sur des notes de la gamme, à moins d'une octave et demie de la voix, sans planter. → tests en tâches 1 et 4.
4. **Automation brutale des nouveaux réglages** (les treize réglages changés à chaque bloc, les trois interrupteurs basculés en pleine note) : sortie finie, aucun saut d'échantillon plus grand que 1,5 fois celui de l'entrée. → test en tâche 4.
5. **`reset()` en pleine note, toutes les voix allumées** (lecture relancée, lignes de retard du doubleur pleines) : rien de l'ancien son ne ressort ; une voyelle seule ressort ensuite comme après un démarrage à froid. → test en tâche 4.

## Décisions de conception (à lire avant toute tâche)

**Formant.** Un grain va du repère d'avant au repère d'après. Avec un rapport de timbre `f` (1 = inchangé, 2 = une octave plus aigu), le même morceau de son est posé `f` fois plus court : l'échantillon de sortie à `x` du point de pose lit l'entrée à `x × f` du repère, avec le fondu calculé sur `x × f`. Rien de plus loin n'est lu : la latence ne change pas. Niveau : chaque grain est multiplié par `√f` (même puissance). Seuls les grains d'une note (`Mark::voiced`) changent de timbre ; consonnes, souffles et silences gardent `f = 1` et ressortent intacts. Pour `f < 1` le grain commence plus tôt en sortie : `f` est relevé, grain par grain, à ce que le temps permet (`f ≥ gauche / place`), où la place est le plus petit de deux nombres : ce qui reste vraiment (`point de pose − échantillon qui sort`) et ce qui reste à coup sûr quel que soit l'instant où l'analyse répond (latence − 24 ms, soit 21 ms : un chiffre fixe, sans quoi le timbre d'une voix grave tremble au rythme des trames d'analyse — mesuré : −24 dB hors harmoniques à 80 Hz sans cette borne, −48 dB avec). Une octave vers le grave n'est donc entière qu'au-dessus de 95 Hz environ (−5 demi-tons : au-dessus de 65 Hz) ; aucun grain n'est jamais en retard. Chaque échantillon d'un grain étiré est lu entre deux échantillons du son avec les deux rangées voisines du noyau, mélangées (après la relecture finale : calculé quatre échantillons à la fois, et le fondu du grain par rotation plutôt que par un cosinus par échantillon — même son, trois fois moins de calcul). Le niveau ne se conserve que si les partiels de la note sont serrés devant les résonances : une octave plus sombre, chaque partiel prend la force de celui d'une octave plus haut (+3 dB) — sur la voyelle de synthèse à 220 Hz cela fait −5 dB au total, et sur une note au-dessus de 800 Hz il peut ne presque rien rester ; c'est la physique d'un timbre déplacé sous des partiels fixes, pas un défaut du moteur, et aucune compensation de volume n'est faite à cette étape. `f` vient de `fmtShift` : `2^(demi-tons / 12)`, de 0,5 à 2.

**Voix en plus.** `PitchShifter::maxExtraVoices = 5` : rangs 0 à 2 pour les harmonies, 3 et 4 pour le doubleur. Chaque voix a son propre point de pose et relit les repères de la voix principale avec son propre rapport de hauteur, entre 0,45 et 2,25. Elle lit la **somme mono** de l'entrée et s'écrit dans un bus stéréo à part (`extra[0]` gauche, `extra[1]` droite) avec ses deux gains, `delaySeconds` plus tard (30 ms au plus). `notesOnly` : la voix ne pose que les grains des notes. Une voix dont les deux gains sont nuls ne coûte rien ; quand elle revient, elle repart du point de pose de la voix principale. Les gains sont pris au moment où le grain est posé : un changement se fond sur un cycle, sans clic. Le formant s'applique à toutes les voix.

**Harmonies.** La note d'une voix se calcule à partir de la **note visée** par l'autotune (le correcteur tourne toujours, autotune allumé ou non ; sans note visée, la note chantée arrondie) : `scales::harmonyNote (visée, intervalle, gamme)` cherche, dans l'ordre de préférence de l'intervalle, le premier écart dont la note est dans la gamme — tierce : 4, 3, 5, 2 demi-tons ; quarte : 5, 6, 4 ; quinte : 7, 6, 8 ; sixte : 9, 8, 10, 7 ; octave : 12 ; les intervalles « ↓ » sont les mêmes en négatif ; aucun dans la gamme : le premier. En chromatique, tout est dans la gamme : les intervalles sont donc fixes (tierce majeure, quarte, quinte, sixte majeure, octave). La gamme est celle que suit l'autotune (verrouillée, ou entendue une fois sûre, sinon chromatique). Rapport de la voix = rapport appliqué à la voix principale × `2^((note d'harmonie − note visée) / 12)` : autotune allumé, les harmonies sont justes ; éteint, elles suivent la voix telle qu'elle est chantée. Les harmonies ne chantent que les notes (`notesOnly`) : les consonnes ne sont pas triplées. Niveau : gain = `(Niveau / 100)^1,5`. Place : voix 1 à gauche, voix 2 à droite, voix 3 au centre, écartées de `Largeur` ; retards 9, 14 et 6 ms. Ajusté après la relecture finale : quand le rapport demandé sort de ce que le moteur chante (0,45 à 2,25 — une octave ou une sixte par-dessus une correction de plus de deux demi-tons, ce qui n'arrive qu'avec une gamme personnalisée de très peu de notes), la voix d'harmonie se rapproche d'une octave (même note, rapport × 2 ou ÷ 2) au lieu de s'arrêter à la borne sur une note hors gamme ; elle ne repart à sa vraie octave que lorsque le rapport demandé est revenu d'un demi-ton à l'intérieur des bornes, pour qu'un vibrato au bord ne la fasse pas sauter.

**Doubleur.** Deux copies de tout le son (`notesOnly = false`) : A à `−Désaccord` cents, 12 ms plus tard, à gauche ; B à `+Désaccord` cents, 19 ms plus tard, à droite ; gain de chacune = `(Quantité / 100)^1,5` ; écartées de `Largeur`. Hors des notes, une copie est le son lui-même, retardé.

**Place dans la stéréo.** `pan` de −1 (gauche) à +1 (droite) ; gains `g × √2 × cos θ` et `g × √2 × sin θ`, `θ = π/4 × (1 + pan)` : au centre les deux valent `g`. En mono, un seul gain `g`, pas de place.

**Fondus.** Interrupteurs des trois effets : 20 ms (comme l'autotune), appliqués aux gains des voix et au décalage du formant (en demi-tons). Niveaux, Largeur, Désaccord, Formant : glissés sur 20 ms.

**Voix principale : sèche ou passée par le moteur.** Comme avant, la sortie du moteur remplace le son sec quand l'autotune est allumé (fondu de 20 ms). Formant allumé, elle le remplace aussi : le fondu « mouillé » est le plus grand des deux. Tant que le formant est éteint, rien ne change à l'étape 3 (le correcteur répond toujours, sa réponse ne s'entend que si l'autotune est allumé). Formant allumé et autotune éteint, la voix principale reçoit un rapport de 1 ; quand l'autotune bascule alors que le formant tient la voix dans le moteur, la correction entre ou sort en 20 ms au lieu d'un fondu entre deux sons. Ajusté pendant la construction (tâche 4) : quand le formant s'allume, autotune éteint, le moteur n'est pas écouté ; ses grains portent encore la correction et ne tombent plus sur les cycles de la voix. Ils sont donc d'abord remis sur leurs repères (`PitchShifter::returnLeadToItsMarks()`), puis on attend que tous les grains posés à l'ancienne soient sortis (`getLeadSamplesPending()` : 45 ms et un cycle au plus, et non « une vingtaine de millisecondes »), puis le son du moteur — à ce moment identique au son sec — prend sa place en 20 ms, et seulement alors le timbre glisse vers son réglage (12 demi-tons en 20 ms). Sans cette remise sur les repères, le fondu croisait deux copies de la voix décalées d'une fraction de cycle : la note semblait bouger de 85 cents pendant 40 ms (test « à aucun moment la note ne bouge », tâche 4). À l'extinction, l'ordre est inverse : le timbre revient à 0 (20 ms au plus), puis le son sec reprend sa place (20 ms). Tant que le moteur n'est pas écouté, son timbre reste à 0. Si l'autotune a été basculé pendant que le formant était allumé, les grains ne sont plus sur leurs repères quand le formant s'éteint : ce dernier fondu croise alors deux copies légèrement décalées, comme le fait depuis l'étape 2 l'extinction de l'autotune.

**Sortie.** `sortie = voix principale + bus des voix en plus`, l'addition n'étant faite que si une voix en plus sonne ou vient de sonner : éteintes, pas un bit ne change.

**Presets.** Les **réglages de style** sont les 47 paramètres des dix effets (interrupteurs compris) et `tuneOn`, `tuneSpeed`, `tuneHuman`, `tuneAmount` : 51 en tout. Un preset est un nom et une liste de valeurs ; ce qu'il ne cite pas prend la valeur par défaut du paramètre. L'appliquer écrit les 51, chacun comme un geste de l'utilisateur. « (modifié) » n'est pas mémorisé : il se calcule — le preset est modifié dès qu'un réglage de style ne vaut plus ce que le preset lui donne (à un millième de sa plage près). Une automation qui déplace un réglage de style le fait donc apparaître aussi : c'est vrai, le son n'est plus celui du preset. Le nom est une propriété de l'état (`preset`) ; un état sans cette propriété, ou avec un nom inconnu, donne « Par défaut ». `stateVersion` passe à 3 ; un état de version inférieure charge `harmOn`, `dblOn` et `fmtOn` à « éteint ».

**Contenu des premiers presets** (ce qui n'est pas cité est à sa valeur par défaut, donc éteint pour les effets) :

| Nom | Autotune (Vitesse / Humaniser / Quantité) | Harmonies | Doubleur (Quantité / Désaccord / Largeur) | Formant |
|---|---|---|---|---|
| Par défaut | 50 / 50 / 100 | — | — | — |
| Naturel | 25 / 85 / 100 | — | — | — |
| Pop moderne | 70 / 35 / 100 | — | 35 / 8 / 100 | — |
| Hard-tune | 100 / 0 / 100 | — | — | — |
| Voix doublée | 50 / 50 / 100 | — | 65 / 12 / 100 | — |
| Chœur large | 60 / 40 / 100 | Tierce ↑ 55, Quinte ↑ 45, Octave ↓ 35, Largeur 100 | 40 / 10 / 100 | — |
| Robot | 100 / 0 / 100 | Octave ↓ 70, voix 2 et 3 à 0, Largeur 0 | — | −2 |
| Voix grave | 50 / 50 / 100 | — | — | −5 |
| Voix d'hélium | 50 / 50 / 100 | — | — | +6 |

**Fenêtre.** Les sept effets pas encore construits sont marqués « bientôt » sur leur tuile, sans interrupteur ; leurs réglages restent visibles, estompés. La notice du bandeau se réduit à « v0.4 · étape 4 sur 7 » pour laisser la place au menu des presets.

**Tempo.** Aucun effet de cette étape n'est calé sur le tempo.

Toutes les constantes ci-dessus sont des points de départ : les tests font foi. Une constante ajustée pendant la construction est notée dans cette section.

## Structure des fichiers

```
src/music/Scales.h/.cpp          (modifié) Interval, harmonyNote
src/dsp/PitchShifter.h/.cpp      (modifié) formant, voix en plus
src/dsp/VoiceStack.h/.cpp        niveaux, places et notes des harmonies et du doubleur
src/dsp/SignalPath.h/.cpp        (modifié) formant, voix en plus, fondus
src/presets/Presets.h/.cpp       la table des presets et les réglages de style
src/PluginProcessor.h/.cpp       (modifié) réglages des trois effets, presets, état v3
src/ui/PresetMenu.h/.cpp         le menu du bandeau
src/ui/HeaderBar.h/.cpp, EffectsRack.cpp, ModuleCatalog.h/.cpp, src/PluginEditor.cpp   (modifiés)
tests/support/Measure.h          (modifié) harmonicCentroidHz, partialLevelDb
tests/FormantTests.cpp, ExtraVoicesTests.cpp, VoiceStackTests.cpp, VoiceEffectsTests.cpp, PresetTests.cpp
tests/ScalesTests.cpp, EditorTests.cpp, ProcessorTests.cpp   (modifiés)
tools/Render.cpp, tools/Snapshot.cpp   (modifiés)
README.md, packaging/INSTALLATION.txt, CMakeLists.txt (version 0.4.0), .github/workflows (texte de la page de téléchargement)
```

Commandes (depuis `/home/user/lavoix`) :

- compiler : `cmake --build build --target lavoix_tests LaVoix_VST3 lavoix_render lavoix_snapshot`
- un groupe : `xvfb-run -a build/tests/lavoix_tests "[étiquette]"`
- tout : `xvfb-run -a ctest --test-dir build --output-on-failure`
- rendus de référence : `bash /tmp/claude-0/s/115907286521/scratchpad/md5check.sh /home/user/lavoix/build popOn=0 breathOn=0 mouthOn=0` (cinq lignes « identique »)

Signal de référence des tests, sauf mention : 48 kHz, mono, voyelle de synthèse (`testing::synthVoice`) à 220 Hz, crête 0,25, 1,5 s ; mesures prises sur la seconde du milieu. « Aligné » = sortie remise en face de l'entrée (retard retiré).

---

### Task 1 : Les notes d'harmonie dans une gamme

**Files:**
- Modify: `src/music/Scales.h`, `src/music/Scales.cpp`, `tests/ScalesTests.cpp`

**Interfaces:**
- Produces :
  ```cpp
  namespace scales
  {
  /** Same order as the choices of the harm1Int, harm2Int and harm3Int parameters. */
  enum class Interval { octaveDown, sixthDown, fifthDown, fourthDown, thirdDown,
                        thirdUp, fourthUp, fifthUp, sixthUp, octaveUp };
  inline constexpr int numIntervals = 10;

  /** The note that sings `interval` with `note` (a MIDI note number) inside the scale. */
  int harmonyNote (int note, Interval interval, Mask mask);
  }
  ```

- [ ] **Step 1 : tests qui échouent** (`tests/ScalesTests.cpp`, étiquette `[scales][harmonie]`)
  - « une tierce au-dessus reste dans la gamme » : Do majeur (`maskFor (0, Type::major, 0)`) : 60 → 64, 62 → 65, 64 → 67, 71 → 74 ; La mineur : 57 → 60, 59 → 62.
  - « quarte, quinte et sixte prennent la note de la gamme la plus proche de l'intervalle » : Do majeur : `fourthUp` 65 → 71 (Fa → Si, +6) ; `fifthUp` 71 → 77 (Si → Fa, +6) ; `sixthUp` 60 → 69, 64 → 72.
  - « les intervalles vers le bas sont les mêmes à l'envers » : Do majeur : `thirdDown` 60 → 57, 64 → 60 ; `fifthDown` 67 → 60 ; `octaveDown` 60 → 48.
  - « en chromatique, les intervalles sont fixes » : `allNotes`, depuis 60 : +12, +9, +7, +5, +4 vers le haut ; −4, −5, −7, −9, −12 vers le bas.
  - « dans une gamme à trous, la note la plus proche de l'intervalle » : La pentatonique mineure (`maskFor (9, Type::minorPentatonic, 0)`) : `thirdUp` 62 → 67 (ni Fa♯ ni Fa : Sol).
  - « une gamme à une seule note ne fait rien planter » : masque `1` (Do seul) : `thirdUp` 60 → 64 ; pour les dix intervalles et les notes 0 à 127, le résultat est à 12 demi-tons au plus de la note.
  - « une note hors de la gamme trouve quand même son harmonie dans la gamme » : Do majeur, `thirdUp` 61 → 65.
- [ ] **Step 2 :** `xvfb-run -a build/tests/lavoix_tests "[harmonie]"` — Expected : ne compile pas (`harmonyNote` inconnu).
- [ ] **Step 3 :** écrire `Interval` et `harmonyNote` selon la section « Harmonies » ci-dessus.
- [ ] **Step 4 :** même commande — Expected : tous passent ; puis `"[scales]"` — Expected : tous passent.
- [ ] **Step 5 : commit** `Find the note that sings an interval inside a scale`.

---

### Task 2 : Le moteur change le timbre sans changer la note

**Files:**
- Modify: `src/dsp/PitchShifter.h`, `src/dsp/PitchShifter.cpp`, `tests/support/Measure.h`, `tests/CMakeLists.txt`
- Create: `tests/FormantTests.cpp`

**Interfaces:**
- Produces :
  ```cpp
  // PitchShifter
  static constexpr float minFormantRatio = 0.5f, maxFormantRatio = 2.0f;

  /** 1: the timbre as sung; 2: an octave brighter; 0.5: an octave darker.
      Taken by each grain as it is laid down. Only sung notes change. */
  void setFormantRatio (float ratio) noexcept;

  // tests/support/Measure.h
  /** Where the energy of the partials of `fundamentalHz` sits between two
      frequencies: their mean frequency, weighted by their power. */
  inline double harmonicCentroidHz (const float* x, int length, double sampleRate,
                                    double fundamentalHz, double lowHz, double highHz);
  ```
- Le grain d'une note posé avec `f = 1` suit exactement le chemin de calcul d'aujourd'hui (copie exacte quand le décalage est entier).

- [ ] **Step 1 : tests qui échouent** (`tests/FormantTests.cpp`, étiquette `[formant]`, banc : analyse + moteur comme dans `tests/PitchShifterTests.cpp`, sans consigne de hauteur sauf mention)
  - « formant à 1 : pas un bit ne change » : sortie avec `setFormantRatio (1.0f)` identique à la sortie sans l'appeler, sur la voyelle puis sur un bruit.
  - « le timbre monte, la note reste » : `f = 2^(5/12)` : `measureFrequency` à 2 cents de 220 Hz ; `harmonicCentroidHz` (200 à 4000 Hz) de la sortie / celui de l'entrée entre `0,88 f` et `1,12 f`.
  - « le timbre descend, la note reste » : `f = 2^(-5/12)` : mêmes bornes.
  - « le niveau reste le même » : pour `f` ∈ { 0,5 ; 0,75 ; 1,5 ; 2 }, `levelDb` de la sortie à 1,5 dB de celui de l'entrée.
  - « la voix au timbre déplacé reste une note propre » : `f = 1,5` et `f = 0,67` : `offHarmonicDb` sous le seuil du test existant « la note déplacée reste une note propre ».
  - « un bruit garde son timbre » : bruit blanc, `f = 2` : sortie alignée identique à l'entrée à −80 dB près (`maxDifferenceDb`).
  - « timbre et note bougent ensemble sans se gêner » : consigne de hauteur 1,5 et `f = 0,8` : note à 2 cents de 330 Hz, centroïde entre `0,88 × 0,8` et `1,12 × 0,8` fois celui de l'entrée.
  - « aucun grain en retard, de la voix la plus grave à la plus aiguë » : voyelles à 58, 80, 110, 220, 440, 880, 1100 Hz × `f` ∈ { 0,5 ; 2 } × consigne ∈ { 0,5 ; 1 ; 2 } : `getLateGrainCount() == 0`, tous les échantillons finis, et le niveau de la sortie à 3 dB de celui de l'entrée (pas de trou).
  - « le formant glissé pendant la note ne fait pas de clic » : `f` passe de 0,5 à 2 en 1 s par pas d'un bloc de 64 : aucun saut d'échantillon plus grand que 1,5 fois le plus grand saut de l'entrée.
- [ ] **Step 2 :** `xvfb-run -a build/tests/lavoix_tests "[formant]"` — Expected : ne compile pas (`setFormantRatio` inconnu).
- [ ] **Step 3 :** `harmonicCentroidHz` dans `Measure.h` (à partir de `spectrumOf`, une raie par partiel) ; `setFormantRatio` et la pose d'un grain étiré dans `PitchShifter::placeNextGrain`, selon la section « Formant ».
- [ ] **Step 4 :** `"[formant]"` puis `"[shifter]"` — Expected : tous passent (les tests existants du moteur ne bougent pas).
- [ ] **Step 5 :** rendus de référence — Expected : cinq « identique ».
- [ ] **Step 6 : commit** `Let the pitch engine move the timbre and leave the note`.

---

### Task 3 : Des voix en plus dans le moteur

**Files:**
- Modify: `src/dsp/PitchShifter.h`, `src/dsp/PitchShifter.cpp`, `tests/CMakeLists.txt`
- Create: `tests/ExtraVoicesTests.cpp`

**Interfaces:**
- Consumes : `setFormantRatio` (tâche 2).
- Produces :
  ```cpp
  // PitchShifter
  static constexpr int maxExtraVoices = 5;
  static constexpr double maxExtraDelaySeconds = 0.030;
  static constexpr float minExtraRatio = 0.45f, maxExtraRatio = 2.25f;

  /** One more voice made of the same grains. */
  struct ExtraVoice
  {
      float left = 0.0f, right = 0.0f; // its gain on each side; both 0: silent, and free
      float delaySeconds = 0.0f;       // how much later than the voice itself it comes out
      bool notesOnly = true;           // false: consonants, breaths and all
  };

  void setExtraVoice (int index, const ExtraVoice&) noexcept;

  // PitchShifter::CycleListener, called right after cycleFound() for the same cycle
  /** `ratios`: one per extra voice, each already set to `leadRatio`. */
  virtual void extraRatiosFor (bool voiced, float midiNote, float leadRatio, float* ratios) noexcept;  // does nothing by default

  /** As before, and `extra`: the extra voices, left then right (nullptr: not wanted). */
  void process (const VoiceView& voice, const float* input, float* shifted, float* dry, float* extra,
                int numChannels) noexcept;
  ```
- La forme à cinq arguments de `process` reste (elle appelle l'autre avec `nullptr`) : `Stage2Chain` et les tests existants ne changent pas.

- [ ] **Step 1 : tests qui échouent** (`tests/ExtraVoicesTests.cpp`, étiquette `[voices]`)
  - « sans voix en plus, le bus est muet et la voix n'a pas changé d'un bit » : `extra` exactement 0 ; `shifted` et `dry` identiques à ceux de la forme à cinq arguments.
  - « une voix en plus chante à son propre rapport » : voix 0 `{ 1, 0, 0, true }`, `extraRatiosFor` donne `2^(4/12)` : `extra[0]` à 2 cents de 277,18 Hz, niveau à 1,5 dB de celui de l'entrée ; `extra[1]` exactement 0 ; `shifted` inchangé.
  - « sans consigne, une voix en plus suit la voix principale » : consigne principale `2^(2/12)`, `extraRatiosFor` non redéfini : `extra[0]` à 2 cents de 246,94 Hz.
  - « elle garde le timbre de la voix » : rapport 1,5 : centroïde de `extra[0]` à 12 % de celui de l'entrée.
  - « le formant vaut pour toutes les voix » : `setFormantRatio (1.4f)` : centroïde de `extra[0]` entre `0,88 × 1,4` et `1,12 × 1,4` fois celui de l'entrée.
  - « une voix de notes se tait sur un bruit » : bruit blanc, `notesOnly = true` : `extra` sous −80 dB de l'entrée.
  - « une voix entière rend le bruit tel quel » : bruit blanc, `notesOnly = false`, gains 1 et 1 : `extra[0]` aligné identique à l'entrée à −60 dB près.
  - « une voix sort plus tard de son retard » : rapport 1, `delaySeconds = 0.012f` : `measureDelay (shifted, extra[0])` = 576 ± 2.
  - « les gains placent la voix » : `{ 0.5f, 0.25f }` : niveau de `extra[1]` 6 ± 0,5 dB sous celui de `extra[0]`.
  - « les voix en plus chantent la somme des deux canaux » : stéréo, gauche = voyelle, droite = son opposé : `extra` sous −80 dB ; droite = gauche : `extra[0]` au niveau de l'entrée à 1,5 dB près.
  - « une voix allumée en pleine note entre sans clic » : gains de 0 à 1 d'un coup à 0,5 s : dans `extra[0]`, aucun saut d'échantillon plus grand que 1,5 fois le plus grand saut de l'entrée ; plein niveau atteint en moins de 30 ms.
  - « cinq voix de la plus grave à la plus aiguë : aucun grain en retard » : `synthPulses` (irrégulière) à 58, 220 et 1100 Hz, rapports 0,45 ; 0,75 ; 1,26 ; 1,5 ; 2,25, retards 0 à 30 ms, `f` ∈ { 0,5 ; 2 } : `getLateGrainCount() == 0`, tout fini.
  - « après reset, les voix en plus repartent de rien » : même sortie (identique) pour le même son avant et après `reset()`.
- [ ] **Step 2 :** `xvfb-run -a build/tests/lavoix_tests "[voices]"` — Expected : ne compile pas.
- [ ] **Step 3 :** écrire les voix en plus selon la section « Voix en plus » : un anneau mono de l'entrée, un bus stéréo de sortie agrandi de `maxExtraDelaySeconds`, un point de pose par voix, la pose d'un grain commune à toutes les voix.
- [ ] **Step 4 :** `"[voices]"`, `"[formant]"`, `"[shifter]"` — Expected : tous passent.
- [ ] **Step 5 :** rendus de référence — Expected : cinq « identique ».
- [ ] **Step 6 : commit** `Let the pitch engine sing the same grains with more voices`.

---

### Task 4 : Formant, Harmonies et Doubleur dans le plugin

**Files:**
- Create: `src/dsp/VoiceStack.h`, `src/dsp/VoiceStack.cpp`, `tests/VoiceStackTests.cpp`, `tests/VoiceEffectsTests.cpp`
- Modify: `src/dsp/SignalPath.h`, `src/dsp/SignalPath.cpp`, `src/PluginProcessor.h`, `src/PluginProcessor.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/ProcessorTests.cpp`, `tests/support/Measure.h`

**Interfaces:**
- Consumes : `scales::harmonyNote` (tâche 1), `setFormantRatio` (tâche 2), `setExtraVoice`, `extraRatiosFor`, `process (…, extra, …)` (tâche 3).
- Produces :
  ```cpp
  /** The harmonies and the doubler: which extra voices sing, how loud, where and on what note. */
  class VoiceStack
  {
  public:
      static constexpr int numHarmonies = 3;

      struct Settings
      {
          bool harmonyOn = false;
          std::array<int, numHarmonies> harmonyInterval { 5, 7, 0 };          // scales::Interval
          std::array<float, numHarmonies> harmonyLevel { 0.6f, 0.4f, 0.0f };  // 0..1
          float harmonyWidth = 0.7f;                                          // 0..1
          bool doublerOn = false;
          float doublerAmount = 0.5f, doublerDetuneCents = 10.0f, doublerWidth = 1.0f;

          bool operator== (const Settings&) const noexcept;
      };

      void prepare (double sampleRate, bool stereo);
      void reset() noexcept;                       // the next settings are taken at once, without a fade
      void setSettings (const Settings&) noexcept;

      /** Once per sample: moves levels and places towards the settings and
          hands them to the shifter. False when every voice is silent. */
      bool advance (PitchShifter&) noexcept;

      /** The pitch ratio of each extra voice for one cycle. `aimedNote`: the
          note the autotune aims at, or the sung note when it aims at none. */
      void ratiosFor (float aimedNote, scales::Mask scale, float leadRatio, float* ratios) const noexcept;
  };

  // SignalPath::Settings
  VoiceStack::Settings voices;
  bool formantOn = false;
  float formantSemitones = 0.0f; // -12..12

  // tests/support/Measure.h
  /** The level of the partial at exactly `hz`, in dB. */
  inline double partialLevelDb (const float* x, int length, double sampleRate, double hz);
  ```
- `LaVoixProcessor` lit `harmOn` … `fmtShift` (pourcentages ramenés à 0..1, choix lus comme leur rang) ; `bypassed` éteint les trois ; `stateVersion = 3`.

- [ ] **Step 1 : tests de `VoiceStack` qui échouent** (`tests/VoiceStackTests.cpp`, étiquette `[stack]`)
  - « tout éteint : aucune voix ne sonne » : `advance` rend `false`, les cinq voix du moteur ont des gains nuls.
  - « les harmonies prennent leur note dans la gamme » : La mineur, note visée 57, intervalles par défaut : rapports `2^(3/12)`, `2^(7/12)`, `2^(-12/12)` (à 1e-4) ; chromatique : `2^(4/12)` pour la première.
  - « les harmonies suivent la correction de la voix » : `leadRatio = 1.02f` : chaque rapport multiplié par 1,02.
  - « le doubleur désaccorde ses deux copies de part et d'autre » : Désaccord 10 : voix 3 à `2^(-10/1200)`, voix 4 à `2^(10/1200)`, fois `leadRatio`.
  - « niveaux et places » : stéréo, Harmonies allumées, Niveau 1 = 100 %, Largeur 100 % : après 30 ms d'`advance`, voix 0 `{ √2, 0 }`, voix 1 (40 %) `{ 0, √2 × 0,4^1,5 }`, voix 2 (0 %) muette ; Largeur 0 : gauche = droite = le gain ; mono : `left` = le gain. Doubleur 50 %, Largeur 100 % : voix 3 à gauche et voix 4 à droite, gain `0,5^1,5 × √2` ; retards 9, 14, 6, 12 et 19 ms ; `notesOnly` vrai pour les harmonies, faux pour le doubleur.
  - « un interrupteur fond ses voix en 20 ms » : allumé au milieu : gain strictement croissant, plein après 20 ms ± 1 ms ; éteint : nul après 20 ms, et `advance` rend `false` ensuite.
  - « après reset, les réglages sont pris tels quels » : `reset()`, `setSettings` allumé, un `advance` : plein gain.
  - « des intervalles hors liste ne cassent rien » : intervalle −3 ou 99 : ramené dans 0..9.
- [ ] **Step 2 :** `"[stack]"` — Expected : ne compile pas. Écrire `VoiceStack`. `"[stack]"` — Expected : tous passent. **Commit** `Decide where and what the harmonies and the doubler sing`.

- [ ] **Step 3 : tests du plugin qui échouent** (`tests/VoiceEffectsTests.cpp`, étiquette `[effets]`, à travers `LaVoixProcessor`, gamme verrouillée en La mineur et les trois nettoyages éteints sauf mention ; « les voix en plus » = sortie avec l'effet − sortie sans)
  - « éteints, les trois effets ne changent pas un bit, quels que soient leurs réglages » : les treize réglages à des valeurs extrêmes, les trois interrupteurs éteints : sortie identique à celle des réglages par défaut.
  - « Harmonies : la tierce et la quinte de la gamme » : La 220 Hz tenu : `partialLevelDb` à 261,63 Hz et à 329,63 Hz à moins de 20 dB du partiel à 220 Hz ; en La majeur (`tuneScale` = Majeure) : 277,18 Hz présent et 261,63 Hz au moins 30 dB plus bas.
  - « Harmonies : justes quand l'autotune corrige, fidèles à la voix quand il est éteint » : voix 40 cents trop bas, Vitesse 100 %, Humaniser 0 : les voix en plus à 5 cents de 261,63 Hz ; autotune éteint : à 8 cents de 40 cents sous 261,63 Hz.
  - « Harmonies : les consonnes ne sont pas triplées » : un « s » (`synthSibilant`) et un bruit : sortie identique à celle sans Harmonies à −70 dB près.
  - « Harmonies : Niveau à 0, la voix se tait » : Niveau 1 et 2 à 0 : sortie identique à celle sans Harmonies.
  - « Harmonies : Largeur écarte les voix » : mono → stéréo, Largeur 100 % : le partiel à 261,63 Hz est au moins 30 dB plus fort à gauche qu'à droite, celui à 329,63 Hz l'inverse ; Largeur 0 : gauche et droite identiques ; mono → mono : les deux partiels présents.
  - « Harmonies : la gamme change en pleine note » : Écoute, mélodie `tuneInAMinor()` : avant que la gamme soit sûre la tierce est fixe, après elle est dans la gamme ; sortie finie, pas de saut plus grand que 1,5 fois celui de l'entrée ; puis `tuneKey` automatisé à chaque bloc sur les douze notes : sortie finie.
  - « Doubleur : une copie plus basse à gauche, une plus haute à droite » : mono → stéréo, Quantité 100 %, Désaccord 10 : les voix en plus à gauche à 2 cents de `220 × 2^(-10/1200)`, à droite à 2 cents de `220 × 2^(10/1200)` ; leur attaque 12 ± 2 ms et 19 ± 2 ms après celle de la voix.
  - « Doubleur : Quantité à 0 n'ajoute rien » : sortie identique à celle du Doubleur éteint.
  - « Doubleur : les consonnes sont doublées aussi » : un « s » : les voix en plus à gauche = le « s » retardé de 12 ms, au gain `0,5^1,5 × √2`, à 1 dB près.
  - « Formant : le timbre bouge, la note reste, autotune éteint » : +7 demi-tons : note à 2 cents de 220 Hz, centroïde entre `0,88 × 1,498` et `1,12 × 1,498` fois celui de l'entrée ; −7 : de même avec 0,667.
  - « Formant à 0 allumé : la voix reste la voix » : sortie alignée à −40 dB de l'entrée.
  - « Formant allumé en pleine note fausse, autotune éteint : à aucun moment la note ne bouge » : voix 40 cents trop bas, interrupteur allumé à 0,5 s puis éteint à 1 s : `trackFrequency` ne s'écarte jamais de plus de 10 cents de la note chantée ; après le fondu d'extinction, la sortie est de nouveau l'entrée, bit pour bit.
  - « Formant allumé, l'autotune qui bascule fait glisser la note au lieu de sauter » : même voix, autotune allumé à 0,5 s, Vitesse 100 % : la note atteint la note juste, sans saut d'échantillon plus grand que 1,5 fois celui de l'entrée.
  - « entrée en opposition de phase : les voix en plus se taisent, la voix ressort intacte » : stéréo gauche = −droite, Harmonies et Doubleur allumés, autotune et formant éteints : sortie alignée identique à l'entrée.
  - « des réglages bousculés ne font pas de clic » : les treize réglages tirés au hasard à chaque bloc de 64, les trois interrupteurs basculés toutes les 100 ms, 3 s : sortie finie, aucun saut plus grand que 1,5 fois celui de l'entrée, `getLateGrainCount() == 0`.
  - « reset en pleine note : rien de l'ancien son ne ressort » : les trois effets allumés, `reset()` à 0,7 s puis silence : sortie exactement nulle ; puis la voyelle seule : même sortie qu'après un démarrage à froid.
  - « après la voix, le silence est un vrai silence » : les trois allumés : 300 ms après la fin de la voix, la sortie est exactement 0.
  - « le résultat ne dépend pas de la taille des blocs » : blocs de 1, 7, 64, 480, 4096, les trois allumés : sorties identiques.
  - « à toutes les fréquences d'échantillonnage » : 44,1, 96 et 192 kHz : tierce à 3 cents, formant +7 : note à 3 cents ; aucun grain en retard.
  - « un réglage agit en face du son » : Harmonies allumées à l'instant 0,5 s de l'entrée : les voix en plus apparaissent entre 0,5 s + latence − 50 ms et 0,5 s + latence + 50 ms.
  - « le retard est le même, effets allumés » : `measureDelay` sur la voix principale = latence annoncée.
  - « aucune allocation de mémoire, les trois effets allumés » : `AllocationGuard`.
  - « les trois effets ensemble coûtent moins que le reste du plugin » (`[cout]`, sous `NDEBUG`) : temps avec les trois allumés < 2 × temps sans. Après la relecture finale, le test s'appelle « les trois effets coûtent moins que le reste du plugin, et moins du double à leur plus cher » et mesure aussi le réglage le plus cher : temps < 3 × temps sans (voir la contrainte de coût, en tête).
  - « bypass de l'hôte : les trois effets se taisent » : sortie = entrée retardée.
  - (`tests/ProcessorTests.cpp`) « un projet d'avant l'étape 4 s'ouvre avec Harmonies, Doubleur et Formant éteints » : état de version 2 avec `harmOn`, `dblOn`, `fmtOn` à 1 : les trois valent 0 après chargement ; un état de version 3 les garde.
- [ ] **Step 4 :** `"[effets]"` — Expected : ne compile pas (réglages inconnus), puis échecs.
- [ ] **Step 5 :** brancher `VoiceStack`, le formant et le bus des voix en plus dans `SignalPath` (sections « Voix principale », « Fondus », « Sortie ») ; lire les paramètres et passer l'état en version 3 dans `LaVoixProcessor`.
- [ ] **Step 6 :** `"[effets]"`, `"[stack]"`, `"[voice]"`, `"[cleaning]"`, `"[processor]"` — Expected : tous passent.
- [ ] **Step 7 :** rendus de référence — Expected : cinq « identique ». Suite complète — Expected : 100 %.
- [ ] **Step 8 : commit** `Make the formant, the harmonies and the doubler heard`, puis pousser (la fabrication publie le plugin avec les trois effets, sans le menu des presets).

---

### Task 5 : Les presets

**Files:**
- Create: `src/presets/Presets.h`, `src/presets/Presets.cpp`, `tests/PresetTests.cpp`
- Modify: `src/PluginProcessor.h`, `src/PluginProcessor.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces :
  ```cpp
  namespace presets
  {
  struct Preset
  {
      const char* name;                                    // UTF-8
      std::vector<std::pair<const char*, float>> values;   // parameter ID → plain value
  };

  /** all()[0] is "Par défaut". */
  const std::vector<Preset>& all();

  /** Every parameter a preset sets: the ten effects in full and the character of the autotune. */
  const std::vector<const char*>& styleParameters();

  /** What `preset` gives the style parameter `id`: its own value, or `defaultValue`. */
  float valueFor (const Preset& preset, const char* id, float defaultValue);
  }

  // LaVoixProcessor (message thread)
  void applyPreset (int index);
  int getPresetIndex() const noexcept;        // 0: "Par défaut"
  bool isPresetModified() const;
  ```

- [ ] **Step 1 : tests qui échouent** (`tests/PresetTests.cpp`, étiquette `[presets]`)
  - « les premiers presets, dans l'ordre » : noms = Par défaut, Naturel, Pop moderne, Hard-tune, Voix doublée, Chœur large, Robot, Voix grave, Voix d'hélium ; tous différents.
  - « un preset ne cite que des réglages de style, avec des valeurs permises » : chaque identifiant cité est dans `styleParameters()` et sa valeur dans la plage du paramètre (un choix : un rang entier existant).
  - « les réglages de style sont les dix effets et le caractère de l'autotune » : 51 identifiants, tous différents ; ni `inGain`, `outGain`, `tuneKey`, `tuneScale`, `tuneLock`, ni aucun réglage de `cleaningModules()`.
  - « appliquer un preset règle le style » : Chœur large : `harmOn` 1, `harm1Int` 5, `harm1Lvl` 55, `harm3Int` 0, `harm3Lvl` 35, `harmWidth` 100, `dblOn` 1, `dblAmount` 40, `tuneSpeed` 60 ; un effet non cité (`satOn`, `rvbMix`) à sa valeur par défaut.
  - « un preset ne touche ni la gamme, ni le nettoyage, ni les gains » : gains à ±7 dB, La mineur verrouillé, notes personnalisées `0x5AD`, `deessAmount` 80, `popAmount` 70, `breathAmount` 20, `mouthSens` 90, interrupteurs du nettoyage et Sensibilité des respirations changés : tous identiques après chacun des presets.
  - « Par défaut remet le style d'origine » : après Chœur large puis Par défaut, les 51 réglages de style valent leur valeur par défaut.
  - « (modifié) dès qu'un réglage de style bouge, et seulement alors » : après Hard-tune : non modifié ; `tuneSpeed` à 90 : modifié ; remis à 100 : non modifié ; `inGain`, `tuneKey`, `deessAmount`, `popAmount` changés : non modifié.
  - « le nom du preset est retenu avec le projet » : état enregistré après Voix grave, rechargé dans un autre processeur : `getPresetIndex()` rend celui de Voix grave, non modifié.
  - « un projet sans preset, ou au nom inconnu, s'ouvre sur Par défaut » : état de version 2 : indice 0 ; `preset="Inconnu"` : indice 0.
  - « choisir un preset prévient l'hôte que le projet a changé » : un `AudioProcessorListener` reçoit `audioProcessorChanged` avec `nonParameterStateChanged`.
  - « chaque preset donne un son fini, et un son à lui » : la phrase `demoPhrase()` : sortie finie, aucun grain en retard ; la sortie de chaque preset sauf Par défaut diffère de celle de Par défaut.
  - « un indice hors liste ne fait rien » : `applyPreset (-1)` et `applyPreset (99)` : rien ne change.
- [ ] **Step 2 :** `"[presets]"` — Expected : ne compile pas.
- [ ] **Step 3 :** écrire la table (tableau « Contenu des premiers presets »), `styleParameters()` (à partir de `effectModules()` et des quatre réglages de l'autotune), `applyPreset`, `isPresetModified`, la propriété `preset` de l'état.
- [ ] **Step 4 :** `"[presets]"`, `"[processor]"`, `"[params]"` — Expected : tous passent.
- [ ] **Step 5 : commit** `Add the first presets`.

---

### Task 6 : La fenêtre : menu des presets, effets « bientôt »

**Files:**
- Create: `src/ui/PresetMenu.h`, `src/ui/PresetMenu.cpp`
- Modify: `src/ui/HeaderBar.h`, `src/ui/HeaderBar.cpp`, `src/ui/ModuleCatalog.h`, `src/ui/ModuleCatalog.cpp`, `src/ui/EffectsRack.cpp`, `src/PluginEditor.cpp`, `CMakeLists.txt`, `tests/EditorTests.cpp`, `tools/Snapshot.cpp`

**Interfaces:**
- Consumes : `presets::all()`, `applyPreset`, `getPresetIndex`, `isPresetModified` (tâche 5).
- Produces :
  ```cpp
  /** The preset shown in the top strip; a click opens the list. Component ID "presetMenu". */
  class PresetMenu final : public juce::Component
  {
  public:
      explicit PresetMenu (LaVoixProcessor&);
      void refresh();                    // follows the plugin
      juce::String getShownText() const; // "Hard-tune" or "Hard-tune (modifié)"
      juce::StringArray getItemTexts() const;
      int getTickedItem() const;
      void choose (int index);           // as a click on that line
  };

  // ModuleDef
  bool ready = true; // false: not built yet, shown as "bientôt"

  // HeaderBar
  explicit HeaderBar (LaVoixProcessor&);
  void refresh();
  ```
- `tools/Snapshot.cpp` : nouvel argument `preset=<rang>` ; l'état « demo » allume Harmonies et Doubleur (plus Delay ni Reverb).

- [ ] **Step 1 : tests qui échouent** (`tests/EditorTests.cpp`, étiquette `[editor]`)
  - « le bandeau montre le preset en cours » : plugin neuf : « Par défaut ».
  - « choisir un preset dans le menu l'applique et l'affiche » : `choose` (Hard-tune) : `tuneSpeed` vaut 100, texte « Hard-tune ».
  - « un réglage de style changé à la main ajoute (modifié) » : bouton Vitesse à 80 puis rafraîchissement : « Hard-tune (modifié) » ; Entrée à +3 dB : inchangé.
  - « le menu liste tous les presets, celui en cours coché » : neuf lignes dans l'ordre de `presets::all()` ; `getTickedItem()` = le preset en cours.
  - « le menu suit un preset venu d'ailleurs » : `applyPreset` appelé sur le processeur, puis un tour de minuterie : le texte a suivi.
  - « les effets pas encore construits sont marqués bientôt » : les tuiles de Saturation, Lo-fi, Modulation, Stutter, Reverse, Delay et Reverb portent « bientôt » et n'ont pas d'interrupteur visible ; celles de Harmonies, Doubleur et Formant ont leur interrupteur et pas la mention.
  - « les réglages des Harmonies sont rangés voix par voix » : ordre des contrôles : Voix 1, Niveau 1, Voix 2, Niveau 2, Voix 3, Niveau 3, Largeur ; aucun ne déborde du panneau à 720 et 1440 px.
  - « rien ne se chevauche dans le bandeau » : nom, notice, code de fabrication, menu, gains, vumètres : rectangles disjoints et dans le bandeau, à 720, 960 et 1440 px.
  - « la notice dit l'étape » : « v0.4 · étape 4 sur 7 ».
- [ ] **Step 2 :** `"[editor]"` — Expected : ne compile pas, puis échecs (y compris les tests existants qui citent l'ancienne notice : les adapter au nouveau texte).
- [ ] **Step 3 :** écrire `PresetMenu` (un bouton dessiné comme les listes de choix, `juce::PopupMenu` au clic), le placer à gauche des gains ; `ModuleDef::ready` et les tuiles « bientôt » ; l'ordre des réglages des Harmonies ; la notice ; `Snapshot`.
- [ ] **Step 4 :** `"[editor]"` — Expected : tous passent. Image : `xvfb-run -a build/lavoix_snapshot /tmp/claude-0/s/115907286521/scratchpad/apercu/etape4.png 0 demo preset=5` et la regarder : menu lisible, tuiles « bientôt » estompées, réglages des Harmonies sur une ligne.
- [ ] **Step 5 : commit** `Show the presets and mark the effects still to come`.

---

### Task 7 : Notice, version et vérifications de fin

**Files:**
- Modify: `CMakeLists.txt` (version 0.4.0), `README.md`, `packaging/INSTALLATION.txt`, `tools/Render.cpp`, `.github/workflows/*.yml` (texte de la page de téléchargement), tests qui citent la version

**Interfaces:**
- `tools/Render.cpp` : nouvel argument `preset=<nom ou rang>`, appliqué avant les `id=valeur`.

- [ ] **Step 1 :** version 0.4.0 ; le test de version existant est mis à jour d'abord et échoue — puis passe.
- [ ] **Step 2 : notice** (`README.md`, `packaging/INSTALLATION.txt`) :
  - tableau des étapes à sept lignes (4 faite ; 5 Modes Live et Scan ; 6 les sept autres effets ; 7 réglage à l'oreille) ;
  - une section par effet, en clair : Harmonies (trois voix, intervalles dans la gamme de l'autotune, fixes tant que la gamme n'est pas sûre ou en chromatique ; verrouiller la gamme pour des harmonies stables ; un Niveau à 0 coupe la voix ; les consonnes ne sont pas reprises), Doubleur, Formant (seules les notes changent de timbre, les consonnes restent) ;
  - les presets : ce qu'ils règlent, ce qu'ils ne touchent pas, « (modifié) », « Par défaut » ;
  - limites connues : harmonies réglées sur des sons de synthèse ; sous 75 Hz environ le formant vers le grave est limité ; en mono le doubleur colore le son ;
  - `bash tests/install_command_test.sh bash` — Expected : toutes les vérifications passent.
- [ ] **Step 3 :** `Render` accepte `preset=` ; `build/lavoix_render demo /tmp/claude-0/s/115907286521/scratchpad/chk/choeur.wav preset="Chœur large"` — Expected : fichier écrit, pas d'erreur.
- [ ] **Step 4 : vérifications de fin**
  - suite complète en Release — Expected : 100 % ;
  - suite complète en Debug (`build-debug`) — Expected : 100 %, sans « JUCE Assertion » ni « Leaked objects » ;
  - `xvfb-run -a /tmp/claude-0/s/115907286521/scratchpad/pluginval/pluginval --strictness-level 10 --validate-in-process --validate build/LaVoix_artefacts/Release/VST3/LaVoix.vst3` — Expected : SUCCESS ;
  - rendus de référence — Expected : cinq « identique ».
- [ ] **Step 5 : commit** `Describe stage 4 and call it version 0.4`, pousser ; la fabrication passe sur les trois systèmes et la page de téléchargement est à jour.
