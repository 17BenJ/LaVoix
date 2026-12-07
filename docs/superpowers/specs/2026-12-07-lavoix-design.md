# LaVoix — document de conception

Date : 2026-12-07

> **Complément** : `2026-12-07-lavoix-nettoyage-design.md` ajoute une étape
> de nettoyage (anti-pop, respirations, bruits de bouche), porte le retard
> fixe à environ 0,2 s, précise les presets et remplace la liste des étapes.
> Là où les deux documents se contredisent, le complément l'emporte.

## 1. Intention

LaVoix est un plugin de traitement de voix tout-en-un pour Ableton Live, livré
en VST3 et en AU (`.component`). Il sert à la **création en studio** : poser
un seul plugin sur une piste voix et obtenir une voix propre, juste et
habillée, sans empiler cinq plugins.

Il n'est **pas** destiné au live : un léger retard de traitement est accepté,
parce qu'Ableton le compense automatiquement et qu'il permet une analyse de la
voix nettement meilleure.

L'idée centrale : **une seule analyse de la voix sert à tout**. Le plugin
écoute la voix en continu (note chantée, voisé ou non, présence de sifflantes,
niveau) et cette analyse pilote le de-esser, l'autotune, les harmonies, le
doubleur et le formant. C'est ce qui le rend « intelligent » plutôt qu'une
simple chaîne d'effets.

## 2. Objectifs, non-objectifs, anti-objectifs

### Objectifs

- Un de-esser qui repère les sifflantes tout seul, quel que soit le niveau de
  la prise, sans seuil à régler.
- Un autotune qui détecte la gamme du morceau, puis corrige les notes de façon
  musicale (pas de sautillement entre deux notes, vibrato et glissés
  respectés quand on le demande).
- Dix effets créatifs, dont trois qui exploitent l'analyse de la voix.
- Une seule fenêtre lisible ; tous les réglages automatisables dans Ableton.
- Des fichiers installables téléchargeables depuis GitHub, pour macOS et
  Windows, fabriqués automatiquement à chaque modification.

### Non-objectifs

- Usage en live / latence nulle.
- Édition graphique note par note (façon Melodyne).
- Sources polyphoniques (chœurs enregistrés, instruments à accords) : le
  plugin traite une voix seule.
- Formats AAX (Pro Tools) et CLAP ; distribution Linux (Linux sert uniquement
  à compiler et tester pendant le développement).
- Signature et notarisation Apple.
- Choix de la gamme par entrée MIDI.
- Gestionnaire de presets utilisateur maison : les presets d'usine sont dans
  le plugin, les presets personnels passent par le système d'Ableton.
- Ordre des effets modifiable : l'ordre est fixe.

### Anti-objectifs (ce qui en ferait un échec même si « ça marche »)

- Un plugin qui fait planter Ableton, ou qui produit des clics et des
  craquements.
- Des artefacts robotiques quand le réglage demandé est « naturel ».
- Une gamme qui change d'avis toute seule en plein morceau une fois
  verrouillée, ou un export qui ne sonne pas comme l'écoute.
- Une interface « mur de boutons ».
- Une consommation processeur qui empêche d'en ouvrir plusieurs instances.

## 3. Contraintes

- **Hôte cible** : Ableton Live 11 et 12, macOS (Intel et Apple Silicon) et
  Windows 64 bits.
- **Développement** : le code est écrit et testé dans un conteneur Linux ; les
  versions Mac et Windows ne peuvent être fabriquées que par GitHub Actions.
- **Pas d'oreilles** : l'auteur du code ne peut pas écouter le résultat. La
  justesse se vérifie par des mesures ; le réglage fin à l'oreille repose sur
  les retours de l'utilisateur dans Ableton.
- **Licence** : JUCE 9 est utilisé sous licence libre AGPLv3, ce qui est
  possible parce que le dépôt est public. Conséquence : le code de LaVoix est
  lui aussi public et sous AGPLv3. Vendre un jour le plugin en code fermé
  demanderait une licence JUCE payante.
