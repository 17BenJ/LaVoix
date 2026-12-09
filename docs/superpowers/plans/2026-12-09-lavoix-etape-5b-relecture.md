# LaVoix — Étape 5b : le Scan nettoie, les marques se cliquent — Plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** En mode Scan, dans un passage scanné **et reconnu**, les trois nettoyeurs appliquent ce qui a été mémorisé, corrigé par les réglages du moment et par les choix faits à la main ; un clic sur une marque de la bande garde ou retire le bruit. Partout ailleurs, le plugin travaille comme en Live.

**Architecture:** Quand une cellule de 10 ms est reconnue (0,1 s après son entrée, alors que son son attend encore dans le plugin), le moteur de scan **donne des ordres aux nettoyeurs** pour cette cellule (`CleanerOrders`) : l'étendue est « prise » par le scan, et les nettoyeurs y appliquent ce qu'on leur dit au lieu de ce qu'ils ont trouvé eux-mêmes. Ils continuent d'écouter comme en Live : là où le scan se tait, ils reprennent la main sans à-coup. Les choix à la main vivent dans le `Scan` immuable (un clic publie un scan de plus) et s'enregistrent à côté de son texte, dont le format ne change pas. En mode Scan, le processeur découpe les blocs en tranches de 5 ms au plus pour que les ordres arrivent à temps quelle que soit la taille des blocs.

**Tech Stack:** inchangée (C++17, JUCE 9.0.6, CMake, Catch2 v3.16.1, pluginval v1.0.4, GitHub Actions).

**Spec:** `docs/superpowers/specs/2026-12-08-lavoix-modes-design.md` — sections 5.4, 5.5 (clic, geste « automatique », signe distinctif, bulle), 5.6, 5.2 (les choix survivent à un re-scan ; Effacer les oublie), 5.7 (les choix sont enregistrés), 7 et 8 (« puis… »). L'essai de la première livraison dans Ableton n'a pas encore eu lieu : l'utilisateur a demandé de continuer. Tout ce que cet essai pourrait contredire est donc construit pour **retomber sur le Live** (voir « Ce que l'essai peut encore changer »).

## Global Constraints

- Tout ce qui valait aux étapes 1 à 5a vaut toujours : VST3 + AU, Live 11/12, macOS universel et Windows 64 bits, JUCE 9 sous AGPLv3, libellés en français, texte non ASCII via `theme::utf8`, commentaires de code en anglais, noms de tests en français, `juce::exactlyEqual` dans le code et `Approx` dans les tests, construction sans avertissement.
- **En Live, le son ne change pas**, bit pour bit : les cinq rendus de référence et les dix-huit rendus « nettoyeurs allumés » du bac à sable restent identiques. **En Scan sans scan, ou sur un son non reconnu**, la sortie est celle du Live, bit pour bit.
- **Sûr** : un ordre n'est donné que pour une cellule au verdict `recognised` (prise reconnue **à sa place**) ; une prise trouvée décalée est traitée comme en Live. Pendant un scan (armé et en capture), le son est celui du Live.
- **Temps réel** : ni allocation, ni verrou, ni accès disque dans le traitement audio, y compris au bloc où un choix change.
- **Latence : 0,2 s**, inchangée dans tous les cas.
- **Aucun paramètre ajouté, retiré ni renommé** : toujours 63. `stateVersion` reste à 3 et **le numéro de format du scan reste 1** : un projet enregistré en 0.5.0 s'ouvre avec son scan, et un projet de cette version s'ouvre en 0.5.0 (le scan est lu, les choix ignorés).
- **Coût** : rejouer un scan coûte moins de 15 % de plus que le Live.
- **Les choix faits à la main ne disparaissent jamais sans prévenir** : seulement par Effacer (confirmé), « Tout auto » (confirmé), ou un re-scan qui ne retrouve pas le bruit.
- **Jamais enregistré** : l'état armé, le son de la prise, le bilan d'export.
- 44,1 à 192 kHz ; mono et stéréo ; le son rendu ne dépend pas de la taille des blocs.
- Les tests passent en Release et en Debug, sans « JUCE Assertion » ni « Leaked objects » ; pluginval niveau 10 passe sur les trois systèmes ; **la fabrication GitHub est regardée après chaque envoi**.
- Chaque commit se termine par les deux lignes d'attribution de la session ; aucun nom de modèle dans le dépôt ; rien de la voix de l'utilisateur dans le dépôt.

## Review Focus

1. **Une prise décalée de moins d'un millième de seconde** (dix échantillons : la reconnaissance ne le voit pas) : les ordres tombent quelques échantillons à côté. Attendu : aucun saut dans le son, une respiration baissée comme prévu à 1 dB près, un clic au pire mal effacé — jamais pire que l'entrée. → test en tâche 5.
2. **Un hôte qui boucle au milieu d'un bloc**, sans le couper au point de bouclage : les cellules d'après le saut ne collent plus. Attendu : traitement Live pendant une seconde environ, sans clic ni plantage, puis de nouveau « reconnue ». → test en tâche 5.
3. **Des clics en rafale sur les marques pendant la lecture**, pendant qu'un passage est digéré : rien ne plante, aucune allocation dans l'audio, la reconnaissance n'est pas interrompue, le dernier choix l'emporte. → test en tâche 6.
4. **Des choix illisibles ou orphelins dans le projet** (texte abîmé, choix sans scan, choix dont la marque n'existe plus) : ignorés, le scan et les autres réglages sont lus normalement. → tests en tâches 3 et 6.
5. **Une automation qui bouge au milieu d'un bruit reconnu** (Sensibilité à 0 pile sur un clic, Quantité qui saute au milieu d'une respiration, interrupteur coupé) : elle agit en face du son, sans saut. → test en tâche 5.

## Décisions de conception (à lire avant toute tâche)

