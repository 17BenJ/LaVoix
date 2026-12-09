# LaVoix — Étape 5a : mode Scan, première livraison — Plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Le bouton **Live | Scan**, le bouton **Scanner**, la bande « LA PRISE » avec ses marques, le témoin « reconnue » et le bilan d'export — **sans rien changer au son**. L'utilisateur vérifie ensuite dans son Ableton que le scan se fait et que la prise est reconnue en lecture, en boucle et à l'export ; la relecture du scan (étape 5b) se planifie d'après son retour.

**Architecture:** Pendant un scan, les trois nettoyeurs travaillent comme en Live et **disent en plus ce qu'ils trouvent**, quels que soient leurs réglages (pas de 2 ms des respirations, pointes de bouche avec la Sensibilité la plus basse qui les retient, force des pops) ; une **empreinte** du son (deux octets par 10 ms) est prise à la position que donne l'hôte. Tout part dans une file sans verrou vers un fil d'arrière-plan, qui en fait des **passages** (les respirations y sont rejugées pour onze valeurs de Sensibilité, niveaux du chant et de la pièce appris d'avance) et les fond dans un **scan** immuable, remis au traitement audio par un passage de témoin sans verrou. En mode Scan, le traitement audio compare l'empreinte de ce qui arrive à celle du scan et publie un verdict toutes les 10 ms. Rien de tout cela n'agit sur le son, et aucun son n'est conservé.

**Tech Stack:** inchangée (C++17, JUCE 9.0.6, CMake, Catch2 v3.16.1, pluginval v1.0.4, GitHub Actions).