- **Latence** : fixe, identique quels que soient les réglages et les modules
  actifs, et déclarée à l'hôte. Ordre de grandeur visé : 30 à 50 ms. Ableton
  compense ce retard **à la lecture** ; en revanche, si l'on s'écoute à
  travers le plugin pendant qu'on enregistre, on entend ce retard (voir la
  question ouverte en section 9).
- **Nombre de paramètres** : 64 paramètres automatisables au plus. D'après le
  manuel de Live, au-delà de ce nombre Ableton n'affiche plus les paramètres
  automatiquement dans le panneau du device.
- **Temps réel** : aucune allocation mémoire, aucun verrou, aucun accès disque
  dans le traitement audio.
- **Formats audio** : 44,1 à 192 kHz ; entrée mono ou stéréo, sortie stéréo
  (et mono → mono si l'hôte le demande).

## 4. Approches envisagées

1. **JUCE + moteurs audio écrits pour LaVoix (retenue).** JUCE est l'outil
   standard pour fabriquer des plugins : un seul code donne VST3 et AU, et la
   fabrication sur GitHub est bien balisée. Le de-esser, l'autotune et les
   effets sont écrits sur mesure, ce qui permet de partager une seule analyse
   de la voix entre tous les modules. Plus de travail, mais c'est ce qui donne
   un plugin cohérent.
2. **JUCE + bibliothèques open source de changement de hauteur.** Plus rapide
   à faire fonctionner, mais ces bibliothèques sont conçues pour transposer un
   signal entier, pas pour corriger note par note en suivant la voix ; le
   résultat serait moins fin, et certaines imposent des licences
   contraignantes.
3. **Device Max for Live.** Aucune compilation, mais ce n'est ni un VST ni un
   `.component`, ça ne fonctionne que dans Ableton Suite, et la qualité
   d'autotune plafonne vite.

L'utilisateur a laissé le choix technique au concepteur ; l'approche 1 est
retenue. L'approche 3 est écartée parce qu'elle ne répond pas à la demande
(VST + component), l'approche 2 parce qu'elle sacrifie ce qui fait l'intérêt
du plugin.

## 5. Ce que fait le plugin

### 5.1 Trajet du son

```
Entrée → Gain d'entrée → DE-ESSER → MOTEUR DE HAUTEUR → EFFETS → Gain de sortie → Sortie
                              ▲            ▲
                              └── ANALYSE DE LA VOIX (partagée) ──┘
```

Le **moteur de hauteur** regroupe tout ce qui change la hauteur ou le timbre
de la voix : Autotune, Formant, Harmonies, Doubleur.

Les **effets** suivent dans cet ordre fixe : Saturation → Lo-fi → Modulation →
Stutter → Reverse → Delay → Reverb.

Chaque module a son interrupteur. Module éteint = signal inchangé (au retard
fixe près).

### 5.2 Analyse de la voix

Calculée en continu sur la somme mono de l'entrée. Elle fournit, plusieurs
centaines de fois par seconde :

- la **note chantée** (fréquence fondamentale), sur une plage d'environ 60 Hz
  à 1100 Hz ;
- un indice de **confiance** : est-ce une note tenue (voisé) ou une consonne,
  un souffle, du silence (non voisé) ;
- un indice de **sifflance** ;
- le **niveau**.

### 5.3 De-esser

- Détection fondée sur la *proportion* d'énergie aiguë dans le signal et sur
  le caractère non voisé, et non sur un seuil de niveau : il réagit pareil sur
  un passage chuchoté et sur un passage fort, et ne confond pas un « s » avec
  une voyelle brillante.
- La réduction ne touche que la zone aiguë, centrée automatiquement sur la
  fréquence des sifflantes de cette voix.
- Une courte anticipation évite de rater l'attaque du « s ».
- Réglages : **Quantité** (réduction maximale), **Douceur** (transition
  serrée ou progressive), **Écoute** (entendre uniquement ce qui est retiré).
- Affichage : un indicateur de réduction en temps réel.

### 5.4 Autotune

**Détection de la gamme.** Deux états :

- **Écoute** : le plugin accumule les notes réellement chantées (pondérées par
  leur durée et leur stabilité) et en déduit la tonalité la plus probable
  parmi les 24 tonalités majeures et mineures. La gamme affichée se met à jour
  au fil de l'écoute. Tant qu'il n'a pas assez entendu pour être sûr, il
  corrige vers le **demi-ton le plus proche** (chromatique), pour ne jamais
  forcer une fausse note. Un appui sur Écoute remet l'apprentissage à zéro.
- **Verrou** : la gamme est figée et enregistrée avec le projet. Elle ne
  bouge plus, et l'export sonne comme l'écoute.

L'interface rappelle clairement, tant que le plugin est en Écoute, qu'il faut
verrouiller avant d'exporter.

**Choix manuel.** L'utilisateur peut à tout moment imposer la tonique et le
type de gamme (majeure, mineure naturelle, mineure harmonique, pentatonique
majeure et mineure, blues, dorien, mixolydien, chromatique), ou activer et
désactiver chaque note individuellement sur un mini-clavier de douze notes.

**Correction intelligente.**

- La note visée est la note de la gamme la plus proche, avec une **marge
  d'hystérésis** : une fois posée sur une note, la correction n'en change que
  si la voix s'en éloigne franchement. Pas de sautillement entre deux notes
  voisines.
- Les consonnes, les souffles et les silences ne sont **pas corrigés**.
- **Vitesse** : du naturel (correction lente, inaudible) au hard-tune
  (correction instantanée, effet robot assumé).
- **Humaniser** : conserve le vibrato et les glissés entre les notes ; la
  correction porte sur le centre de la note, pas sur chaque ondulation.
- **Quantité** : proportion de correction appliquée (0 à 100 %).

**Affichage.** La gamme détectée, le mini-clavier (notes de la gamme, note
chantée, note visée), et une courbe défilante montrant la hauteur chantée et
la hauteur corrigée.

### 5.5 Les dix effets créatifs

Chaque effet : un interrupteur et deux à quatre réglages.

| # | Effet | Ce qu'il fait | Réglages principaux |
|---|-------|---------------|---------------------|
| 1 | **Harmonies** | Jusqu'à trois voix ajoutées, calées **dans la gamme détectée** (tierce, quinte, octave… au-dessus ou en dessous). Si la gamme est chromatique, intervalles fixes. | Intervalle et niveau de chaque voix, Largeur stéréo |
| 2 | **Doubleur** | Deux copies légèrement désaccordées et décalées, placées à gauche et à droite. | Quantité, Désaccord, Largeur |
| 3 | **Formant** | Voix plus grave ou plus aiguë de timbre, sans changer la note. | Formant |
| 4 | **Saturation** | Chaleur, grain ou distorsion franche ; trois caractères. | Type, Drive, Ton, Mix |
| 5 | **Lo-fi** | Téléphone, radio, son écrasé. | Bande, Crush, Mix |
| 6 | **Modulation** | Chorus, flanger ou phaser. | Type, Vitesse, Profondeur, Mix |
| 7 | **Stutter** | Répétition, tape-stop ou hachage rythmique, calés sur le tempo. Se déclenche par un paramètre **Déclencher** à automatiser sur les mots voulus. | Mode, Division, Déclencher |
| 8 | **Reverse** | Écho inversé calé sur le tempo. | Durée, Mix |
| 9 | **Delay** | Délai calé sur le tempo, ping-pong, filtré. Un paramètre **Throw** à automatiser : n'envoie dans le délai que les mots choisis, les répétitions continuent ensuite. | Division, Feedback, Filtre, Ping-pong, Throw, Mix |
| 10 | **Reverb** | Réverbération avec shimmer (reflets à l'octave supérieure). | Taille, Durée, Shimmer, Mix |

Les effets 1 à 3 font partie du moteur de hauteur et réutilisent l'analyse de
la voix. Le tempo vient d'Ableton (120 BPM par défaut si l'hôte ne le fournit
pas).

### 5.6 Global

- Gain d'entrée, gain de sortie, vumètres d'entrée et de sortie.
- Environ huit **presets d'usine** (par exemple : Naturel, Pop moderne,
  Hard-tune, Chœur large, Téléphone, Rêve shimmer, Glitch, Lo-fi), choisis
  dans un menu du plugin.