**Les marges de temps.** Le verdict d'une cellule tombe quand sa neuvième suivante est complète : 100 ms après son premier échantillon. Les nettoyeurs travaillent le son 155 ms environ après son entrée (153 pour l'anti-pop, qui lit 12 ms en avance : 141 ms). Il reste donc 40 ms pour donner les ordres ; le processeur les donne par tranches de 5 ms au plus. Rien d'autre n'est mesuré en temps : les ordres sont écrits « au temps d'entrée de l'échantillon qu'ils concernent », comme les trouvailles (`CleanerFindings`).

**Les ordres** (`src/dsp/Orders.h`, traitement audio, temps d'entrée) :

```cpp
class CleanerOrders
{
public:
    virtual ~CleanerOrders() = default;
    /** From `first` to `last`, the cleaners do what they are told and nothing they found themselves. */
    virtual void claim (std::int64_t first, std::int64_t last) noexcept = 0;
    /** The pop going by at `time` is this strong (0 to 1). `inFull`: all of it goes, whatever Quantité says. */
    virtual void pop (std::int64_t time, float strength, bool inFull) noexcept = 0;
    /** A mouth noise to erase, as CleanerFindings::mouthSpike tells of one. */
    virtual void click (std::int64_t firstSample, std::int64_t lastSample, float amount, bool underVoice) noexcept = 0;
    /** How much of a breath the sample at `time` is (0 to 1), its level next to the singing's (dB, negative:
        quieter) and above the room's. `inFull`: down to the room, whatever Quantité says. */
    virtual void breath (std::int64_t time, float weight, float underVoiceDb, float aboveRoomDb, bool inFull) noexcept = 0;
    /** Where this voice hisses, for an analysis that has not learnt it yet. */
    virtual void voiceHisses (float sibilantHz) noexcept = 0;
};
```

Un ordre pour un échantillon pas encore entendu, ou sorti de l'attente, est ignoré (c'est la règle de `Ahead`). Chaque nettoyeur garde, à côté de ce qu'il trouve, ce qu'on lui a ordonné, dans des `Ahead` de même longueur :

- *Anti-pop* — `claim (first, last)`, `orderPop (time, strength, inFull)`. `process()` lit la force à `played + lead` : dans une étendue prise, la force ordonnée ; sinon la sienne. Son ouverture, sa tenue et ses pentes font le reste, comme en Live. `follow()` lit « un pop passe » à la même source. `inFull` : la profondeur visée devient celle de Quantité 100 % tant que le pop passe — sauf si Quantité est à 0.
- *Bouche* — `claim`, `orderClick (first, last, amount, underVoice)` : écrit le plateau et les bords arrondis exactement comme `erase()` (qui passe par la même fonction, en échantillons). `process()` : `scanMix` glisse vers 1 dans une étendue prise et vers 0 ailleurs, en 1 ms ; chaque quantité lue vaut `la sienne + scanMix × (l'ordonnée − la sienne)`.
- *Respirations* — `claim`, `orderBreath (time, weight, underVoiceDb, aboveRoomDb, inFull)`. `process()` : `scanMix` glisse en 10 ms ; la réduction vaut `celle des nœuds du juge + scanMix × (l'ordonnée − celle-ci)`, en dB, où l'ordonnée est `BreathJudge::reductionDb ({poids, sous le chant, au-dessus de la pièce}, plafond)` calculée à chaque échantillon, avec pour plafond celui de Quantité — ou celui de Quantité 100 % si `inFull` et que Quantité n'est pas à 0.
- Quand `scanMix` vaut 0, **le calcul d'aujourd'hui est fait tel quel** (pas de `x + 0 × …`) : c'est ce qui garde le Live bit pour bit.
- *Sifflantes* — `VoiceAnalyzer::suggestSibilantFrequencyHz (float)` : prise seulement si l'analyse n'a encore rien appris de cette voix (elle est sur sa valeur de départ) ; elle continue ensuite d'apprendre. Le « bruit de fond » dont parle la conception n'a pas d'équivalent dans le scan pour le de-esser (le scan garde le niveau de la pièce au-dessus de 300 Hz, pas celui de la bande des sifflantes) : il n'est pas semé.

`SignalPath::getOrders()` rend un `CleanerOrders&` qui transmet aux trois nettoyeurs et à l'analyse. Les ordres ne changent rien tant que personne n'en donne.

**La fin d'une lecture.** Aujourd'hui les neuf dernières cellules avant un saut ou un arrêt ne reçoivent jamais de verdict. `Recognizer::finish (Judged* into)` les juge avec les suivantes qu'elles ont eues : reconnue si elle s'accorde et qu'aucun désaccord ne se trouve dans la seconde d'avant ni après elle dans la lecture. Le moteur l'appelle chaque fois qu'une lecture finit (saut, arrêt, position perdue), avant `reset()` ou `forget()` ; ces verdicts vont à la fenêtre et au bilan d'export comme les autres.

**Les bords d'une lecture.** Une lecture ne commence ni ne finit sur une cellule entière. Le bout de cellule d'avant la première cellule entière prend le verdict de celle-ci ; le bout d'après la dernière prend le verdict de la dernière. Sans cela une boucle ferait 10 ms de Live à chaque tour, de chaque côté du saut. Ces bouts ne sont donnés qu'à l'intérieur du passage de la cellule voisine.

**Rejouer** (`src/scan/Replay.h/.cpp`) : une fonction sans état,

```cpp
struct Sensitivities { float mouth = 0.0f, breath = 0.0f; }; // 0 to 1, as they were when the sound came in
void replay (const Scan&, std::int64_t first, std::int64_t last, std::int64_t offset,
             const Sensitivities& then, CleanerOrders& orders) noexcept;
```