**Spec:** `docs/superpowers/specs/2026-12-08-lavoix-modes-design.md` — sections 5.1, 5.2, 5.3, 5.5 (sauf le clic sur une marque), 5.7, 6, 7 (ce qui ne touche pas au son) et 8 (« d'abord… »). Les sections 5.4 et 5.6 et les clics sur les marques sont l'étape 5b : **hors de ce plan**.

## Global Constraints

- Tout ce qui valait aux étapes 1 à 4 vaut toujours : VST3 + AU, Live 11/12, macOS universel et Windows 64 bits, JUCE 9 sous AGPLv3, libellés en français, texte non ASCII via `theme::utf8`, commentaires de code en anglais, noms de tests en français, `juce::exactlyEqual` plutôt que `==` entre flottants, zéro avertissement de compilation (pas d'identifiant `near` ni `far`).
- **Le son ne change pas.** Dans les deux modes, armé ou non, avec ou sans scan, pendant le scan et la digestion : la sortie est celle de l'étape 4, bit pour bit (les cinq rendus de référence restent identiques).
- **Temps réel** : ni allocation, ni verrou, ni accès disque dans le traitement audio, y compris pendant le scan et au bloc où un scan digéré est mis en service. La digestion se fait hors du traitement audio.
- **Latence : 0,2 s**, inchangée, quel que soit le mode ou l'état du scan.
- **Aucun paramètre ajouté, retiré ni renommé** : toujours 63. Le mode n'est pas automatisable et ne prend pas la place libre.
- **Taille** : le scan pèse moins de **100 ko par minute** de prise dans l'état enregistré. Au moins **20 minutes** de prise scannée sont acceptées ; la limite est de 30 minutes, le plugin le dit quand elle est atteinte et n'efface rien.
- **Coût** : scanner, et comparer la prise au scan, ne coûtent pas plus cher que le Live (mesuré : moins de 15 % de plus).
- **Projets existants** : un état enregistré par une version précédente se recharge en Live, sans scan, et sonne pareil. `stateVersion` reste à 3 (le scan porte son propre numéro de format).
- **Jamais enregistré** : l'état armé, le son de la prise, le bilan d'export. Un export ne scanne jamais. Le scan ne contient aucun échantillon de son ; rien ne quitte la machine (ni fichier, ni réseau).
- Plugin posé sur une piste : **Live**. En Live, la bande est cachée et le scan est gardé mais ignoré.
- Le scan vaut pour la fréquence d'échantillonnage à laquelle il a été fait : si elle change, il est gardé, n'est plus reconnu, et la bande invite à re-scanner.
- Seul ce que l'hôte donne à chaque bloc est utilisé (lecture en cours ou non, position en échantillons) ; Ableton ne peut pas être essayé ici. La vue Session n'est pas prise en charge : la notice le dit.
- 44,1 à 192 kHz ; mono et stéréo ; le résultat d'un scan ne dépend pas de la taille des blocs.
- Les tests passent en Release et en Debug, sans « JUCE Assertion » ni « Leaked objects » ; pluginval niveau 10 passe sur les trois systèmes.
- Chaque commit se termine par les deux lignes d'attribution de la session ; aucun nom de modèle dans le dépôt ; rien de la voix de l'utilisateur dans le dépôt.

## Review Focus

1. **Un hôte qui ne donne pas la position, ou une position négative (pré-compte), ou qui dit « lecture » sans avancer** : aucun scan ne démarre, rien ne plante, le témoin dit « position inconnue ». → test en tâche 7.
2. **La fréquence d'échantillonnage change après le scan** (projet passé de 48 à 44,1 kHz) : le scan est gardé et ré-enregistré tel quel, rien n'est reconnu, le témoin invite à re-scanner. → tests en tâches 6 et 7.
3. **Un scan illisible dans le projet** (texte tronqué, abîmé, format d'une version future) : le plugin s'ouvre dans son mode, sans scan, sans planter ; ses autres réglages sont lus normalement. → tests en tâches 4 et 7.
4. **Blocs minuscules, vides ou énormes pendant le scan, et file qui déborde** (fil d'arrière-plan en retard) : aucune allocation, le passage en cours est abandonné proprement (jamais un passage à trous), le scan suivant est bon. → tests en tâches 5 et 7.
5. **Gestes en rafale pendant la lecture** — Scanner, Effacer, changement de mode, projet fermé en plein scan : rien ne plante, rien ne fuit, et un passage capté avant « Effacer » ne réapparaît jamais après. → tests en tâches 5 et 7.

## Décisions de conception (à lire avant toute tâche)

La conception laisse ces points au constructeur (sa section 11). Les voici tranchés.

**Position dans le morceau.** `scan::Transport { bool playing; bool hasPosition; std::int64_t position; }`, lu à chaque bloc dans `getPlayHead()->getPosition()` : `getIsPlaying()`, `getTimeInSamples()`, à défaut `getTimeInSeconds()` × fréquence, arrondi. L'échantillon `i` du bloc est à `position + i`. Une position négative vaut « pas de position ». Rien d'autre n'est demandé à l'hôte (ni points de boucle, ni tempo). Un décalage constant entre la position annoncée et le son reçu est sans effet tant qu'il est le même au scan et à la lecture ; c'est ce que l'essai dans Ableton doit apprendre.

**Empreinte.** Le temps du morceau est découpé en **sous-cellules** de `round (fréquence / 1000)` échantillons (1 ms) et en **cellules** de 10 sous-cellules (10 ms : 440 échantillons à 44,1 kHz, 480 à 48), calées sur la position absolue (sous-cellule `u = position / longueur`). Sur la somme mono après le gain d'entrée, par sous-cellule : `e = Σ x²` et `d = Σ (x[n] − x[n−1])²` ; une sous-cellule ne compte que si tous ses échantillons, et celui d'avant, sont arrivés à la suite. Une cellule additionne dix sous-cellules : `E`, `D`, sur `N` échantillons.
- `niveau` (un octet) : 0 si `10 log10 (E / N) < −96 dB` (silence), sinon `1 + round ((dB + 96) / 0,4)`, borné à 1…255.
- `pente` (un octet) : `round ((10 log10 (D / E) + 60) / 0,26)`, borné à 0…255 ; 0 dans le silence. Elle ne dépend pas du gain.
Le contour dessiné dans la bande est le niveau des cellules.

**Ce que disent les nettoyeurs** (`CleanerFindings`, appelé dans le traitement audio, temps comptés en échantillons d'entrée depuis le dernier `reset()`) :
- *Respirations* : chaque pas de 2 ms, une fois qu'on sait s'il était chanté : rang du pas, énergie, sifflement, « a une hauteur ». La décision elle-même sort de `BreathControl` vers un `BreathJudge` qui ne travaille que sur ces pas : le module s'en sert en direct, la digestion le rejoue.
- *Bouche* : chaque pointe qu'une Sensibilité assez haute prend pour un clic : premier et dernier échantillon effacés (plateau, hors bords arrondis), quantité, sous une note ou non, et **la Sensibilité la plus basse qui la retient** (trouvée par dichotomie sur les trois limites que Sensibilité règle, à 1/1000 près). La mesure se fait aux limites les plus larges ; le module décide ensuite avec la Sensibilité du moment, par les mêmes comparaisons qu'avant.
- *Anti-pop* : la force (0 à 1) d'un pop toutes les `round (fréquence / 1000)` positions, tant qu'un pop passe.
`getFindingsDelaySamples()` de chaque module : combien de temps après un instant il faut encore écouter pour que tout ce qui le concerne ait été dit (respirations : pas de recul + pas d'attente du chant + 2, en pas ; bouche : recul + plus longue pointe + 2, en cases, plus les bords ; pop : retard de vue + un intervalle). `SignalPath` donne le plus grand des trois (environ 165 ms).

**Ce que contient un scan.** Un `Scan` est immuable : une fréquence d'échantillonnage et des `Passage` rangés, sans chevauchement. Un passage commence sur une cellule et contient :
- ses cellules d'empreinte (`niveau`, `pente`) ;
- ses **respirations** : chaque suite de pas où au moins une Sensibilité trouve une respiration, avec par pas l'écart sous le chant et l'écart au-dessus de la pièce (un octet chacun, pas de 0,5 dB) et **onze poids** (un octet chacun) pour les Sensibilités 0, 10, … 100 % — entre deux, on interpole : le bouton reste progressif ;
- ses **clics** : premier et dernier échantillon, quantité (×255), sous une note ou non, Sensibilité la plus basse (en 1/250, arrondie au-dessus, 1 au moins) ;
- ses **pops** : départ et une force (×255) par intervalle ;
- ce qui s'apprend d'ordinaire en chemin : niveau du chant, bruit de la pièce (fin de la passe d'apprentissage), place des sifflantes.
Les positions à l'intérieur d'un passage sont en échantillons depuis son début (`std::int32_t` : 30 minutes tiennent à 192 kHz). Les choix faits à la main n'existent pas encore (5b).

**Format enregistré.** Binaire petit-boutiste — `"LVSC"`, numéro de format `1` (deux octets), fréquence (`double`), puis les passages champ par champ, les poids d'une respiration rangés Sensibilité par Sensibilité — compressé par `juce::GZIPCompressorOutputStream`, écrit en Base64 dans la propriété `scan` de l'état. Un numéro de format inconnu, un texte illisible ou incohérent : pas de scan. Le texte est calculé une fois, à la construction du `Scan` (jamais à l'enregistrement du projet).

**Capture.** Le traitement audio ne garde rien : il pousse des `Event` de 32 octets dans une file à un écrivain et un lecteur (65 536 places) — un par bloc (temps d'entrée, position, longueur, « à retenir », place des sifflantes, génération), un par cellule d'empreinte, et les trouvailles des nettoyeurs. La file reste ouverte `findingsDelay` après la fin d'une capture, pour les trouvailles en retard. File pleine : le passage en cours est abandonné.
Une capture a lieu quand : mode Scan, armé, temps réel, l'hôte joue et donne une position ≥ 0, et il reste de la place (30 minutes en tout). Elle s'arrête quand la lecture s'arrête (Scanner se désarme), quand on rappuie, ou à la limite.

**Digestion** (`TakeBuilder`, sur le fil d'arrière-plan). Une suite de blocs « à retenir » qui se suivent en temps d'entrée et en position forme une **portion** ; un saut (boucle), un arrêt, un `reset()` ou un changement de génération la ferme. Une portion fermée attend ses dernières trouvailles (`findingsDelay` de blocs, ou un `flush()` quand plus aucun bloc n'arrive depuis 250 ms), puis devient un passage :
- il va de la première cellule entière à la dernière dont toutes les trouvailles sont arrivées (si l'hôte a continué de tourner après la fin : jusqu'au bout ; sinon `findingsDelay` plus tôt) ; moins de 0,5 s : abandonné ;
- **respirations** : un `BreathJudge` neuf parcourt tous les pas de la portion à Sensibilité 50 % pour apprendre le niveau du chant et de la pièce ; puis, pour chacune des onze Sensibilités, une copie de ce juge, remise à zéro (ce qu'il a appris reste), reparcourt les pas et donne ses décisions. C'est ce que fait le Live à sa deuxième lecture : la première respiration est jugée en connaissant déjà la voix ;
- clics et pops : ceux qui tiennent en entier dans le passage.
Chaque passage est fondu dans le scan par `Scan::with()` : ce qui était connu sur cette étendue est remplacé, le reste est gardé (un passage ancien coupé en deux garde ses décisions de chaque côté ; un reste de moins de 0,5 s est abandonné ; une respiration coupée est raccourcie, un clic ou un pop coupé est abandonné).

**Mise en service.** `scan::Handover<Scan>` : les fils non audio publient un `std::shared_ptr<const Scan>` sous un verrou entre eux ; le traitement audio le prend par un `std::atomic<const Scan*>::exchange` et rend l'ancien par une petite file ; un scan n'est libéré que quand le traitement audio l'a rendu, et jamais par lui.

**Reconnaissance** (`Recognizer`, dans le traitement audio, mode Scan seulement). À chaque cellule entière de ce qui arrive, comparée à la cellule du scan à la même position :
- pas de cellule dans le scan : **hors scan** ;
- cellule du scan silencieuse : d'accord si ce qui arrive est silencieux ou sous −84 dB ;
- sinon : d'accord si ce qui arrive n'est pas silencieux, si `|pente − pente du scan| ≤ 2 dB`, si l'écart de niveau `g` est dans ±12 dB et à moins de 1,5 dB de la moyenne des huit derniers écarts d'accord de cette lecture (le premier fait foi).
Le verdict sur une cellule tombe 100 ms plus tard : **reconnue** si elle et les neuf suivantes sont d'accord (ce qui dépasse la fin du passage ne compte pas contre) et s'il n'y a eu aucun désaccord dans la seconde qui précède ; sinon **prise modifiée**. Un saut de position ou un arrêt commence une nouvelle lecture (plus de méfiance, plus de moyenne). En cas de doute, c'est non.
Ces 100 ms tiennent dans l'attente du son (155 ms) : en 5b, la même règle décidera avant que le son sorte.

**Décalage (ajout du constructeur, pour l'essai).** En permanence, le `Recognizer` cherche si la prise est **ailleurs** : pour chaque décalage de −500 à +500 ms par pas de 1 ms, il compare les cellules glissantes de ce qui arrive (dix sous-cellules finissant à chaque milliseconde) aux cellules du scan, sur la pente et sur la variation de niveau d'une cellule à la suivante (sans le gain). *Règle affinée à la tâche 6, les tests ayant décidé* (un clip se déplace d'un nombre quelconque d'échantillons, rarement d'un nombre entier de millisecondes ; et l'on travaille en boucle) : un **essai** n'a lieu que là où le niveau du scan bouge d'au moins 3,2 dB d'une cellule à la suivante ; il **réussit** si ce qui arrive a bougé d'autant à 1,6 dB près, avec la même pente à 2 dB près. Les compteurs s'estompent (× 0,875 par seconde entendue) au lieu de repartir de zéro. Toutes les secondes : un décalage « tient » s'il a au moins 24 essais (estompés) dont deux tiers de réussites ; le meilleur (la plus grande part de réussites ; à égalité, le plus petit décalage) est publié si tous ceux qui tiennent sont à ±2 ms de lui et s'il n'est pas nul (nul : la prise est à sa place) ; s'il y en a ailleurs : « inconnu ». Quand plus aucun ne tient, le décalage publié reste, sauf s'il a lui-même assez d'essais (alors il n'y est plus : « inconnu »). Un saut de position (`reset()`) garde ce que la recherche a appris — un saut ne déplace pas la prise ; l'arrêt de l'hôte ou un autre scan (`forget()`) efface tout. Le témoin dit alors « prise décalée de N ms » au lieu de « prise modifiée ». Rien n'est appliqué : c'est un renseignement, celui qui dira quoi faire en 5b si Ableton ne donne pas la même position au scan, en lecture et à l'export.

**Bilan d'export.** Pendant un rendu hors temps réel (`isNonRealtime()`) en mode Scan, les verdicts sont comptés ; un nouveau rendu (premier bloc hors temps réel après un bloc en temps réel, ou position qui recule) remet les comptes à zéro. Jamais enregistré.

**Témoin** (`scan::Status`, du plus prioritaire au moins) : `scanning` « scan en cours » ; `full` « scan plein (30 min) » (jusqu'au prochain Scanner ou Effacer) ; armé : `noPosition` « position inconnue » si l'hôte joue sans position, sinon `waiting` « en attente de la lecture… » ; `digesting` « analyse en cours » ; `otherRate` « scan fait à une autre fréquence : re-scanne » ; `noScan` « aucun scan » ; `stopped` « à l'arrêt » ; `noPosition` ; puis le dernier verdict : `recognised` « reconnue », `outside` « hors scan », `shifted` « prise décalée de N ms (plus tard | plus tôt) », `changed` « prise modifiée ». « À l'arrêt », « aucun scan », « position inconnue », « prise décalée », « scan plein » et « autre fréquence » s'ajoutent aux six textes de la conception.

**Fenêtre.** Le bouton de mode (112 × 26) se place dans le bandeau juste avant le menu des presets ; pour lui faire place, le code de fabrication s'affiche seul (« 0718dee », sans le mot « fabrication » — la notice parle déjà d'« un petit code »). En mode Scan la surface de dessin passe de 960 × 600 à **960 × 720** : la bande (120 de haut) s'insère sous le bandeau, les trois panneaux descendent d'autant sans changer de taille, et la fenêtre grandit en gardant sa largeur. La bande : une ligne de commande (titre « LA PRISE », `Scanner` / `Arrêter`, `Effacer` → `Effacer ?` pendant 3 s puis oubli au second clic, témoin, `−` `+`), le couloir (contour, plages et traits, tête de lecture), une ligne de texte (bilan d'export, ou invitation à re-scanner). Marques, toutes de la couleur du Nettoyage : **plage** pour une respiration, **trait coiffé d'un rond** pour un bruit de bouche, **trait coiffé d'un carré** pour un pop ; pleine quand le module, aux réglages du moment, lui enlève au moins 1 dB, estompée sinon. Échelle : 2,5 · 5 · **10** · 20 · 40 · … · 2560 s ; `−` élargit jusqu'au premier cran qui montre toute la prise (10 au moins), `+` resserre jusqu'à 2,5. Pendant la lecture la bande est centrée sur la position ; à l'arrêt elle se fait glisser à la souris ou à la molette.

**Ce que 5a ne fait pas.** Un clic sur une marque ne fait rien ; les modules n'appliquent rien du scan. Un scan fait avec 5a pourra devoir être refait en 5b (le format a un numéro pour cela) : la notice le dit.

Toutes les constantes ci-dessus sont des points de départ : les tests font foi. Une constante ajustée pendant la construction est notée dans cette section.

**Ajusté en route (les tests et les mesures ayant décidé).** Ce qui suit corrige les paragraphes ci-dessus là où ils diffèrent.

- *Empreinte* : les canaux sont **moyennés**, pas sommés — une piste mono donne les mêmes cellules dans une instance mono ou stéréo.
- *Format enregistré* : Base64 d'un en-tête (« LVSC », numéro de format, taille dépliée, taille compressée, somme de contrôle FNV-1a) suivi des octets compressés (zlib, niveau 9, chaque suite d'octets codée en différences) — un texte tronqué ou abîmé est refusé sans rien lire d'autre.
- *Digestion* : `flush()` après 250 ms **ou trois blocs de l'hôte**, le plus long des deux (un hôte à très gros blocs ne doit pas voir chaque bloc devenir un passage).
- *Scanner* : l'arrêt de l'hôte désarme seulement si quelque chose a été capté depuis l'appui ; un hôte qui dit « lecture » sans avancer n'est pas situé (« position inconnue »).
- *Témoin* : « analyse en cours » ne s'affiche que tant que l'hôte appelle encore ; le dernier verdict est gardé à travers un arrêt.
- *Bilan d'export* : « reconnue » est arrondie vers le bas (100 % seulement si tout l'est), une part non nulle n'est jamais affichée 0, les trois parts font 100 ; « modifiée » et « hors scan » ne s'écrivent que non nulles, le décalage sans son sens.
- *Coût* (contrainte des 15 %) : mesuré bloc par bloc, les trois variantes (Live, scan en cours, prise reconnue) à tour de rôle — les mesures par passage entier bougeaient de ±15 % sur la machine de fabrication ; ainsi le rapport est stable, autour de 1,01.
- *Bande* : quand toute la prise tient dans le couloir, la vue ne bouge pas et la tête de lecture se déplace ; sinon la vue suit, tête au milieu. À l'arrêt, la vue cadre la prise si elle tient. `−` élargit tant que le couloir montre moins que la prise (et moins de 10 s) ; `−`, `+` et `Effacer` sont grisés quand ils ne peuvent rien. Traits (bruit de bouche, pop) à 0,9 / 0,3 d'opacité, plages à 0,45 / 0,15. Ajoutés : l'échelle écrite entre `−` et `+`, la légende des trois marques sous le couloir, des bulles d'aide sur les boutons, une bande rouge sur ce qui est en train d'être scanné.
- *Essai `lavoix_render --scan`* : la phrase de démonstration et les voix d'essai sont des notes tenues ; leur niveau ne bouge qu'au début et à la fin, trop peu pour que la recherche de décalage se prononce en un passage — l'essai dit « décalage trouvé : aucun », et c'est juste. La recherche est prouvée par les tests des tâches 6 à 8, sur une prise qui a des mots.

## Fichiers

| Fichier | Rôle |
|---|---|
| `src/dsp/Findings.h` | `CleanerFindings` : ce que les nettoyeurs disent avoir trouvé |
| `src/dsp/BreathJudge.h/.cpp` | la décision « respiration ou non », pas par pas, sortie de `BreathControl` |
| `src/scan/Fingerprint.h/.cpp` | cellules, `Fingerprinter` |
| `src/scan/Scan.h/.cpp` | `Passage`, `Mark`, `Scan` : contenu, fusion, format |
| `src/scan/Capture.h/.cpp` | `Event`, `EventQueue`, `CaptureFormat`, `Recorder`, `TakeBuilder`, `Digester` |
| `src/scan/Recognizer.h/.cpp` | verdict par cellule, décalage |
| `src/scan/Handover.h` | passage de témoin sans verrou |
| `src/scan/Engine.h/.cpp` | tout ce qui précède, pour le processeur : armé, témoin, bilan |
| `src/ui/ModeSwitch.h/.cpp`, `src/ui/TakeStrip.h/.cpp` | bouton de mode, bande « LA PRISE » |
| `tests/support/FakeHost.h`, `tests/support/ScanBench.h` | faux hôte, bancs d'essai du scan |
| `tests/FingerprintTests.cpp`, `FindingsTests.cpp`, `ScanTests.cpp`, `CaptureTests.cpp`, `RecognizerTests.cpp`, `ScanModeTests.cpp`, `TakeStripTests.cpp` | un fichier de tests par tâche 2 à 8 |

Chaque fichier créé est ajouté à `CMakeLists.txt` ou `tests/CMakeLists.txt` dans la tâche qui le crée. Commandes : construire `cmake --build build --target lavoix_tests LaVoix_VST3 lavoix_render lavoix_snapshot` ; un groupe `xvfb-run -a build/tests/lavoix_tests "[étiquette]"` ; toute la suite `xvfb-run -a ctest --test-dir build --output-on-failure` (c'est la commande de fin de chaque tâche).

---

### Task 1 : queue annoncée, mode enregistré, bouton de mode

**Files:**
- Modify: `src/PluginProcessor.h`, `src/PluginProcessor.cpp`, `src/ui/HeaderBar.h`, `src/ui/HeaderBar.cpp`, `CMakeLists.txt`
- Create: `src/ui/ModeSwitch.h`, `src/ui/ModeSwitch.cpp`
- Test: `tests/ProcessorTests.cpp`, `tests/VoiceEffectsTests.cpp`, `tests/EditorTests.cpp`

**Interfaces:**
- Produces: `enum class LaVoixProcessor::Mode { live = 0, scan = 1 }` ; `Mode getMode() const noexcept` ; `void setMode (Mode)` (prévient l'hôte que le projet a changé, comme `setCleanerOn`) ; propriété d'état `mode` = `"live"` ou `"scan"`.
- Produces: `class ModeSwitch : public juce::Component` (ID `"modeSwitch"`), `explicit ModeSwitch (LaVoixProcessor&)`, `void refresh()`, `void choose (LaVoixProcessor::Mode)` (comme un clic sur cette moitié), `LaVoixProcessor::Mode getShownMode() const noexcept`, `static constexpr int preferredWidth = 112, preferredHeight = 26`.

- [ ] **Step 1 : tests qui échouent.** Dans `VoiceEffectsTests.cpp` :
  - « la queue annoncée couvre les copies du doubleur » : doubleur à Quantité 100, Désaccord 20, Largeur 100 ; une note tenue de 0,5 s puis 0,5 s de silence ; `dernier` = dernier échantillon de sortie au-dessus de −90 dBFS. `CHECK (processor.getTailLengthSeconds() > 0.0)` et `CHECK (dernier <= finDeLaNote + latence + (int) std::ceil (processor.getTailLengthSeconds() * rate))`.

  Dans `ProcessorTests.cpp` :
  - « plugin neuf : mode Live » ; « le mode est enregistré avec le projet » (Scan → état → nouveau processeur → Scan) ; « un projet sans mode, ou avec un mode inconnu, s'ouvre en Live » (état de l'étape 4 ; propriété `mode="autre"`) ; « changer de mode prévient l'hôte que le projet a changé » (même écouteur que le test du nettoyage) ; « le mode n'est pas un réglage : toujours 63 » (`processor.getParameters().size() == 63`).

  Dans `EditorTests.cpp` :
  - « le bouton de mode suit le plugin et le commande » : `require<ModeSwitch> (*editor, "modeSwitch")`, `choose (Mode::scan)` → `processor.getMode() == Mode::scan` ; `processor.setMode (Mode::live)` puis `pump()` → le bouton montre Live (`getShownMode()`).
  - « l'en-tête affiche le code de fabrication » devient : `label.getText() == code` (sans le mot).
  - « rien ne se chevauche dans le bandeau » : `"modeSwitch"` ajouté entre `"buildId"` et `"presetMenu"`.
- [ ] **Step 2 :** construire, lancer `"[processor]"`, `"[editor]"`, `"[effets]"`. Expected : les nouveaux échouent (pas de `Mode`, queue à 0, pas de `modeSwitch`).
- [ ] **Step 3 :** `getTailLengthSeconds()` rend `0.03`. `Mode` dans le processeur : un `std::atomic<int>`, lu et écrit dans l'état à côté de `preset`.
- [ ] **Step 4 :** `ModeSwitch` : deux moitiés « Live » et « Scan », dessinées comme le bouton Écoute/Verrou de l'autotune (fond `theme::inset`, moitié choisie remplie de `theme::text.withAlpha (0.16f)`, texte `theme::text` / `theme::textDim`, police `theme::font (12, true)`) ; `mouseUp` choisit la moitié cliquée. `HeaderBar` : le bouton se place à gauche du menu des presets avec 16 px d'écart ; `buildLabel` n'affiche plus que le code ; `HeaderBar::refresh()` rafraîchit le bouton.
- [ ] **Step 5 :** toute la suite. Expected : 100 % ; `bash /tmp/claude-0/s/115907286521/scratchpad/md5check.sh /home/user/lavoix/build popOn=0 breathOn=0 mouthOn=0` : cinq « identique ».
- [ ] **Step 6 : commit** « Add the Live / Scan mode and its switch, and report the doubler's tail ».

### Task 2 : l'empreinte

**Files:**
- Create: `src/scan/Fingerprint.h`, `src/scan/Fingerprint.cpp`, `tests/FingerprintTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces (namespace `scan`) :
  - `int subCellSamples (double sampleRate) noexcept` ; `inline constexpr int subCellsPerCell = 10` ; `int cellSamples (double sampleRate) noexcept`.
  - `struct Cell { std::uint8_t level = 0, tilt = 0; bool operator== (const Cell&) const noexcept; }` ; `float levelDbOf (Cell) noexcept` (−200 pour le silence) ; `float tiltDbOf (Cell) noexcept` ; `Cell packCell (double energy, double difference, int numSamples) noexcept`.
  - `class Fingerprinter` : `void prepare (double sampleRate)` ; `void reset() noexcept` ; `int getSubCellSamples() const noexcept` ; `int getCellSamples() const noexcept` ;
    `template <typename EachSubCell> void push (const float* const* channels, int numChannels, int numSamples, std::int64_t position, EachSubCell&& each) noexcept` — `each (std::int64_t subCell)` est appelé dès qu'une sous-cellule valable est complète ; une position qui ne suit pas la fin du bloc précédent, ou négative, fait repartir de rien ;
    `int getRunLength() const noexcept` (sous-cellules valables à la suite, jusqu'à la dernière) ; `bool hasCellEndingAt (std::int64_t subCell) const noexcept` ; `Cell cellEndingAt (std::int64_t subCell) const noexcept` (les dix sous-cellules finissant là, parmi les 1024 dernières).
  - Une cellule **calée** est celle qui finit à une sous-cellule `u` avec `u % 10 == 9` ; son rang est `u / 10`.

- [ ] **Step 1 : tests qui échouent** (`[fingerprint]`), sur `testing::makeTake()` :
  - « une cellule dure 10 ms aux fréquences usuelles » : `cellSamples` = 440, 480, 880, 960, 1760, 1920 pour 44,1 · 48 · 88,2 · 96 · 176,4 · 192 kHz.
  - « le même son au même endroit donne les mêmes cellules, d'où qu'on parte et quels que soient les blocs » : A depuis 0 par blocs de 512 ; B depuis 123 457 par blocs `{ 1, 37, 480, 2048, 0, 5 }` ; toute cellule calée de B existe dans A et lui est égale, et B les rend toutes à partir du rang 258 (la sous-cellule où tombe le départ n'a pas son échantillon d'avant : elle ne compte pas). Pour la même raison, la première cellule de A est celle de rang 1.
  - « 6 dB de plus : le niveau monte de 15 crans, la pente ne bouge pas » (gain 2 : `level` +15 ± 1, `tilt` ± 1, sur les cellules non silencieuses).
  - « un silence numérique : niveau 0 » ; « une position négative ne donne rien ».
  - « un saut de position : aucune cellule à cheval » : 1 s depuis 0 puis, sans arrêt, 1 s depuis 50 000 ; aucune cellule calée de rang 100 à 104 n'est rendue, celles d'après le saut sont égales à celles d'une lecture depuis 0.
  - « stéréo : la somme des deux canaux » (deux canaux identiques = mono).
  - « aucune allocation » (`testing::AllocationGuard` autour de `push`).
- [ ] **Step 2 :** construire, lancer `"[fingerprint]"`. Expected : ne compile pas (`scan::Fingerprinter` inconnu).
- [ ] **Step 3 :** écrire `Fingerprinter` : accumulateurs `double` par sous-cellule, anneau de 1024 `(e, d)` en `float`, rang de la première sous-cellule valable de la suite en cours.
- [ ] **Step 4 :** `"[fingerprint]"` : tout passe. Toute la suite : 100 %.
- [ ] **Step 5 : commit** « Add the fingerprint of the sound, cell by cell ».

### Task 3 : ce que les nettoyeurs trouvent

**Files:**
- Create: `src/dsp/Findings.h`, `src/dsp/BreathJudge.h`, `src/dsp/BreathJudge.cpp`, `tests/FindingsTests.cpp`
- Modify: `src/dsp/BreathControl.h/.cpp`, `src/dsp/MouthCleaner.h/.cpp`, `src/dsp/AntiPop.h/.cpp`, `src/dsp/SignalPath.h/.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces: `class CleanerFindings` (virtuelle pure, destructeur virtuel) :
  - `virtual void breathStep (std::int64_t step, float energy, float sibilance, bool pitched) noexcept = 0;`
  - `virtual void mouthSpike (std::int64_t firstSample, std::int64_t lastSample, float amount, float leastSensitivity, bool underVoice) noexcept = 0;`
  - `virtual void popStrength (std::int64_t time, float strength) noexcept = 0;`
- Produces: `class BreathJudge` (copiable) :
  - `struct Decision { float weight = 0, underVoice = 0, aboveRoom = 0; }` ;
  - `void prepare (double sampleRate, int stepSamples, int foresightSamples)` (oublie tout, y compris ce qui était appris) ; `void reset() noexcept` (oublie les pas, garde ce qui était appris) ; `void setSensitivity (float) noexcept` ;
  - `template <typename PitchedAt> void push (float energy, float sibilance, PitchedAt&& pitchedAt) noexcept` — `pitchedAt (std::int64_t step)` est demandé une fois par pas, quand son sort se décide (`getSortDelaySteps()` pas plus tard) ;
  - `std::int64_t getStepCount() const noexcept` ; `std::int64_t getDecidedUpTo() const noexcept` ; `Decision getDecision (std::int64_t step) const noexcept` (zéro hors de ce qui est décidé et encore en mémoire) ; `float getEnergy (std::int64_t step) const noexcept` ; `float getSibilance (std::int64_t step) const noexcept` ;
  - `int getSortDelaySteps() const noexcept` ; `int getDecisionDelaySteps() const noexcept` ; `bool isVoiceKnown() const noexcept` ; `float getVoiceDb() const noexcept` ; `float getRoomDb() const noexcept` ;
  - `static float dropFor (float amount) noexcept` (`100 × a × √a`) ; `static float reductionDb (const Decision&, float drop) noexcept` (ce que `BreathControl::knot` calculait).
- Produces, sur chacun des trois modules : `void setFindings (CleanerFindings*) noexcept` ; `int getFindingsDelaySamples() const noexcept`. `BreathControl` : `int getStepSamples() const noexcept`, `const BreathJudge& getJudge() const noexcept`. `AntiPop` : `int getPopInterval() const noexcept`. `MouthCleaner` (privé) : `struct Spike`, `bool measure (std::int64_t slot, const VoiceAnalyzer&, Spike&) const noexcept`, `bool takesForClick (const Spike&, float sensitivity) const noexcept`, `float leastSensitivityFor (const Spike&) const noexcept`.
- Produces, sur `SignalPath` : `void setFindings (CleanerFindings*) noexcept` ; `int getBreathStepSamples() const noexcept` ; `int getPopInterval() const noexcept` ; `int getFindingsDelaySamples() const noexcept` ; `float getSibilantFrequencyHz() const noexcept` ; `std::int64_t getInputTime() const noexcept`.

- [ ] **Step 1 :** sortir `BreathJudge` de `BreathControl` **sans changer un calcul** : les pas, `sort`, `decide`, ce qui s'apprend, la Sensibilité passent dans le juge ; `BreathControl` garde les filtres, l'accumulation par pas, `knot` (par `reductionDb`) et `process`. Construire, lancer `"[breath]"`, `"[cleaning]"` et les cinq rendus de référence. Expected : tout passe sans toucher à un test, cinq « identique ». **Commit** « Move the breath decision into a judge of its own ».
- [ ] **Step 2 : tests qui échouent** (`[findings]`), avec un `CleanerFindings` de test qui range tout, branché sur un module seul via `testing::runCleaner` :
  - « chaque pas de respiration est annoncé une fois, dans l'ordre » : rangs 0, 1, 2… sans trou ; leur nombre = pas entendus − `getSortDelaySteps()`.
  - « rejoué sur les pas annoncés, un juge neuf décide comme le module » : mêmes `prepare` et Sensibilité ; pour chaque pas décidé des deux côtés, `weight`, `underVoice`, `aboveRoom` égaux au bit (`juce::exactlyEqual`).
  - « bouche : les deux clics de la prise sont annoncés, et rien d'autre » : deux trouvailles, à 7,90 s et 8,70 s à 3 ms près ; celle à 7,90 `underVoice`, l'autre non.
  - « bouche : la Sensibilité annoncée est bien celle à partir de laquelle le module efface » : pour le clic seul, `L = leastSensitivity` ∈ ]0 ; 1] ; module réglé à `L + 0,02` : la sortie diffère de l'entrée autour de 8,70 s ; à `L − 0,02` (si > 0) : identique.
  - « bouche : Sensibilité à 0, les clics sont annoncés et rien n'est effacé ».
  - « anti-pop : la force du pop est annoncée pendant qu'il passe » : toutes les trouvailles entre 0,33 et 0,50 s, espacées de `getPopInterval()`, la plus forte > 0,5.
  - « sans personne à qui le dire, et avec : le son est le même » : `SignalPath` avec et sans `setFindings`, sorties identiques au bit sur la prise.
  - « aucune allocation pendant que les trouvailles sont annoncées ».
  - « le retard des trouvailles tient dans 200 ms à toutes les fréquences » : `getFindingsDelaySamples() < 0.2 × rate` de 44,1 à 192 kHz.
- [ ] **Step 3 :** lancer `"[findings]"`. Expected : ne compile pas (`setFindings` inconnu).
- [ ] **Step 4 :** `BreathControl::hear` annonce chaque pas trié. `MouthCleaner::examine` devient `measure` (aux limites les plus larges : la marche s'arrête à la limite de Sensibilité 100 %) puis `takesForClick (spike, sensibilité du moment)` ; quand quelqu'un écoute, chaque case est mesurée même à Sensibilité 0, et la pointe annoncée si `leastSensitivityFor` ≤ 1. `AntiPop::hear` annonce la force quand le temps est multiple de l'intervalle. `SignalPath::setFindings` transmet aux trois.
- [ ] **Step 5 :** `"[findings]"`, `"[mouth]"`, `"[antipop]"`, `"[breath]"`, `"[cleaning]"` : tout passe ; cinq rendus « identique » ; toute la suite : 100 %.
- [ ] **Step 6 : commit** « Let the cleaners tell what they find ».

### Task 4 : le scan — contenu, morceaux, format

**Files:**
- Create: `src/scan/Scan.h`, `src/scan/Scan.cpp`, `tests/ScanTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `scan::Cell`, `scan::cellSamples` (tâche 2) ; `BreathJudge::dropFor` (tâche 3).
- Produces (namespace `scan`, tous avec `operator==`) :
  - `inline constexpr int numSensitivities = 11;` `inline constexpr double maxScanSeconds = 1800.0;` `inline constexpr double shortestPassageSeconds = 0.5;`
  - `struct Click { std::int32_t first = 0, last = 0; std::uint8_t amount = 0, leastSensitivity = 0; bool underVoice = false; };`
  - `struct Pop { std::int32_t start = 0; std::vector<std::uint8_t> strengths; };`
  - `struct Breath { std::int32_t firstStep = 0; std::vector<std::uint8_t> underVoice, aboveRoom; std::array<std::vector<std::uint8_t>, numSensitivities> weight; };`
  - `struct Passage { std::int64_t firstCell = 0; std::vector<Cell> cells; std::int32_t stepSamples = 0, firstStepMiddle = 0, popInterval = 0; std::vector<Breath> breaths; std::vector<Click> clicks; std::vector<Pop> pops; float voiceDb = 0, roomDb = 0, sibilantHz = 0; bool voiceKnown = false; };` — le milieu du pas `i` est à `firstStepMiddle + i × stepSamples` échantillons du début du passage.
  - `enum class Kind { breath, click, pop };`
  - `struct Mark { Kind kind; std::int64_t start = 0, length = 0; std::array<std::uint8_t, numSensitivities> strength {}; float underVoiceDb = 0, aboveRoomDb = 0; std::uint8_t leastSensitivity = 0; };` — positions en échantillons du morceau. Respiration : `strength[i]` = plus grand poids à la Sensibilité `i`, écarts pris au pas le plus au-dessus de la pièce. Clic : `leastSensitivity`. Pop : `strength[0]` = plus grande force.
  - `struct CleanerSettings { bool popOn = true, breathOn = true, mouthOn = true; float popAmount = 0, breathAmount = 0, breathSensitivity = 0, mouthSensitivity = 0; };` (0 à 1)
  - `float reductionDb (const Mark&, const CleanerSettings&) noexcept` — ce que le module enlève au plus fort de la marque, 0 = laissée. Respiration : poids interpolé entre les deux Sensibilités voisines × `jlimit (0, 80, min (dropFor (Quantité) − underVoiceDb, aboveRoomDb))`. Clic : 30 si `mouthSensitivity > 0` et `ceil (mouthSensitivity × 250) ≥ leastSensitivity`. Pop : `24 × Quantité × force`. Module éteint : 0.
  - `class Scan` : `Scan()` (rien) ; `Scan (double sampleRate, std::vector<Passage> sortedApart)` ; `double getSampleRate() const noexcept` ; `int getCellSamples() const noexcept` ; `bool isEmpty() const noexcept` ; `const std::vector<Passage>& getPassages() const noexcept` ; `const std::vector<Mark>& getMarks() const noexcept` (dans l'ordre du morceau) ; `double getScannedSeconds() const noexcept` ; `std::int64_t getStart() const noexcept`, `getEnd() const noexcept` (échantillons du morceau ; 0 et 0 si vide) ; `bool cellAt (std::int64_t cell, Cell& found) const noexcept` (par dichotomie, sans allocation) ; `Scan with (double sampleRate, Passage fresh) const` (ce scan avec un passage de plus ; un scan d'une autre fréquence est remplacé par le seul nouveau passage) ; `const juce::String& toText() const noexcept` (vide pour un scan vide) ; `static bool fromText (const juce::String& text, Scan& into)`.

- [ ] **Step 1 : tests qui échouent** (`[scan]`), sur des passages fabriqués à la main (une fonction locale `passage (débutEnSecondes, duréeEnSecondes)` à 48 kHz : cellules de niveau croissant, une respiration de 0,3 s au milieu, un clic 1 s après le début, un pop 0,5 s avant la fin) :
  - « la cellule d'un endroit scanné se retrouve, ailleurs il n'y a rien » (dedans, avant, après, entre deux passages).
  - « un nouveau morceau s'ajoute aux autres » ; « re-scanner un passage remplace ce qui était connu là, et seulement là » : A = [0 ; 10 s[, B = [4 ; 6 s[ → trois passages [0 ; 4[, [4 ; 6[, [6 ; 10[ ; les marques de A hors de [4 ; 6[ gardent leur position au échantillon près ; les cellules de [4 ; 6[ sont celles de B.
  - « un reste de moins d'une demi-seconde est abandonné » (B = [0,3 ; 10 s[ sur A = [0 ; 10 s[ → un seul passage).
  - « une respiration coupée est raccourcie, un clic coupé est abandonné ».
  - « un scan d'une autre fréquence est remplacé par le nouveau passage ».
  - « les marques : une plage pour la respiration, un point pour le clic et le pop » (début, longueur, `strength`).
  - « ce que le module enlève à une marque » : respiration à 30 dB sous le chant et 20 dB au-dessus de la pièce, poids 255 partout : Quantité 100 % → 20 dB ; Quantité 30 % → 0 (plafond trop haut) ; module éteint → 0 ; poids 0 à 40 % et 255 à 50 % : Sensibilité 45 % → la moitié. Clic `leastSensitivity = 100` : Sensibilité 0,39 → 0 ; 0,40 → 30 ; 0 → 0. Pop de force 255 : Quantité 50 % → 12 dB.
  - « le texte du scan se relit à l'identique » (`fromText (toText())` : passages égaux).
  - « un texte abîmé ne donne aucun scan et ne plante pas » : chaîne vide, `"n'importe quoi"`, Base64 valide d'octets au hasard, le bon texte tronqué à chaque longueur multiple de 97, le bon binaire avec le numéro de format 2 : `fromText` rend `false` et laisse `into` tel quel.
  - « une minute de prise chargée pèse moins de 100 ko » : passage de 60 s fabriqué avec un générateur à graine fixe — niveaux et pentes au hasard, 30 respirations de 0,4 s aux écarts bruités (±3 dB d'un pas à l'autre) et aux poids en rampe, 60 clics, 10 pops de 100 forces — `toText().getNumBytesAsUTF8() < 100000`.
- [ ] **Step 2 :** lancer `"[scan]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire `Scan`. Le constructeur calcule les marques et le texte. Lecture du binaire : chaque longueur est vérifiée contre ce qui reste avant d'allouer ; passages non rangés ou qui se chevauchent : refusé.
- [ ] **Step 4 :** `"[scan]"` : tout passe. Toute la suite : 100 %.
- [ ] **Step 5 : commit** « Add the scan: what it holds, how pieces merge, how it is saved ».

### Task 5 : capture et digestion

**Files:**
- Create: `src/scan/Capture.h`, `src/scan/Capture.cpp`, `tests/support/ScanBench.h`, `tests/CaptureTests.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `CleanerFindings`, `BreathJudge`, `SignalPath::setFindings / getBreathStepSamples / getPopInterval / getFindingsDelaySamples / getForesightSamples / getSibilantFrequencyHz / getInputTime` (tâche 3) ; `Fingerprinter` (tâche 2) ; `Passage`, `Scan` (tâche 4).
- Produces (namespace `scan`) :
  - `struct Event { enum class Type : std::uint8_t { block, reset, lost, cell, breathStep, mouthSpike, popStrength }; … }` : 32 octets, sans constructeur ; champs `type`, `flag`, `small` (16 bits), `count` (32 bits), `time`, `other` (64 bits), `a`, `b` (`float`). `block` : `time` temps d'entrée, `other` position, `count` longueur, `flag` « à retenir », `a` place des sifflantes, `small` génération (16 bits de poids faible) ; `reset` : le chemin repart de zéro, ce qui est ouvert se ferme tel quel ; `lost` : des événements ont été perdus, ce qui est ouvert est abandonné ; `cell` : `time` rang, `small` niveau et pente ; `breathStep` : `time` rang du pas, `a` énergie, `b` sifflement, `flag` hauteur ; `mouthSpike` : `time` et `other` premier et dernier échantillon, `a` quantité, `b` Sensibilité, `flag` sous une note ; `popStrength` : `time`, `a` force.
  - `class EventQueue` : `explicit EventQueue (int capacity = 1 << 16)` ; `bool push (const Event&) noexcept` (faux si pleine) ; `int pop (Event* into, int most) noexcept` ; `int getNumWaiting() const noexcept`.
  - `struct CaptureFormat { double sampleRate = 0; int stepSamples = 0, foresightSamples = 0, popInterval = 0, findingsDelay = 0; };`
  - `class Recorder final : public CleanerFindings` (côté audio) : `explicit Recorder (EventQueue&)` ; `void prepare (const CaptureFormat&)` ; `void block (std::int64_t inputTime, int numSamples, std::int64_t position, bool capture, float sibilantHz, std::uint32_t generation) noexcept` (avant que le chemin travaille le bloc ; pousse un événement tant que `capture`, puis encore `findingsDelay` échantillons) ; `void cell (std::int64_t cellIndex, Cell) noexcept` (retenue seulement pendant une capture) ; `void pathWasReset() noexcept` ; `bool isOpen() const noexcept` ; `bool takeOverflow() noexcept` (vrai une fois après un débordement). Dès qu'un événement ne tient pas, plus rien n'est poussé ; au début du premier bloc où il y a de nouveau de la place, un `lost` part d'abord, puis tout reprend.
  - `struct Finished { Passage passage; std::uint32_t generation = 0; };`
  - `class TakeBuilder` : `explicit TakeBuilder (const CaptureFormat&)` ; `void push (const Event&)` ; `void flush()` ; `std::vector<Finished> takeFinished()` ; `bool isBusy() const noexcept`.
  - `class Digester : private juce::Thread` : `Digester (EventQueue&, std::function<void (Finished)> publish)` ; `~Digester()` (arrête le fil) ; `void setFormat (const CaptureFormat&)` (quand rien n'est en cours) ; `void wake()` ; `bool isBusy() const noexcept` ; `bool waitUntilIdle (int timeoutMs)` (fait un `flush`, attend que tout soit publié).
- Produces (tests, namespace `testing`, dans `ScanBench.h`) :
  - `struct Play { std::int64_t from = 0, to = 0; };`
  - `struct ScanRig` : `explicit ScanRig (double sampleRate = 48000.0, int queueCapacity = 1 << 16)` ; `void feed (const juce::AudioBuffer<float>& song, std::int64_t position, int numSamples, bool hostPlays, bool drain = true)` (un bloc : `song[position, position + numSamples[`, du silence au-delà ou si l'hôte ne joue pas ; capture quand il joue) ; `void drain()` ; `void flush()` ; membres publics `scan::CaptureFormat format; SignalPath path; scan::Fingerprinter fingerprinter; scan::EventQueue queue; scan::Recorder recorder; scan::TakeBuilder builder; std::vector<scan::Finished> finished; std::uint32_t generation = 0;`.
  - `struct BenchScan { scan::CaptureFormat format; scan::Scan scan; std::vector<scan::Passage> passages; };`
  - `BenchScan scanSong (const juce::AudioBuffer<float>& song, const std::vector<Play>& plays, bool hostStopsBetween = true, bool hostKeepsRunningAfter = true, double sampleRate = 48000.0, const std::vector<int>& blocks = { 512 }, int queueCapacity = 1 << 16)` — un `ScanRig`, sans fil : chaque lecture joue `song[from, to[` (du silence au-delà) à ces positions ; entre deux, 0,3 s d'hôte arrêté (silence, pas de capture) si `hostStopsBetween`, sinon un saut ; la file est vidée dans le `TakeBuilder` après chaque bloc ; à la fin, 0,3 s d'hôte arrêté si `hostKeepsRunningAfter`, puis `flush()`. Les passages finis sont fondus dans `scan` dans l'ordre.
  - `const scan::Mark* markNear (const scan::Scan&, scan::Kind, double seconds, double withinSeconds)`.

- [ ] **Step 1 : tests qui échouent** (`[capture]`) :
  - « la file rend les événements dans l'ordre, et refuse quand elle est pleine ».
  - « la prise de démonstration : un pop, une respiration, deux bruits de bouche, chacun à sa place » : `scanSong (makeTake().sound, { { 0, fin } })` → un passage commençant à la cellule 1 (la toute première n'a pas d'échantillon avant elle) ; pop entre 0,33 et 0,42 s ; respiration : début à 6,70 s ± 0,04, fin à 7,10 s ± 0,06, `strength[5] > 0` ; clics à 7,90 et 8,70 s ± 0,003.
  - « dès le premier instant : une respiration avant le premier mot est trouvée » : morceau = pièce à −80 dB, `breathUnderTheVoice (0.4)` à 0,5 s, phrase de démonstration à 1,2 s ; respiration près de 0,5 s avec `strength[5] ≥ 200` et `reductionDb` ≥ 20 dB à Quantité 100 % / Sensibilité 50 %. (Référence : un `BreathControl` seul, en direct, sur le même morceau, ne baisse rien avant 1,2 s.)
  - « un bruit de fond présent dès le début n'est pas pris pour une respiration » : pièce à −50 dB pendant 2 s puis la phrase par-dessus ; aucune respiration avant 2 s avec `strength[i] > 0` pour `i ≤ 5`.
  - « plus la Sensibilité est haute, plus on trouve » : pour la respiration de la prise, `strength[i]` ne décroît jamais avec `i` ; pour ses clics, `leastSensitivity` > 0.
  - « par morceaux : deux lectures séparées, deux passages » (`{ {0, 3 s}, {5 s, 9 s} }`) ; « re-scanner le milieu ne touche pas au reste » (`{ {0, fin}, {6 s, 8 s} }` : la marque du pop inchangée, une seule respiration).
  - « en boucle, la dernière passe compte et le passage va jusqu'au point de bouclage » : `{ {6 s, 8 s} ×3 }`, `hostStopsBetween = false` → un passage de 6 s à 8 s à deux cellules près, une respiration.
  - « l'hôte s'arrête net : le passage finit un peu avant, rien n'est inventé » (`hostKeepsRunningAfter = false`) : fin entre `to − findingsDelay − 2 cellules` et `to − findingsDelay`. « l'hôte continue après l'arrêt : le passage va jusqu'au bout ».
  - « moins d'une demi-seconde de lecture : rien n'est retenu ».
  - « le résultat ne dépend pas de la taille des blocs » : blocs `{ 1, 64, 4096, 0, 333 }` contre `{ 512 }` : mêmes cellules, mêmes marques (au échantillon près).
  - « la file déborde : ce qui était en cours est abandonné en entier, la suite est bonne » : `ScanRig (48000, 256)` ; 2 s de lecture depuis 0 sans vider la file (`drain = false`) → `recorder.takeOverflow()` ; puis la lecture continue 4 s en vidant, arrêt, `flush()` → un seul passage, qui commence après 2 s, aux cellules toutes présentes et égales à celles d'un scan sans débordement.
  - « à 44,1 et à 96 kHz : un passage, des cellules partout » (`scanSong (…, sampleRate)` sur la prise : un passage, autant de cellules que la durée en compte à deux près).
  - « une génération plus ancienne ressort avec son numéro » (`Finished::generation`).
  - « aucune allocation côté audio pendant la capture » (`AllocationGuard` autour de `Recorder::block`, des trouvailles et de `cell`).
  - « cinq minutes de prise se digèrent en moins de cinq secondes » (`#ifdef NDEBUG` ; la prise répétée 32 fois ; le temps passé dans `TakeBuilder` est mesuré et affiché).
  - « le fil d'arrière-plan publie tout seul » : des événements poussés depuis le test, `wake()`, `waitUntilIdle (5000)` → `publish` appelé une fois, avec le même passage que le `TakeBuilder` seul.
- [ ] **Step 2 :** lancer `"[capture]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire `EventQueue` (sur `juce::AbstractFifo`), `Recorder`, `TakeBuilder` (règles de la section « Digestion »), `Digester` (boucle : vide la file par paquets de 256, publie ce qui est fini ; dort 20 ms quand elle est vide ; `flush` après 250 ms sans événement de bloc ; attend sans limite quand rien n'est ouvert, jusqu'à `wake()`).
- [ ] **Step 4 :** `"[capture]"` : tout passe. Toute la suite : 100 %.
- [ ] **Step 5 : commit** « Capture what the cleaners find and digest it into passages ».

### Task 6 : reconnaître la prise

**Files:**
- Create: `src/scan/Recognizer.h`, `src/scan/Recognizer.cpp`, `tests/RecognizerTests.cpp`
- Modify: `tests/support/ScanBench.h`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `Fingerprinter` (tâche 2), `Scan::cellAt`, `Scan::getSampleRate` (tâche 4).
- Produces (namespace `scan`) :
  - `enum class Verdict : std::uint8_t { none, outside, recognised, changed };`
  - `class Recognizer` : `void prepare (double sampleRate)` ; `void reset() noexcept` (une nouvelle lecture après un saut : la recherche du décalage garde ce qu'elle a appris) ; `void forget() noexcept` (l'hôte s'est arrêté, ou le scan a changé : tout repart de zéro) ; `struct Judged { Verdict verdict = Verdict::none; std::int64_t cell = 0; };` ; `Judged push (const Fingerprinter&, std::int64_t subCell, const Scan& scan) noexcept` (à appeler pour chaque sous-cellule complète ; rend le verdict qui vient de tomber, s'il y en a un ; un scan vide ou d'une autre fréquence : `none`) ; `bool isShiftKnown() const noexcept` ; `int getShiftSamples() const noexcept` (positif : le son arrive plus tard qu'au scan).
  - Constantes publiques : `lookAheadCells = 10`, `distrustCells = 100`, `tiltToleranceDb = 2.0f`, `levelToleranceDb = 1.5f`, `largestGainDb = 12.0f`, `quietDb = -84.0f`, `largestShiftSubCells = 500`.
- Produces (tests, `ScanBench.h`) :
  - `scan::Scan fingerprintOnly (const juce::AudioBuffer<float>& song, std::int64_t from, std::int64_t to, double sampleRate = 48000.0)` (un passage qui n'a que ses cellules) ;
  - `struct Heard { int recognised = 0, changed = 0, outside = 0; std::vector<std::pair<std::int64_t, scan::Verdict>> cells; bool shiftKnown = false; int shiftSamples = 0; double share() const; };`
  - `Heard recognise (const scan::Scan&, const juce::AudioBuffer<float>& song, const std::vector<Play>& plays, double sampleRate = 48000.0, const std::vector<int>& blocks = { 512 })` (un saut entre deux lectures : `Recognizer::reset()`).

- [ ] **Step 1 : tests qui échouent** (`[recognizer]`), scan = `fingerprintOnly` de la prise entière :
  - « la même prise au même endroit est reconnue » : `share() ≥ 0.99`, `changed == 0`.
  - « partie du milieu, la prise est reconnue dès sa première cellule entière » (depuis 3,21 s : le premier verdict porte sur la première cellule calée entendue, et c'est `recognised`).
  - « 6 dB de plus, 6 dB de moins : reconnue » (`share() ≥ 0.99`).
  - « plus de 12 dB d'écart : dans le doute, non » (+15 dB : `recognised == 0`).
  - « une autre prise au même endroit n'est pas reconnue » (`heldNote` de trois notes différentes aux mêmes positions : `share() ≤ 0.05`).
  - « la même prise décalée de 50 ms n'est pas reconnue, et le décalage est trouvé » : `share() < 0.4` ; `shiftKnown` ; `shiftSamples` = 2400 ± 48. De même à −50 ms, et à 512 échantillons (± 48).
  - « un son tenu, décalé : pas de faux décalage » (une note de synthèse de 3 s parfaitement stable, décalée de 50 ms : `shiftKnown` est faux).
  - « un silence à la place du son : non » (`recognised == 0` là où la prise chante ; le scan de la pièce à −80 dB n'est pas « silencieux »).
  - « là où rien n'a été scanné : hors scan » ; « une boucle : reconnue des deux côtés du saut » (`{ {6 s, 8 s}, {6 s, 8 s} }`).
  - « un scan fait à une autre fréquence ne reconnaît rien » (scan à 44,1 kHz, lecture à 48 : aucun verdict).
  - « à 44,1 et à 96 kHz la prise est reconnue comme à 48 » (scan et lecture à la même fréquence : `share() ≥ 0.99`).
  - « aucune allocation ».
- [ ] **Step 2 :** lancer `"[recognizer]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire `Recognizer` (règles des sections « Reconnaissance » et « Décalage » ; compteurs de décalage en `float`, 1001 cases).
- [ ] **Step 4 :** `"[recognizer]"` : tout passe. Si « décalée de 50 ms » dépasse 0,4 sur la voix de synthèse, allonger `distrustCells` et le noter dans « Décisions de conception ». Toute la suite : 100 %.
- [ ] **Step 5 : commit** « Recognise a scanned take, or say how far it has moved ».

### Task 7 : le scan dans le plugin

**Files:**
- Create: `src/scan/Handover.h`, `src/scan/Engine.h`, `src/scan/Engine.cpp`, `tests/support/FakeHost.h`, `tests/ScanModeTests.cpp`
- Modify: `src/PluginProcessor.h`, `src/PluginProcessor.cpp`, `tests/support/ScanBench.h`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: tout ce que produisent les tâches 1 à 6.
- Produces (namespace `scan`) :
  - `template <typename Object> class Handover` : `Handover()` (part d'un `Object` vide) ; `std::shared_ptr<const Object> latest() const` ; `template <typename Change> void change (Change&& makeNext)` (`makeNext (const Object&)` rend le suivant, ou nul pour ne rien changer ; un seul à la fois) ; `const Object& read() noexcept` (traitement audio seulement).
  - `struct Transport { bool playing = false, hasPosition = false; std::int64_t position = 0; };`
  - `enum class Status { noScan, waiting, scanning, digesting, stopped, recognised, outside, changed, shifted, noPosition, otherRate, full };`
  - `struct Summary { bool known = false; int recognised = 0, changed = 0, outside = 0; bool shiftKnown = false; int shiftMs = 0; };` (pour cent de ce qui a été rendu)
  - `class Engine` :
    - hors traitement audio : `void prepare (double sampleRate, const CaptureFormat&)` ; `void setScanMode (bool)` (le quitter désarme) ; `bool isArmed() const noexcept` ; `void setArmed (bool)` ; `void erase()` (désarme, change de génération, publie un scan vide) ; `std::shared_ptr<const Scan> getScan() const` ; `void setScan (Scan loaded)` ; `Status getStatus() const noexcept` ; `int getShiftMs() const noexcept` ; `Summary getExportSummary() const noexcept` ; `bool isPlaying() const noexcept` ; `std::int64_t getPlayPosition() const noexcept` (−1 : inconnue) ; `std::vector<std::pair<std::int64_t, std::int64_t>> getChangedSpans() const` (échantillons du morceau où la prise n'a pas été reconnue depuis le dernier changement du scan) ; `void tick()` (20 fois par seconde : verdicts rangés, lecture arrêtée constatée quand plus aucun bloc n'arrive) ; `bool waitForDigestion (int timeoutMs)`.
    - traitement audio : `CleanerFindings& getFindings() noexcept` ; `void pathWasReset() noexcept` ; `void process (const float* const* channels, int numChannels, int numSamples, std::int64_t inputTime, const Transport&, bool realtime, float sibilantHz) noexcept` (avant `SignalPath::process`).
- Produces (processeur) : `scan::Engine& getScanEngine() noexcept` ; `double getStripSeconds() const noexcept` ; `void setStripSeconds (double)` (borné à 2,5 … 2560 ; défaut 10 ; propriété d'état `stripSeconds`) ; propriété d'état `scan`.
- Produces (tests) : `struct testing::FakeHost : juce::AudioPlayHead` (`std::int64_t position = 0; bool playing = false, givesPosition = true;`) ; dans `ScanBench.h` : `juce::AudioBuffer<float> play (LaVoixProcessor&, FakeHost&, const juce::AudioBuffer<float>& song, Play, const std::vector<int>& blocks = { 512 })` (sortie du plugin pour ce morceau joué à ces positions) ; `void idle (LaVoixProcessor&, FakeHost&, double seconds)` (hôte arrêté, silence) ; `bool scanWithPlugin (LaVoixProcessor&, FakeHost&, const juce::AudioBuffer<float>& song, Play)` (mode Scan, Scanner, lecture, 0,3 s d'arrêt, `waitForDigestion (20000)`).

- [ ] **Step 1 : tests qui échouent** — `Handover` (`[handover]`) :
  - « le lecteur voit le dernier publié » ; « un objet n'est libéré qu'une fois rendu par le lecteur » (compteur d'instances vivantes : publier B pendant que le lecteur tient A ne libère pas A ; après `read()` puis une publication, A est libéré) ; « publier sans lecteur ne fuit pas » ; « mille publications pendant qu'un fil lit sans arrêt » (aucun plantage, le dernier lu est le dernier publié).

  Le plugin (`[scanmode]`), prise de démonstration, faux hôte :
  - « armé, rien ne se passe tant que l'hôte ne joue pas » (`waiting`, scan vide) ; « la lecture démarre le scan, son arrêt le termine et désarme » (`scanning` pendant ; après digestion : un passage, non armé, `stopped`) ; « rappuyer sur Scanner arrête le scan en pleine lecture ».
  - « le scan du plugin est celui du banc » : mêmes marques que `scanSong` sur la même lecture.
  - « le son ne change pas » : la prise jouée en Live ; en Scan armé (pendant le scan) ; en Scan avec la prise reconnue ; en Scan sur une prise modifiée ; et en changeant de mode tous les 50 blocs — toutes identiques au bit à celle du Live.
  - « la latence annoncée ne change jamais » (les deux modes, pendant le scan, pendant la digestion).
  - « un export ne scanne jamais » (`setNonRealtime (true)`, armé, lecture : scan vide).
  - « en Live le scan est gardé et ignoré » (aucun verdict, `getScan()` inchangé, enregistré avec le projet).
  - « le témoin suit ce qui se passe » : `noScan` → Scanner : `waiting` → lecture : `scanning` → fin : `stopped` → lecture de la prise : `recognised` → lecture au-delà : `outside` → autre morceau au même endroit : `changed` → prise retardée de 50 ms : `shifted`, `getShiftMs() == 50` → arrêt : `stopped`.
  - « les passages non reconnus sont retenus pour la bande » : après la lecture d'un autre morceau entre 2 et 4 s et un `tick()`, `getChangedSpans()` couvre de 2 à 4 s à 0,2 s près ; un nouveau scan de cet endroit les efface.
  - « bilan d'export : 100 % sur la prise scannée » (`recognised == 100`) ; « prise déplacée de 50 ms : le bilan dit non, et de combien » (`recognised < 40`, `shiftMs == 50`) ; « une lecture ordinaire ne touche pas au bilan » ; « un nouvel export repart de zéro ».
  - « le mode, le scan et l'échelle de la bande sont enregistrés avec le projet » (nouveau processeur : mêmes passages, Scan, 20 s) ; « ni l'état armé ni le bilan ne sont enregistrés » ; « un projet d'avant s'ouvre en Live, sans scan ».
  - « la prise scannée pèse moins de 100 ko par minute dans le projet » : `(taille avec scan − taille sans) × 60 / durée < 100000`.
  - « vingt minutes tiennent ; à trente le plugin le dit et n'efface rien » : `setScan` d'un scan fabriqué de 29 min 58 s ; Scanner, 10 s de lecture ailleurs → `full`, `getScannedSeconds() ≤ 1801`, les anciens passages intacts.
  - « Effacer oublie tout » ; **Review Focus 5** : « un passage capté avant Effacer ne revient pas » (Effacer aussitôt la lecture arrêtée, avant la digestion ; après `waitForDigestion` : scan vide) ; « Scanner, mode et Effacer en rafale pendant la lecture : rien ne plante » (100 gestes entre les blocs) ; « le plugin détruit en plein scan » (aucune fuite, aucun plantage).
  - **Review Focus 1** : « l'hôte ne donne pas la position : aucun scan, le témoin le dit » (`givesPosition = false` → `noPosition`) ; « positions négatives : rien n'est scanné » ; « l'hôte dit lecture sans avancer : rien n'est scanné, rien ne plante ».
  - **Review Focus 2** : « la fréquence a changé depuis le scan » : scan à 48 kHz, `prepare` à 44,1 kHz → `otherRate`, aucun verdict `recognised` ; l'état ré-enregistré contient le même scan.
  - **Review Focus 3** : « un scan illisible dans le projet : le plugin s'ouvre sans scan, le reste est lu » (propriété `scan` tronquée : mode Scan lu, `breathSens` lu, scan vide).
  - **Review Focus 4** : « blocs de 1, 0 et 8192 échantillons pendant le scan : le même scan » ; « aucune allocation pendant le scan, la comparaison, et au bloc où un scan arrive » (`AllocationGuard` autour de `processBlock` ; le scan est publié entre deux blocs).
  - « scanner et comparer ne coûtent pas plus que le Live » (`#ifdef NDEBUG` ; 20 s de prise, meilleur de trois : scan en cours `< 1.15 ×` Live ; prise reconnue `< 1.15 ×` Live).
- [ ] **Step 2 :** lancer `"[handover]"` et `"[scanmode]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire `Handover`, puis `Engine` : un `Fingerprinter`, un `Recognizer`, un `Recorder`, une `EventQueue`, un `Digester`, un `Handover<Scan>`, une seconde `EventQueue` (4096) pour les verdicts vers `tick()`. `process` : lit le scan (`read()`), décide « à retenir », appelle `Recorder::block`, pousse le son dans le `Fingerprinter` quand l'hôte joue avec une position (sinon `reset()` du `Fingerprinter` et `forget()` du `Recognizer` ; un saut de position en pleine lecture : `reset()` du `Recognizer` ; un autre scan : `forget()`), donne chaque cellule calée au `Recorder` et chaque sous-cellule au `Recognizer` (mode Scan seulement). La publication d'un passage ignore une génération dépassée. « Il reste de la place » : les échantillons captés depuis Scanner restent sous `maxScanSeconds` moins ce que le scan contenait à ce moment-là ; au-delà la capture s'arrête, Scanner se désarme et le témoin passe à `full`. `prepare` désarme, fait finir la digestion en cours (2 s au plus) puis donne le nouveau format. `digesting` = le `Digester` est occupé ou le `Recorder` encore ouvert.
- [ ] **Step 4 :** processeur : `signalPath.setFindings (&scanEngine.getFindings())` au constructeur ; `scanEngine.prepare` dans `prepareToPlay` ; `pathWasReset` dans `reset()` ; `scanEngine.process (…)` juste après le gain d'entrée, avec `clock`, le `Transport` lu dans `getPlayHead()`, `! isNonRealtime()` ; `scanEngine.tick()` dans `timerCallback()` ; `setMode` appelle `setScanMode` ; l'état lit et écrit `scan` et `stripSeconds`, et désarme au chargement.
- [ ] **Step 5 :** `"[handover]"`, `"[scanmode]"` : tout passe ; cinq rendus « identique » ; toute la suite : 100 % ; `xvfb-run -a /tmp/claude-0/s/115907286521/scratchpad/pluginval/pluginval --strictness-level 10 --validate-in-process --validate build/LaVoix_artefacts/Release/VST3/LaVoix.vst3` : SUCCESS.
- [ ] **Step 6 : commit** « Scan a take from the plugin, and tell whether it is recognised ».

### Task 8 : la bande « LA PRISE »

**Files:**
- Create: `src/ui/TakeStrip.h`, `src/ui/TakeStrip.cpp`, `tests/TakeStripTests.cpp`
- Modify: `src/PluginEditor.h`, `src/PluginEditor.cpp`, `src/ui/Theme.h`, `tools/Snapshot.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `LaVoixProcessor::getMode / getScanEngine / getStripSeconds / setStripSeconds / isCleanerOn / getBreathSensitivity`, paramètres `popAmount`, `breathAmount`, `mouthSens` ; `scan::Engine`, `scan::Scan::getMarks`, `scan::reductionDb`, `scan::Status`, `scan::Summary`.
- Produces: `theme::scanHeight = 720` ; `theme::stripHeight = 120`.
- Produces: `class TakeStrip : public juce::Component, public juce::TooltipClient` (ID `"takeStrip"`) :
  - `explicit TakeStrip (LaVoixProcessor&)` ; `void refresh()` (30 fois par seconde) ;
  - enfants : `juce::TextButton` d'ID `"scanButton"`, `"eraseButton"`, `"zoomOut"`, `"zoomIn"` ; `juce::Label` d'ID `"scanStatus"` et `"scanSummary"` ; le couloir d'ID `"takeLane"` ;
  - pour les tests : `juce::String getStatusText() const` ; `juce::String getSummaryText() const` ; `juce::String getHintText() const` (texte au milieu du couloir, vide s'il y a une prise) ; `struct ShownMark { scan::Kind kind; float left = 0, right = 0; bool full = false; };` ; `std::vector<ShownMark> getShownMarks() const` (dans le couloir, en pixels de la surface de dessin) ; `juce::String describeAt (float x) const` (la bulle) ; `double getViewStartSeconds() const` ; `double getViewSeconds() const` ; `float getPlayheadX() const` (−1 si hors vue) ; `void scrollBy (double seconds)` ; `static constexpr int eraseConfirmMs = 3000`.
- Textes exacts : ceux de la section « Témoin » ; couloir vide : « Appuie sur Scanner, puis lance la lecture » ; bilan : « Dernier export : prise reconnue à 100 % », suivi s'il y a lieu de « (modifiée : 12 %, hors scan : 3 %) » et de « — décalée de 50 ms » ; sinon, quand la vue contient un passage non reconnu : « Prise modifiée ici : re-scanne ce passage » ; bulles : « Respiration — retirée », « Respiration — laissée », « Bruit de bouche — retiré », « Bruit de bouche — laissé », « Pop — atténué », « Pop — laissé ».

- [ ] **Step 1 : tests qui échouent** (`[strip]`), fenêtre ouverte, faux hôte, prise scannée par `scanWithPlugin` :
  - « en Live la bande est cachée et la fenêtre garde ses proportions ; en Scan elle apparaît et la fenêtre grandit d'autant » : Live : 960 × 600, `takeStrip` invisible ; Scan : 960 × 720, la bande visible entre le bandeau et les colonnes, le panneau Nettoyage de la même taille et 120 plus bas ; retour en Live : 960 × 600.
  - « la largeur choisie est gardée d'un mode à l'autre » (1200 de large : 1200 × 750 en Live, 1200 × 900 en Scan).
  - « sans scan, la bande dit quoi faire » (`getHintText()`, témoin « aucun scan »).
  - « Scanner arme, et le dit » (bouton « Arrêter », témoin « en attente de la lecture… ») ; « pendant la lecture : scan en cours » ; « ensuite : la prise est là » (`getHintText()` vide).
  - « chaque bruit a sa marque, à sa place » : `−` jusqu'à voir toute la prise (10 s) ; une plage dont les bords sont à `(6,70 − début) / durée × largeur` et `(7,10 − début) / durée × largeur` à 6 px près ; deux traits de bouche à 7,90 et 8,70 s et un trait de pop à 0,34 s, à 2 px près ; toutes pleines aux réglages d'origine.
  - « les marques suivent les réglages » : Respirations éteint → la plage s'estompe ; Sensibilité de la bouche à 0 → les deux traits s'estompent ; Quantité de l'anti-pop à 0 → son trait s'estompe.
  - « la bulle dit ce que c'est et ce qui lui arrive » (`describeAt` au milieu de la plage : « Respiration — retirée » ; Respirations éteint : « Respiration — laissée » ; ailleurs : vide).
  - « Effacer demande confirmation » : un clic → « Effacer ? », la prise est toujours là ; second clic → scan vide, bouton « Effacer ». Sans second clic, le bouton redevient « Effacer » (`pumpUntil`, `eraseConfirmMs`).
  - « + resserre, − élargit jusqu'à voir toute la prise, et l'échelle est gardée » : 10 → `+` 5 → `+` 2,5 → `+` 2,5 ; `−` jusqu'à 10 puis reste à 10 (prise de 9,5 s) ; avec un scan de 30 s : 10 → 20 → 40 → 40 ; `processor.getStripSeconds()` suit.
  - « pendant la lecture la bande suit, à l'arrêt elle défile » : en lecture, `getPlayheadX()` au milieu du couloir à 2 px près ; à l'arrêt `scrollBy (2.0)` déplace `getViewStartSeconds()` de 2 s ; la lecture suivante recentre.
  - « le témoin dit si la prise est reconnue » (« reconnue », puis « prise modifiée » sur un autre morceau, avec « Prise modifiée ici : re-scanne ce passage » sous le couloir).
  - « le bilan d'export s'affiche sous la prise » (« Dernier export : prise reconnue à 100 % »).
  - « rien ne se chevauche dans la bande » à 720, 960 et 1440 px de large, témoin au texte le plus long (« scan fait à une autre fréquence : re-scanne »).
  - « un clic sur une marque ne change rien » (5b).
- [ ] **Step 2 :** lancer `"[strip]"`. Expected : ne compile pas.
- [ ] **Step 3 :** écrire `TakeStrip` (dessin : `theme::drawPanel`, couloir en `theme::drawWell` ; passages scannés sur fond un peu plus clair, contour en `theme::textDim`, en `theme::warning` là où la prise n'a pas été reconnue ; marques en `theme::cleaning`, alpha 0,45 pleine et 0,15 estompée ; tête de lecture en `theme::text` ; point du témoin : `theme::danger` pour « scan en cours », `theme::cleaning` pour « reconnue », `theme::warning` pour les textes qui demandent quelque chose, `theme::textDim` sinon). L'éditeur : la bande entre le bandeau et les panneaux ; au changement de mode (vu dans `timerCallback`), surface, limites et rapport de forme refaits, `setSize (getWidth(), hauteur pour ce mode)` ; un `juce::TooltipWindow` pour les bulles.
- [ ] **Step 4 :** `tools/Snapshot.cpp` : argument `scan` — mode Scan, la prise de démonstration scannée par un faux hôte puis rejouée 2 s (témoin « reconnue »), échelle sur toute la prise ; l'usage affiché le mentionne.
- [ ] **Step 5 :** `"[strip]"`, `"[editor]"` : tout passe ; toute la suite : 100 %. `xvfb-run -a build/lavoix_snapshot /tmp/claude-0/s/115907286521/scratchpad/apercu/lavoix-etape5a-scan.png 0 demo scan` puis regarder l'image : la bande est lisible, rien ne déborde. Corriger ce qui se voit, tests à l'appui.
- [ ] **Step 6 : commit** « Show the scanned take in a strip of its own ».

### Task 9 : notice, version 0.5, vérifications de fin

**Files:**
- Modify: `CMakeLists.txt` (version 0.5.0), `src/ui/HeaderBar.cpp` (« étape 5 sur 7 »), `README.md`, `packaging/INSTALLATION.txt` (BOM et fins de ligne LF gardés), `tools/Render.cpp`, `.github/workflows/build.yml`, `tests/EditorTests.cpp`, ce plan
- Test: `tests/EditorTests.cpp`

**Interfaces:**
- Consumes: `scanWithPlugin`, `play`, `FakeHost` (tâche 7).
- Produces: `lavoix_render … --scan` : après le rendu, scanne l'entrée par un faux hôte et affiche « scan : N passage(s), D s, R respiration(s), B bruit(s) de bouche, P pop(s), T ko (K ko/min) », puis la rejoue et affiche « relecture : prise reconnue à X % », puis « 6 dB plus fort : reconnue à X % » et « décalée de 50 ms : reconnue à X %, décalage trouvé : N ms ».

- [ ] **Step 1 : tests qui échouent** : « l'en-tête dit v0.5 · étape 5 sur 7 » (le test de la notice mis à jour). Lancer `"[editor]"`. Expected : échec (0.4, étape 4).
- [ ] **Step 2 :** version 0.5.0, notice du bandeau ; `--scan` dans `lavoix_render` ; `xvfb-run -a build/tests/lavoix_tests "[editor]"` : passe.
- [ ] **Step 3 :** `build/lavoix_render demo /tmp/claude-0/s/115907286521/scratchpad/demo.wav --scan`. Expected : « relecture : prise reconnue à 100 % », « 6 dB plus fort : reconnue à 100 % » (99 au moins), « décalage trouvé : 50 ms », « grains en retard : 0 ». De même sur les cinq voix de `/tmp/claude-0/s/115907286521/scratchpad/review/wav/` (44,1 à 192 kHz) : reconnue à 99 % au moins, moins de 100 ko/min.
- [ ] **Step 4 :** `build.yml`, étape « Essai du traitement » : `build/lavoix_render demo scan.wav --scan | tee essai-scan.txt` puis `grep -q "relecture : prise reconnue à 100 %" essai-scan.txt` ; l'étape de l'aperçu ajoute `xvfb-run -a build/lavoix_snapshot apercu-scan.png 0 demo scan` et publie l'image avec l'autre.
- [ ] **Step 5 :** `README.md` et `INSTALLATION.txt` : une section « Le mode Scan (premier essai) » — à quoi il sert ; pas à pas (passer en Scan, Scanner, lire la prise une fois en vue Arrangement, arrêter) ; ce que montrent la bande, les marques, le témoin et le bilan d'export ; **ce que cette version ne fait pas encore** (le son ne change pas, un clic sur une marque ne fait rien) ; les limites (vue Session, clip déplacé ou étiré, changement de fréquence d'échantillonnage : re-scanner ; 30 minutes au plus ; un scan fait avec cette version pourra devoir être refait avec la suivante) ; **ce qu'il faut regarder et me dire** : le scan se fait-il ; le témoin dit-il « reconnue » en lecture, en boucle, après avoir relancé ailleurs ; que dit le bilan après un export (et après un gel de piste) ; la bande est-elle lisible ; le témoin dit-il parfois « prise décalée de N ms », et de combien. La liste des étapes passe à « étape 5 (première partie) ».
- [ ] **Step 6 : vérifications de fin.** Toute la suite en Release : 100 %. Suite en Debug (`cmake --build build-debug --target lavoix_tests` puis `xvfb-run -a build-debug/tests/lavoix_tests`, en arrière-plan) : tout passe, aucune ligne « JUCE Assertion » ni « Leaked ». pluginval niveau 10 : SUCCESS. Cinq rendus de référence : « identique ». `bash tests/install_command_test.sh bash` : 19 sur 19. Aperçus Live et Scan regardés.
- [ ] **Step 7 :** noter dans « Décisions de conception » les constantes ajustées en route. **Commit** « Describe the Scan mode's first delivery and call it version 0.5 », pousser, attendre la fabrication verte sur les trois systèmes et la page de téléchargement à jour.

Après la relecture finale et ses corrections : **le travail s'arrête** et attend le retour de l'utilisateur dans Ableton. L'étape 5b (relecture du scan, clics sur les marques, réglages en mode Scan) aura son propre plan.