- Tous les réglages sont des paramètres automatisables, avec des identifiants
  stables d'une version à l'autre ; les changements de valeur sont lissés
  (pas de bruit de « fermeture éclair »).
- **La gamme** : la tonique, le type de gamme et le bouton Écoute/Verrou sont
  des paramètres automatisables, ce qui permet par exemple un changement de
  tonalité en cours de morceau. En Écoute, c'est la détection qui commande et
  qui s'affiche ; au moment du verrouillage, la gamme trouvée est recopiée
  dans ces paramètres. Les douze notes activables une à une ne sont **pas**
  des paramètres : elles sont enregistrées avec le projet, sans automation.
- L'état complet (réglages, gamme verrouillée, notes personnalisées) est
  enregistré dans le projet Ableton.

### 5.7 Interface

Une seule fenêtre, thème sombre, entièrement dessinée en vectoriel (aucune
image), redimensionnable. Libellés en français, avec les termes anglais que
les producteurs emploient déjà (Delay, Reverb, Mix, Drive, Feedback).

```
┌───────────────────────────────────────────────────────────┐
│ LAVOIX                            Preset ▾    In ▮  Out ▮ │
├──────────────┬────────────────────────────────────────────┤
│ DE-ESSER     │ AUTOTUNE                                   │
│ ◉ Quantité   │ Gamme : La mineur   [Écoute]  [Verrou]     │
│ ◉ Douceur    │ ◉ Vitesse   ◉ Humaniser   ◉ Quantité       │
│ ▂▃▅ réduction│ [mini-clavier 12 notes]                    │
│ [Écoute]     │ ~~ note chantée → note corrigée ~~         │
├──────────────┴────────────────────────────────────────────┤
│ EFFETS CRÉATIFS                                           │
│ [Harmonies][Doubleur][Formant][Saturation][Lo-fi]         │
│ [Modulation][Stutter][Reverse][Delay][Reverb]             │
│  clic sur un effet → ses réglages s'affichent ici         │
└───────────────────────────────────────────────────────────┘
```