qui dit aux nettoyeurs tout ce que le scan sait des échantillons `first` à `last` du morceau (temps d'entrée = position + `offset`), limités au passage qui contient `last` :

- `claim` sur l'étendue ;
- **pops** : pour chaque échantillon d'un pop, sa force, en ligne droite entre deux forces mémorisées (une par milliseconde), rien avant la première ni après la dernière ; gardé à la main : aucun ordre ; retiré à la main : `inFull` ;
- **clics** : chaque clic dont le premier échantillon est dans l'étendue, en entier (il déborde au plus de quelques millisecondes sur la cellule suivante, qui s'accordait déjà). Automatique : si la Sensibilité d'alors le retient (`ceil (s × 250 − 0,001) ≥ leastSensitivity`, la règle des marques) ; retiré à la main : toujours ; gardé : jamais. Sensibilité à 0 : aucun, choix compris. La quantité est celle du scan : elle ramène déjà la pointe au niveau de ce qui l'entoure ;
- **respirations** : pour chaque échantillon d'une respiration, le poids et les deux niveaux, en ligne droite **dans le temps du morceau** entre les milieux de deux pas mémorisés (poids 0 juste avant le premier pas et juste après le dernier). Automatique : le poids entre les deux Sensibilités voisines des onze ; retirée à la main : le plus grand des onze poids, `inFull` ; gardée : aucun ordre.

Calculer dans le temps du morceau, et non sur la grille des pas de la lecture en cours, est ce qui donne « d'où qu'on parte, le même son ». La Sensibilité « d'alors » est celle de l'instant où la cellule est entrée : le moteur garde les deux Sensibilités des seize dernières cellules.

**Les choix à la main.** `enum class Choice : std::uint8_t { automatic, removed, kept };`. Un `Passage` porte trois listes de choix, parallèles à ses respirations, clics et pops (vide = tout automatique). Elles ne font pas partie du texte du scan, ni de `operator==`. `Scan` :

- `Mark::choice` ; `bool hasChoices() const noexcept` ;
- `Scan withChoice (Kind, std::int64_t start, Choice) const` (la marque de ce genre qui commence là ; introuvable : le même scan), `Scan withoutChoices() const` — ils gardent le texte du scan tel quel (pas de recompression) ;
- `juce::String choicesToText() const` et `Scan withChoicesFromText (const juce::String&) const` : `1;b:123456:r;c:234567:k;p:345678:r` (genre, début de la marque dans le morceau en échantillons, `r` retiré ou `k` gardé). Un texte illisible est ignoré en entier ; une entrée sans marque est sautée ;
- `std::uint64_t getTakeSerial() const noexcept` : le même pour deux scans qui ne diffèrent que par leurs choix. Le moteur ne fait oublier la reconnaissance que quand il change : un clic pendant la lecture n'interrompt rien ;
- `Scan::with (rate, fresh)` : un bruit du nouveau passage reprend le choix d'un bruit de même genre qui était **au même endroit** — respirations qui se recouvrent sur plus de la moitié de la plus courte, clics dont les débuts sont à moins de 2 ms, pops à moins de 10 ms. Ce qui reste des anciens passages garde ses choix ; les choix qui ne retrouvent pas leur bruit sont abandonnés.