Chaque tuile d'effet porte son interrupteur ; un clic sur la tuile affiche
ses réglages dans le panneau du bas. On voit d'un coup d'œil ce qui est
allumé.

## 6. Livraison et installation

- **Fabrication automatique** par GitHub Actions à chaque envoi de code :
  - macOS : VST3 et AU, binaire universel (Intel + Apple Silicon) ;
  - Windows : VST3 64 bits ;
  - Linux : compilation et tests seulement.
- Les fichiers prêts à installer sont publiés sur la page **Releases** du
  dépôt, pour un téléchargement en un clic.
- Un fichier **LISEZMOI** en français explique où copier les fichiers, la
  commande à lancer une fois sur Mac pour lever le blocage des logiciels non
  signés, et comment faire réapparaître le plugin dans Ableton.

## 7. Vérification

Puisque personne n'écoute pendant le développement, la qualité se prouve par
des mesures, rejouées automatiquement à chaque fabrication :

- **Détection de note** : sur des signaux de synthèse imitant une voix (riche
  en harmoniques, avec vibrato), l'erreur reste de l'ordre de quelques cents
  sur toute la plage.
- **Autotune** : une note tenue volontairement fausse ressort sur la note de
  la gamme ; le vibrato est conservé quand Humaniser est haut ; un bruit non
  voisé ressort inchangé.
- **Gamme** : des mélodies de synthèse dans des tonalités connues donnent le
  bon ensemble de notes.