`reductionDb (mark, settings)` et les marques : module éteint, ou son réglage à 0 (Quantité pour l'anti-pop et les respirations, Sensibilité pour la bouche) → 0, choix compris (`bool isOutOfPlay (Kind, const CleanerSettings&)`) ; gardé → 0 ; retiré → tout (respiration : le plus grand poids, plafond de Quantité 100 % ; clic : 30 dB ; pop : 24 dB × sa force) ; automatique → comme aujourd'hui.

**Dans le plugin.** `Engine::setOrders (CleanerOrders*)`, et `Engine::process (…, const Sensitivities& now)`. Un ordre est donné quand : mode Scan, pas de capture en cours, l'hôte joue et donne sa position, verdict `recognised`. Au premier verdict `recognised` d'une lecture : `voiceHisses`. Côté fenêtre : `setChoice (Kind, std::int64_t start, Choice)`, `clearChoices()` ; chacun compte comme une modification du scan (l'hôte est prévenu). État enregistré : propriété `scanChoices`, écrite seulement s'il y a des choix, lue après le scan. Le processeur, **en mode Scan seulement**, appelle le moteur puis la chaîne par tranches de `cellSamples / 2` échantillons au plus (5 ms) ; en Live il fait un seul appel par bloc, comme avant.

**Les restes de 5a réglés ici** (recommandations de la relecture) :

- *Autre fréquence* : tant qu'un scan fait à une autre fréquence est là, Scanner ne s'arme pas ; le témoin dit « scan fait à 44,1 kHz : Efface-le pour scanner à 48 kHz ». Un scan n'est donc plus jamais remplacé en silence. Un rendu fait à une autre fréquence que le scan le dit dans le bilan (« Dernier export : fait à 44,1 kHz, le scan est à 48 kHz — traité comme en Live »), et la notice dit d'exporter à la fréquence du projet.
- *Bilan d'export* : effacé quand le scan change (passage scanné, Effacer, projet ouvert) ; l'invitation « Prise modifiée ici : re-scanne ce passage » passe avant lui.
- *Scan plein* : ne masque plus le témoin pendant la lecture (il se lit à l'arrêt) ; la place restante se compte sur ce que le scan contient, pas sur chaque tour de boucle.
- *Arrêt de l'hôte* : pris pour arrêté après 300 ms sans bloc, ou trois fois le dernier bloc si c'est plus long.
- *Passage perdu* : un passage abandonné faute de suivre se compte (`getDroppedCount()`), et la bande le dit jusqu'au scan suivant.
- *Effacer* : le second clic ne confirme que 400 ms au moins après le premier.

**La bande.** Clic gauche sur une marque (relâché sans avoir fait défiler) : si son module est hors jeu, rien ; sinon retirée ↔ laissée, et cela devient un choix. Clic droit (ou Ctrl-clic, ou Alt-clic) : automatique. Zone de clic : l'étendue d'une plage élargie à 12 px au moins, ± 6 px autour d'un trait ; un trait l'emporte sur une plage, puis le plus proche. Signe d'un choix : un point clair au-dessus de la marque, et un liseré clair autour d'une plage. Bulle : « Respiration — retirée · clic : garder », « … — laissée · clic : retirer », « … — retirée (ton choix) · clic droit : automatique », « … — laissée (module éteint) ». Bouton **Tout auto** (`stripAllAuto`), actif seulement s'il y a des choix, confirmé comme Effacer (« Tout auto ? », 3 s, 400 ms).

**Ce que l'essai dans Ableton peut encore changer.** (1) Si Ableton ne coupe pas ses blocs au point de bouclage : une seconde de Live après chaque tour (Review Focus 2) — à corriger alors en repérant le saut dans le bloc. (2) Si la position donnée ne correspond pas au son d'une fois sur l'autre : la prise sera « décalée » ou « modifiée », donc traitée en Live ; rien n'est appliqué à côté. (3) Si l'export ne dit pas qu'il joue : il est traité en Live et son bilan reste vide. Dans les trois cas le pire est « le Scan ne sert à rien à cet endroit », jamais un trou dans un mot.

**Version.** 0.5.1 ; le bandeau reste « v0.5 · étape 5 sur 7 ».

## Fichiers

| Fichier | Rôle |
|---|---|
| `src/dsp/Orders.h` | `CleanerOrders` |
| `src/dsp/AntiPop.*`, `MouthCleaner.*`, `BreathControl.*`, `VoiceAnalyzer.*`, `SignalPath.*` | prendre des ordres, les transmettre |
| `src/scan/Recognizer.*` | `finish()` |
| `src/scan/Scan.*` | `Choice`, choix dans les passages, texte des choix, numéro de prise, reprise au re-scan |
| `src/scan/Replay.h/.cpp` | `Sensitivities`, `replay()` |
| `src/scan/Engine.*`, `src/PluginProcessor.*` | donner les ordres, tranches, choix, état enregistré, restes de 5a |
| `src/ui/TakeStrip.*` | clics, signe, bulles, « Tout auto », messages |
| `tests/support/OrdersBench.h` | `ToldOrders` : un `CleanerOrders` qui note ce qu'on lui dit |
| `tests/ReplayTests.cpp` | `[replay]` : `replay()` seule (tâche 4), puis dans le plugin (tâches 5 et 6) |
| `tests/support/FakeHost.h`, `ScanBench.h`, `Take.h` | boucle au milieu d'un bloc, lectures qui finissent, prise qui commence par une respiration |

Commandes : construire `cmake --build build --target lavoix_tests LaVoix_VST3 lavoix_render lavoix_snapshot` ; un groupe `xvfb-run -a build/tests/lavoix_tests "[étiquette]"` ; toute la suite `xvfb-run -a ctest --test-dir build --output-on-failure` ; après chaque `git push`, `gh run list --repo 17BenJ/LaVoix --branch claude/lavoix-plugin --limit 1`.

---

### Task 1 : les lectures finissent proprement, et les restes de 5a côté moteur

**Files:**
- Modify: `src/scan/Recognizer.h/.cpp`, `src/scan/Engine.h/.cpp`, `src/scan/Capture.h/.cpp` (compte des passages perdus), `tests/RecognizerTests.cpp`, `tests/ScanModeTests.cpp`, `tests/support/ScanBench.h`

**Interfaces:**
- Produces: `int Recognizer::finish (Judged* into) noexcept` — juge ce qui attendait, dans l'ordre, et rend combien (au plus `lookAheadCells - 1`) ; ne remet rien à zéro. `double Engine::getSampleRate() const noexcept` ; `double Engine::getRoomSeconds() const` (ce qui peut encore être scanné) ; `std::uint32_t Engine::getDroppedCount() const noexcept` ; `Summary::otherRate` (bool) et `Summary::renderRate`, `Summary::scanRate` (double). `ScanBench::recognise` appelle `finish` à chaque saut et à la fin : `Heard::cells` couvre toutes les cellules entières.

- [ ] **Step 1 : tests qui échouent**
  - `[recognizer]` « à la fin d'une lecture, les dernières cellules sont jugées avec ce qu'elles ont eu » : lecture de 6 s à 8 s puis `finish` → un verdict par cellule entière (200), tous `recognised` ; `finish` une seconde fois → 0 ; sur un reconnaisseur neuf → 0.
  - `[recognizer]` « une fin de lecture qui ne colle plus n'est pas reconnue » : la même lecture dont les 50 dernières millisecondes viennent d'une autre prise → les cinq dernières cellules `changed`, et aucune des neuf dernières n'est `recognised` si un désaccord les suit.
  - `[recognizer]` « une boucle : chaque cellule entière a son verdict, des deux côtés du saut » ; « finish : aucune allocation ».
  - `[scanmode]` « Scanner ne s'arme pas tant qu'un scan fait à une autre fréquence est là » (scan à 48 kHz, `prepare` à 44,1 kHz : `setArmed (true)` → `isArmed()` faux, témoin `otherRate`, le scan est intact ; après `erase()`, il s'arme).
  - `[scanmode]` « un rendu fait à une autre fréquence que le scan le dit » (`getExportSummary()` : `known`, `otherRate`, `renderRate == 44100`, `scanRate == 48000`).
  - `[scanmode]` « le bilan d'export s'efface quand le scan change » (après un rendu : un passage scanné, puis Effacer, puis un projet ouvert → `known` faux à chaque fois).
  - `[scanmode]` « le bilan d'export compte la prise jusqu'à sa dernière cellule » (rendu de 6 s à 8 s, puis 0,5 s d'arrêt : `recognised == 100`).
  - `[scanmode]` « scan plein : le témoin reste lisible pendant la lecture » (dans l'essai « plein » existant : à l'arrêt `full` ; pendant une lecture, `recognised` ou `outside`).
  - `[scanmode]` « re-scanner cinq fois la même boucle de deux secondes ne mange pas la place » : `getRoomSeconds()` vaut 1800 − 2, à 0,1 s près.
  - `[scanmode]` « un hôte aux très gros blocs n'est pas pris pour arrêté entre deux blocs » (blocs de 16 384 à 44,1 kHz, un `tick()` toutes les 50 ms d'horloge fictive : jamais `stopped`, un scan armé reste armé).
  - `[scanmode]` « un passage perdu se compte » (banc à petite file de la tâche 5 de 5a : `getDroppedCount()` passe de 0 à 1).
- [ ] **Step 2 :** lancer `"[recognizer],[scanmode]"`. Expected : ne compile pas (`finish`, `getRoomSeconds`, `getDroppedCount`, `otherRate`).
- [ ] **Step 3 :** écrire `finish` ; dans `Engine::process`, l'appeler à chaque fin de lecture (saut ; l'hôte ne joue plus ou ne dit plus où il est) avant `reset()`/`forget()`, et traiter ses verdicts comme les autres ; le reste selon « Les restes de 5a réglés ici ». Le temps de `tick()` se compte en appels (20 par seconde) comme aujourd'hui : le seuil devient `max (6 appels, ceil (3 × dernier bloc / fréquence × 20))`.
- [ ] **Step 4 :** `"[recognizer],[scanmode],[capture],[strip]"` passent ; toute la suite : 100 %. Les cinq rendus de référence : « identique ».
- [ ] **Step 5 : commit** « Judge a reading to its last cell, and tidy what the first delivery left ». Pousser ; regarder la fabrication.

### Task 2 : les nettoyeurs prennent des ordres

**Files:**
- Create: `src/dsp/Orders.h`, `tests/support/OrdersBench.h`
- Modify: `src/dsp/AntiPop.h/.cpp`, `MouthCleaner.h/.cpp`, `BreathControl.h/.cpp`, `VoiceAnalyzer.h/.cpp`, `SignalPath.h/.cpp`, `tests/AntiPopTests.cpp`, `MouthCleanerTests.cpp`, `BreathControlTests.cpp`, `VoiceAnalyzerTests.cpp`, `CleaningTests.cpp`

**Interfaces:**
- Produces: `CleanerOrders` (ci-dessus) ; `AntiPop::claim`, `orderPop` ; `MouthCleaner::claim`, `orderClick` ; `BreathControl::claim`, `orderBreath` ; `VoiceAnalyzer::suggestSibilantFrequencyHz (float) noexcept` ; `CleanerOrders& SignalPath::getOrders() noexcept`. Tests : `struct ToldOrders : CleanerOrders` qui range chaque appel dans des `std::vector` (`claims`, `pops`, `clicks`, `breaths`, `hisses`).

- [ ] **Step 1 : tests qui échouent**
  - `[antipop]` « un pop ordonné est atténué comme s'il avait été trouvé » : une note tenue où rien n'est à trouver ; `claim` puis les forces d'un pop de 60 ms montant à 1 → `getReductionDb()` atteint 24 dB × Quantité à 1 dB près, et la coupe est ouverte à 90 % au moins au premier échantillon du pop.
  - `[antipop]` « dans une étendue prise sans ordre, le pop trouvé par le module passe » (un vrai pop, `claim` sur lui, aucun `orderPop` : sortie = entrée, bit pour bit).
  - `[antipop]` « retiré en entier : tout part quelle que soit Quantité, sauf à 0 » (Quantité 25 % et `inFull` : ≥ 20 dB ; Quantité 0 : 0 dB, sortie = entrée).
  - `[mouth]` « un clic ordonné est effacé comme s'il avait été trouvé » : la prise au clic isolé, une fois laissée au module, une fois `claim` + `orderClick` avec ce que `mouthSpike` avait dit → les deux sorties sont égales à 1e-6 près hors des 2 ms de bords de l'étendue prise.
  - `[mouth]` « dans une étendue prise sans ordre, le clic trouvé par le module reste » (sortie = entrée retardée, bit pour bit, sur le clic) ; « sous une note, seul le haut part » (`underVoice` : la note garde son niveau à 0,5 dB près).
  - `[breath]` « une respiration ordonnée descend comme si elle avait été trouvée » : les décisions du juge, redites par `orderBreath` échantillon par échantillon sur une étendue prise → niveau de la respiration en sortie à 0,5 dB de celui du module seul.
  - `[breath]` « retirée en entier : jusqu'au bruit de la pièce quelle que soit Quantité, sauf à 0 » ; « dans une étendue prise sans ordre, la respiration trouvée par le module reste ».
  - `[breath]` « d'une étendue prise à une étendue libre, la réduction glisse sans saut » : étendue prise à 60 dB qui s'arrête net → `getReductionDb()` ne bouge jamais de plus de 60 dB / 10 ms d'un échantillon au suivant.
  - `[voice]` « une place des sifflantes soufflée ne sert que si rien n'a été appris » (neuve : prise ; après des « s » entendus : ignorée ; `reset()` : de nouveau prise).
  - `[cleaning]` « les ordres passent par la chaîne » (`getOrders()` : un pop, un clic et une respiration ordonnés sur du bruit de pièce font bouger `readPopReductionDb`, `readMouthClick`, `readBreathReductionDb`) ; « des ordres hors de portée sont ignorés » (temps futur, temps trop ancien, étendue à l'envers) ; « donner des ordres : aucune allocation ».
- [ ] **Step 2 :** lancer `"[antipop],[mouth],[breath],[voice],[cleaning]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire selon « Les ordres ». `MouthCleaner::erase` en créneaux appelle la nouvelle fonction en échantillons avec les mêmes bornes.
- [ ] **Step 4 :** les cinq groupes passent ; toute la suite : 100 %. Les cinq rendus de référence **et les dix-huit rendus nettoyeurs allumés** (`md5check.sh` du bac à sable, avant/après) : identiques.
- [ ] **Step 5 : commit** « Let the cleaners be told what to do with sound that is still waiting ». Pousser ; regarder la fabrication.

### Task 3 : les choix dans le scan

**Files:**
- Modify: `src/scan/Scan.h/.cpp`, `tests/ScanTests.cpp`

**Interfaces:**
- Produces: tout ce que liste « Les choix à la main » ; `Passage::breathChoices`, `clickChoices`, `popChoices` (`std::vector<Choice>`) ; `Choice choiceAt (const std::vector<Choice>&, size_t index) noexcept` (vide ou trop court : `automatic`).

- [ ] **Step 1 : tests qui échouent** (`[scan]`)
  - « un choix se pose sur une marque et se relit » (`withChoice` → `getMarks()[i].choice`, `hasChoices()`, les autres marques intactes, le scan d'origine inchangé) ; « un choix pour une marque qui n'existe pas ne change rien » ; « `withoutChoices` rend tout à l'automatique ».
  - « poser un choix ne recompresse pas le scan » (`toText()` rend la même chaîne, même adresse de données) et « ne change pas le numéro de prise » ; `with()` et `fromText()` en donnent un autre.
  - « les choix s'écrivent et se relisent » (aller-retour sur trois genres ; texte vide sans choix ; moins de 40 octets par choix) ; **« un texte de choix abîmé est ignoré »** (tronqué, n'importe quoi, numéro de format inconnu, position négative, genre inconnu : le scan revient sans choix) ; « une entrée sans marque est sautée, les autres sont prises ».
  - « ce que fait une marque selon son choix » : gardée → 0 dB ; retirée → respiration : le plus grand poids et le plafond de Quantité 100 % même à Sensibilité 0 et Quantité 10 % ; clic : 30 dB même à Sensibilité 10 % ; pop : 24 dB × force même à Quantité 10 %. « module éteint ou à 0 : rien, choix compris » (les trois modules, `isOutOfPlay`).
  - « re-scanner une prise inchangée garde les choix » (`with()` du même passage refait : les trois choix sont là) ; « un bruit qui n'est plus là perd son choix » ; « un bruit trouvé 1 ms plus loin garde le sien, 20 ms plus loin non » (clic) ; « re-scanner un passage ne touche pas aux choix des autres » ; « un passage coupé en deux garde ses choix de chaque côté ».
- [ ] **Step 2 :** lancer `"[scan]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire. Le constructeur privé qui reprend texte et numéro de prise sert à `withChoice`, `withoutChoices` et `withChoicesFromText`.
- [ ] **Step 4 :** `"[scan]"` passe ; toute la suite : 100 %.
- [ ] **Step 5 : commit** « Keep the choices made by hand in the scan ».

### Task 4 : rejouer

**Files:**
- Create: `src/scan/Replay.h`, `src/scan/Replay.cpp`, `tests/ReplayTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `CleanerOrders`, `ToldOrders` (tâche 2) ; choix (tâche 3).
- Produces: `scan::Sensitivities`, `scan::replay (…)` (ci-dessus).

- [ ] **Step 1 : tests qui échouent** (`[replay]`), sur un scan fait main (un passage qui commence à la cellule 100 : un pop, deux clics, une respiration de 40 pas) et sur le scan de la prise du banc :
  - « l'étendue rejouée est prise, et rien au-delà » ; « hors du passage, rien n'est dit » (étendue à cheval sur le début du passage : limitée au passage ; étendue hors de tout passage : aucun appel) ; « le décalage entre morceau et temps d'entrée est respecté ».
  - « un pop : sa force en ligne droite entre deux forces mémorisées » (valeurs exactes à mi-chemin ; rien avant la première, rien après la dernière).
  - « un clic est dit une fois, là où il commence » ; « la Sensibilité d'alors décide » (juste sous `leastSensitivity` : non ; juste dessus : oui ; à 0 : aucun, même retiré à la main).
  - « une respiration : poids et niveaux en ligne droite dans le temps du morceau » (au milieu d'un pas : ses valeurs ; à mi-chemin de deux pas : la moyenne ; poids entre deux des onze Sensibilités) ; « sous le chant » sort négatif.
  - « gardé à la main : aucun ordre ; retiré à la main : en entier » (les trois genres ; respiration : le plus grand des onze poids).
  - **« rejouer d'une traite ou par morceaux donne les mêmes ordres »** (la même étendue en une fois, cellule par cellule, et en bouts de 7 échantillons : mêmes `pops`, `breaths` et `clicks`, valeurs égales).
  - « rejouer : aucune allocation » ; « un scan vide ou une étendue à l'envers : rien ».
- [ ] **Step 2 :** lancer `"[replay]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire `replay` (recherche par dichotomie du passage, puis du premier bruit qui touche l'étendue ; aucune mémoire demandée).
- [ ] **Step 4 :** `"[replay]"` passe ; toute la suite : 100 %.
- [ ] **Step 5 : commit** « Turn a recognised stretch of a scan into orders for the cleaners ».

### Task 5 : la relecture dans le plugin

**Files:**
- Modify: `src/scan/Engine.h/.cpp`, `src/PluginProcessor.h/.cpp`, `tests/ReplayTests.cpp`, `tests/ScanModeTests.cpp`, `tests/support/FakeHost.h`, `tests/support/ScanBench.h`, `tests/support/Take.h`

**Interfaces:**
- Consumes: tâches 1 à 4.
- Produces: `Engine::setOrders`, `Engine::process (…, const Sensitivities&)` ; `FakeHost::splitsAtLoop` (vrai par défaut) et, dans `ScanBench::play`, une boucle qui tombe au milieu d'un bloc quand il est faux ; `Take::withLeadingBreath()` (une respiration 0,6 s avant le premier mot, la pièce à −60 dB dès le début).

- [ ] **Step 1 : tests qui échouent** (`[replay]`, plugin entier, autotune, de-esser et effets éteints sauf mention ; « Live appris » = la deuxième lecture de la prise en mode Live)
  - **Fidélité au Live** : « en Scan, les mêmes bruits partent qu'en Live appris, à 1 dB près » (niveau de la respiration, crête de chaque clic, grave du pop) et « les consonnes sont protégées comme en Live » (sur les mots : sortie = entrée à 0,1 dB près).
  - **Dès le premier instant** : « la respiration d'avant le premier mot descend de 40 dB au moins à Quantité 100 % » (et pas en Live : moins de 6 dB) ; « un bruit de fond présent dès le début n'est pas baissé » (première seconde : à 0,5 dB de l'entrée).
  - **D'où qu'on parte** : lectures lancées à 2,000 s et à 3,3712 s → même son sur la partie commune, fenêtre de 10 ms par fenêtre, à 0,1 dB près, **dès le premier échantillon de la seconde**.
  - **Export** : « un rendu hors temps réel donne le même son que la lecture » (bit pour bit).
  - **Boucle** : `{6,9 s → 8,0 s}` trois fois : la respiration coupée par le début de la boucle est baissée pareil aux tours 2 et 3 qu'en lecture droite, à 0,1 dB près, y compris les 10 premières et dernières millisecondes de chaque tour.
  - **Son non reconnu** : une autre prise au même endroit, la même décalée de 50 ms, un silence → sortie = celle du mode Live sur la même entrée, **bit pour bit**. « d'un passage reconnu à un passage qui ne l'est plus, pas de saut » (la prise dont 4 s à 6 s viennent d'une autre : ce qui est retiré ne saute jamais, d'un échantillon au suivant, de plus du double de ce que le Live montre sur la même prise).
  - **Autre niveau** : la prise 6 dB plus fort, 6 dB moins fort → reconnue, et la respiration baissée d'autant, à 1 dB près.
  - **Réglages après coup** : scan fait à Sensibilités 50 % et Quantité 40 % ; puis Sensibilités 90 % et Quantité 100 % → à 1,5 dB du Live appris aux mêmes réglages, sans re-scan.
  - **Automation** (Review Focus 5) : Sensibilité de la bouche à 0 pile pendant le clic isolé → il passe, les autres partent ; Quantité des respirations qui saute de 20 % à 100 % au milieu de la respiration, puis l'interrupteur coupé → jamais de saut.
  - **Écoute** : « Écoute fait entendre ce que le scan retire » (Écoute des respirations pendant une relecture : la sortie est ce qui est retiré, à 0,5 dB de ce que le Live appris fait entendre).
  - **Mode** : Scan → Live → Scan au milieu de la respiration : pas de saut ; une impulsion sort 0,2 s plus tard dans les deux modes et pendant une relecture.
  - **Pendant un scan** : « re-scanner un passage déjà scanné : le son est celui du Live, bit pour bit ».
  - **Boucle au milieu d'un bloc** (Review Focus 2, `splitsAtLoop = false`, blocs de 512) : rien ne plante ; après chaque saut, plus rien n'est `recognised` pendant 1,2 s au plus, puis de nouveau ; pas de saut dans le son.
  - **Dix échantillons de décalage** (Review Focus 1) : reconnue ; respiration baissée à 1 dB près ; pas de saut ; sur chaque clic, la crête en sortie ne dépasse pas celle de l'entrée.
  - « la taille des blocs ne change pas le son » (64, 512, 4096, mélange : écart nul) ; « mono et stéréo » ; « à 44,1 et à 96 kHz la première respiration descend comme à 48 ».
  - « aucune allocation pendant une relecture » ; « rejouer ne coûte pas plus de 15 % de plus que le Live » (bloc par bloc, à tour de rôle, comme l'essai de coût de 5a).
  - `[scanmode]` « le de-esser part de la place des sifflantes du scan » (lecture lancée au milieu d'un passage reconnu : `getSibilantFrequencyHz()` vaut celle du passage après 0,2 s, au lieu de la valeur de départ).
- [ ] **Step 2 :** lancer `"[replay]"`. Expected : ne compile pas (`setOrders`, `withLeadingBreath`), puis les essais de fidélité échouent (rien n'est rejoué).
- [ ] **Step 3 :** écrire : dans `Engine::process`, le décalage et le début de la lecture en cours, les Sensibilités des seize dernières cellules, `replay` à chaque verdict `recognised` et pour les bords de lecture, `voiceHisses` au premier d'une lecture, l'oubli de la reconnaissance seulement quand le numéro de prise change ; dans le processeur, les tranches en mode Scan (seuls l'appel au moteur et celui à la chaîne sont tranchés ; le reste de `process()` reste par bloc).
- [ ] **Step 4 :** `"[replay],[scanmode],[strip]"` passent ; toute la suite : 100 % ; cinq rendus de référence et dix-huit rendus nettoyeurs : identiques ; pluginval niveau 10 : SUCCESS. Si une limite de fidélité ne tient pas sur la voix de synthèse, chercher la cause (`superpowers:systematic-debugging`) ; ne changer un seuil qu'avec une mesure, notée dans « Décisions de conception ».
- [ ] **Step 5 : commit** « Replay a scanned take: the cleaners do what the scan remembers ». Pousser ; regarder la fabrication.

### Task 6 : les choix dans le plugin

**Files:**
- Modify: `src/scan/Engine.h/.cpp`, `src/PluginProcessor.h/.cpp`, `tests/ReplayTests.cpp`, `tests/ScanModeTests.cpp`

**Interfaces:**
- Produces: `void Engine::setChoice (Kind, std::int64_t start, Choice)`, `void Engine::clearChoices()` (hors audio ; ne comptent comme modification que si quelque chose change) ; `LaVoixProcessor::setMarkChoice (scan::Kind, std::int64_t start, scan::Choice)` et `clearMarkChoices()` qui les appellent ; propriété d'état `scanChoices`.

- [ ] **Step 1 : tests qui échouent**
  - `[replay]` « un bruit gardé à la main ressort identique à l'entrée » (respiration, clic, pop : sur son étendue, sortie = entrée retardée, bit pour bit) ; « une respiration faible retirée à la main descend au bruit de fond » (laissée à Sensibilité 50 % et Quantité 40 % ; retirée : son niveau finit à 3 dB de celui de la pièce) ; « module éteint ou réglage à 0 : rien n'est retiré, choix compris ».
  - `[replay]` **« un choix posé pendant la lecture n'interrompt pas la reconnaissance »** : aucune cellule `changed` ni trou dans les `recognised` autour du geste ; le nouveau choix s'entend au plus 0,3 s plus tard.
  - `[replay]` **« des choix en rafale pendant la lecture et la digestion »** (Review Focus 3) : 200 `setChoice` alternés depuis un autre fil pendant une lecture armée puis non armée : aucune allocation dans l'audio, rien ne plante, le dernier choix est celui du scan.
  - `[scanmode]` « re-scanner une prise inchangée garde les choix » (dans le plugin : scan, trois choix, re-scan complet) ; « re-scanner un passage ne touche pas aux choix des autres » ; « Effacer oublie les choix ».
  - `[scanmode]` « le projet rechargé donne le même son et les mêmes choix » (état écrit, plugin neuf, état relu : marques et choix égaux, relecture bit pour bit) ; « un projet de la version 0.5.0 s'ouvre avec son scan » (état sans `scanChoices`) ; **« des choix illisibles ou orphelins sont ignorés »** (Review Focus 4 : texte abîmé, choix sans scan, choix d'une marque absente → scan, mode et réglages lus normalement) ; « sans choix, rien de plus n'est écrit dans l'état » .
  - `[scanmode]` « l'hôte est prévenu quand un choix change, et seulement alors ».
- [ ] **Step 2 :** lancer. Expected : ne compile pas.
- [ ] **Step 3 :** écrire (`handover.change` avec `withChoice` / `withoutChoices` ; à la publication d'un passage, `with()` fait la reprise des choix).
- [ ] **Step 4 :** `"[replay],[scanmode]"` passent ; toute la suite : 100 %.
- [ ] **Step 5 : commit** « Keep, remove or hand back a noise of the take, and save that with the project ».

### Task 7 : la bande — clics, signe, « Tout auto », messages

**Files:**
- Modify: `src/ui/TakeStrip.h/.cpp`, `tests/TakeStripTests.cpp`, `tools/Snapshot.cpp`

**Interfaces:**
- Produces: `TakeStrip::ShownMark::choice` ; `TakeStrip::clickAt (float x, bool handBack)` (ce que fait un clic à cet endroit de la piste, pour les tests et pour la souris) ; `static constexpr int confirmGuardMs = 400` ; bouton `stripAllAuto`.

- [ ] **Step 1 : tests qui échouent** (`[strip]`)
  - « un clic sur une marque pleine la garde, un clic sur une marque estompée la retire » (les trois genres : `full` s'inverse, `choice` devient `kept` / `removed`, le scan du plugin le porte) ; « un clic droit la rend à l'automatique » ; « un clic à côté ne fait rien » ; « on vise un trait à 6 px près, et un trait posé sur une plage l'emporte ».
  - « faire défiler la bande n'est pas cliquer » (glisser de 30 px puis relâcher sur une marque : aucun choix).
  - « le module éteint, un clic ne fait rien et la bulle le dit » (« Respiration — laissée (module éteint) »).
  - « la bulle dit ce qui arrive et quoi faire » (les quatre textes de « La bande ») ; « une marque décidée à la main porte son signe » (des pixels clairs au-dessus d'elle, absents avant le clic).
  - « Tout auto : inactif sans choix, demande confirmation, rend tout à l'automatique » ; **« un double-clic n'efface ni ne remet rien »** (second clic 100 ms après : rien ; 500 ms après : fait) — pour Effacer et pour Tout auto.
  - « la ligne du bas dit, dans l'ordre : la prise modifiée ici ; un passage perdu ; le dernier export » (« Un passage n'a pas pu être scanné : re-scanne-le », effacée au scan suivant) ; « le témoin d'un scan fait à une autre fréquence dit laquelle et quoi faire » ; « un rendu à une autre fréquence le dit ».
  - « rien ne se chevauche dans la bande » (essai existant, avec le bouton en plus, à 720, 960 et 1440 de large).
- [ ] **Step 2 :** lancer `"[strip]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire selon « La bande ». `mouseUp` sans glissement appelle `clickAt` ; le curseur devient une main sur une marque en jeu. `lavoix_snapshot … scan` pose un « gardé » et un « retiré » pour que l'image montre le signe.
- [ ] **Step 4 :** `"[strip],[editor]"` passent ; toute la suite : 100 % ; regarder l'image de la bande.
- [ ] **Step 5 : commit** « Click a mark to keep or remove its noise ». Pousser ; regarder la fabrication.

### Task 8 : notice, version 0.5.1, vérifications de fin

**Files:**
- Modify: `CMakeLists.txt` (VERSION 0.5.1), `tests/EditorTests.cpp`, `tools/Render.cpp`, `README.md`, `packaging/INSTALLATION.txt`, `.github/workflows/build.yml`

- [ ] **Step 1 :** test de la notice du bandeau (`0.5.1`, « v0.5 · étape 5 sur 7 ») : échoue.
- [ ] **Step 2 :** version ; `lavoix_render --scan` : le fichier de sortie devient le rendu **en mode Scan** de la prise scannée, et une ligne de plus, « rendu en mode Scan : prise reconnue à N % » ; la fabrication vérifie `grep -q "rendu en mode Scan : prise reconnue .* 100 %"`.
- [ ] **Step 3 :** notices (BOM et fins de ligne gardés, 78 colonnes) : la section « Le mode Scan » n'est plus un « premier essai » — ce qu'il fait au son, cliquer une marque, clic droit, Tout auto, ce que deviennent les réglages ; limites : LaVoix en premier sur la piste, vue Arrangement, **exporter à la fréquence du projet**, re-scanner après avoir déplacé ou étiré un clip ; les questions d'essai mises à jour (les six de 5a, plus : le son nettoyé est-il le même en lecture, en boucle et à l'export ? un bruit gardé d'un clic reste-t-il gardé après réouverture ?).
- [ ] **Step 4 : vérifications de fin** — suite Release 100 % ; suite Debug sans « JUCE Assertion » ni « Leaked » ; pluginval niveau 10 ; cinq rendus de référence et dix-huit rendus nettoyeurs identiques ; `lavoix_render --scan` sur la démo et les 35 voix du bac à sable (reconnue à 100 %, aucun grain en retard) ; répétition d'installation ; les deux images regardées.
- [ ] **Step 5 : commit** « Describe what the Scan mode now does to the sound, and call it version 0.5.1 ». Pousser ; fabrication verte sur les trois systèmes ; page de téléchargement à jour.