- **De-esser** : une rafale de bruit aigu mêlée à une voyelle est nettement
  réduite, la voyelle ne bouge presque pas.
- **Chaque effet** : pas de valeur aberrante, niveau borné, le silence en
  entrée donne (après la queue) le silence en sortie, module éteint =
  signal identique.
- **Latence** : le retard mesuré est exactement le retard déclaré.
- **Validation de plugin** : l'outil standard `pluginval` est lancé sur les
  trois systèmes, en mode strict.

Un outil en ligne de commande, hors plugin, permet de passer un fichier audio
dans le traitement et d'en tirer des mesures et des spectrogrammes, pour
contrôler visuellement ce que fait chaque module.

## 8. Étapes

Chaque étape se termine par un plugin téléchargeable, à essayer dans Ableton.

1. **Fondations** : le plugin vide avec son interface, la fabrication GitHub,
   l'installation. But : vérifier tout de suite qu'il s'ouvre dans Ableton
   chez l'utilisateur.
2. **De-esser et Autotune** : analyse de la voix, gamme, correction.
3. **Nettoyage** : anti-pop, respirations, bruits de bouche (voir le
   complément).
4. **Effets liés à la voix** : Harmonies, Doubleur, Formant ; menu des
   presets et premiers presets.
5. **Les sept autres effets** et la liste complète des presets.
6. **Réglage à l'oreille** d'après les retours de l'utilisateur.

## 9. Décisions

### Prises par l'utilisateur

- Plugin VST3 + AU pour Ableton, pour la création en studio, pas pour le live.
- De-esser intelligent, autotune avec détection de gamme, nombreux effets
  créatifs.
- Fabrication par GitHub, dans le dépôt public `17BenJ/LaVoix`.

### Question ouverte

- **S'écouter à travers le plugin pendant l'enregistrement.** Tel que conçu,
  le plugin ne le permet pas confortablement : on entendrait sa voix avec 30
  à 50 ms de retard. Par défaut, on enregistre en s'écoutant sans le plugin,
  et on l'active ensuite. Si l'utilisateur veut chanter avec l'autotune dans
  le casque, il faut ajouter un mode « faible latence » dès l'étape 2
  (analyse moins fine, retard variable selon le mode) ; l'ajouter après coup
  coûterait cher.

### Prises par le concepteur (à corriger si besoin)

- La liste des dix effets, proposée dans la conversation ; la réponse
  « c'est bon » a été comprise comme une validation.
- Le nom du plugin : **LaVoix**, repris du nom du dépôt. Nom d'éditeur affiché
  dans Ableton : **LaVoix**.
- JUCE 9 sous AGPLv3, donc code public sous AGPLv3.
- Trajet du son et ordre des effets fixes (sections 5.1 et 5.5).
- La détection automatique choisit parmi les tonalités majeures et mineures ;
  les autres gammes se choisissent à la main.
- Référence d'accord fixe : La = 440 Hz.
- Latence fixe de 30 à 50 ms.
- Libellés en français.
- Presets personnels gérés par Ableton, pas par le plugin.
- Tonique, type de gamme et Écoute/Verrou automatisables ; les douze notes
  individuelles ne le sont pas. Total limité à 64 paramètres.
- Découpage en cinq étapes.

## 10. Laissé au constructeur

- Les algorithmes exacts : méthode de détection de note, méthode de
  changement de hauteur (une technique synchrone à la période de la voix est
  pressentie, car elle conserve naturellement le timbre ; le constructeur
  peut en changer si les mesures le justifient), structure de la
  réverbération, etc.
- Les plages, valeurs par défaut et courbes de chaque réglage ; le contenu
  exact des presets d'usine.
- Le détail visuel : couleurs, typographie, dessin des boutons, taille par
  défaut de la fenêtre.
- L'organisation interne du code, l'outillage de test, le détail de la
  fabrication GitHub.
- La valeur exacte de la latence dans la fourchette indiquée.
- La forme la plus simple et la plus fiable pour l'installation (commande
  documentée ou petit script).
