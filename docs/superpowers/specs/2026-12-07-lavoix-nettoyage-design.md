# LaVoix — complément de conception : nettoyage de la voix et presets

Date : 2026-12-07

Ce document complète `2026-12-07-lavoix-design.md` (le « document
principal »). Il décrit une nouvelle étape, le **nettoyage**, et précise les
**presets**. Là où les deux documents se contredisent, celui-ci l'emporte.

## 1. Intention

L'utilisateur a essayé l'étape 2 (de-esser et autotune) et demande trois
choses de plus, toujours dans l'idée d'un seul plugin qui rend une voix
propre :

- un **anti-pop**, pour les « p » et les « b » qui cognent dans le micro ;
- un module qui **repère les fortes respirations** et les **diminue ou les
  retire** ;
- un module qui **repère les bruits de bouche** (clics de lèvres, de langue,
  de salive) et les retire ;
- des **presets** « cool » pour la partie effets.

Ces trois nettoyages se font aujourd'hui à la main, clip par clip, ou avec
des plugins séparés. Les avoir dans LaVoix, réglés par un bouton chacun,
évite ce travail.

Pourquoi maintenant, avant les effets : bien reconnaître une respiration
demande de **voir le son un peu à l'avance**, donc d'allonger le retard fixe
du plugin. Tous les effets à venir (delay et stutter calés sur le tempo,
automation) se construisent sur ce retard. Le changer après coup obligerait à
les refaire.

## 2. Ce que ça change pour l'utilisateur, en clair

- Trois nouveaux modules dans la colonne de gauche, qui devient
  « NETTOYAGE » : De-esser, Anti-pop, Respirations, Bouche.
- Le retard du plugin passe de 45 ms à **environ 0,2 seconde**. À la lecture
  et à l'export, on n'entend aucune différence : Ableton compense. En
  revanche :
  - quand on tourne un bouton, on entend le changement environ 0,2 s plus
    tard ;
  - le conseil de l'étape 2 devient indispensable : pour enregistrer en
    s'écoutant, on enlève LaVoix de la piste (ou on gèle la piste), on ne se
    contente pas de le désactiver.
- Un projet enregistré avec la version précédente sonne pareil qu'avant : les
  trois nouveaux modules y sont éteints.

## 3. Objectifs, non-objectifs, anti-objectifs

### Objectifs

- **Anti-pop** : les coups de souffle graves disparaissent, sans amincir la
  voix.
- **Respirations** : un seul bouton va de « je ne touche à rien » à « les
  fortes respirations deviennent discrètes » puis à « plus aucune
  respiration ». Rien à régler selon le niveau de la prise.
- **Bruits de bouche** : les petits clics disparaissent, dans les silences
  comme par-dessus une note tenue.
- Chaque module montre quand il agit, et permet d'écouter ce qu'il retire.
- Le fonctionnement reste celui d'aujourd'hui : en direct sur la piste, sans
  rien enregistrer ni analyser à part.
- Une quinzaine de **presets d'usine** qui changent le style de la voix en un
  clic.

### Non-objectifs

- Le fonctionnement « à la Melodyne » (enregistrer la prise dans le plugin,
  l'analyser, la rejouer, voir chaque bruit à l'écran). Proposé puis écarté
  dans la conversation. À reconsidérer plus tard : Ableton a annoncé pour
  Live 13 la prise en charge d'ARA 2, la technique qui rend ce mode possible
  proprement.
- Retirer le bruit de fond continu (souffle du préampli, ventilation,
  ronflette) : c'est un autre métier.
- Un filtre coupe-bas permanent : l'anti-pop n'agit que pendant les pops.
- Réparer les saturations, les bruits de micro manipulé, les clics
  numériques.
- Un réglage de retard au choix (« prévoyance » courte ou longue) : le retard
  reste unique et fixe. À reconsidérer seulement si les 0,2 s gênent à
  l'usage.
- Des presets pour le nettoyage : il dépend de la prise, pas du style.

### Anti-objectifs (ce qui en ferait un échec même si « ça marche »)

- Manger une consonne (« f », « h », « ch », « t », « k », « p ») ou une fin
  de mot en la prenant pour une respiration ou un clic.
- Une voix amincie par l'anti-pop : la note chantée ne doit pas perdre son
  grave.
- Un « trou » ou un pompage audible : une respiration qui s'éteint à moitié
  puis revient, un bruit de fond qui monte et descend.
- Un clic créé par la réparation d'un clic, ou par un interrupteur.
- Des projets existants qui ne sonnent plus pareil après la mise à jour.
- Une automation qui tombe à côté du son (voir 5.2).
- Une colonne « Nettoyage » qui devient un mur de boutons.

## 4. Approches envisagées

1. **Réactif : garder les 45 ms.** Rien ne change dans le ressenti. Mais le
   plugin ne reconnaît une respiration qu'après son début (le début passe),
   et à réglage fort il peut manger un « f » ou un « h » de début de phrase,
   faute de voir la voyelle qui suit.
2. **Prévoyant : retard porté à environ 0,2 s (retenue).** Le plugin voit
   chaque son en entier, ou presque, avant de le jouer : une respiration est
   baissée dès son premier instant, une consonne est reconnue parce qu'on
   voit la note qui la suit. Coût : les 0,2 s décrites en section 2.
3. **Comme Melodyne : enregistrer, analyser, rejouer.** La meilleure
   détection possible et un affichage de chaque bruit, mais une autre façon
   de travailler et un chantier bien plus gros. Écartée (voir non-objectifs).

L'utilisateur a accepté de rester sur le fonctionnement en direct (ce qui
écarte l'approche 3) et laisse depuis le début le choix du « comment » au
concepteur. Le concepteur retient l'approche 2, parce que c'est celle qui
protège les consonnes, donc celle qui évite l'anti-objectif principal.
**C'est une décision du concepteur, pas encore confirmée par l'utilisateur.**

## 5. Ce que fait le plugin

### 5.1 Trajet du son

```
Entrée → Gain → [attente] → ANTI-POP → BOUCHE → RESPIRATIONS → DE-ESSER → MOTEUR DE HAUTEUR → EFFETS → Gain → Sortie
            │                  ▲          ▲           ▲            ▲              ▲
            └── ANALYSE DE LA VOIX (elle écoute le son avant l'attente) ──────────┘
```

L'analyse écoute la voix dès son arrivée. Le son, lui, attend avant d'entrer
dans les modules de nettoyage : c'est cette attente qui leur donne de
l'avance. Le de-esser et le moteur de hauteur continuent de recevoir
l'analyse exactement en face du son qu'ils traitent, comme à l'étape 2.

Les trois modules décident à partir de la voix telle qu'elle entre (somme
mono), et appliquent le même traitement aux deux canaux.

### 5.2 Retard, réglages et affichages

- **Retard total** : une valeur fixe, la même à toutes les fréquences
  d'échantillonnage, **entre 150 et 250 ms** (visée : 200 ms). Elle est
  déclarée à l'hôte et ne dépend d'aucun réglage ni d'aucun interrupteur.
- **Les réglages agissent là où ils sont écrits.** Un changement de réglage
  qui arrive en même temps qu'un instant de la voix s'applique à cet
  instant-là de la voix, pour tous les modules, anciens et nouveaux. En
  pratique, chaque module lit ses réglages avec le même retard que le son
  qu'il reçoit. Sans cela, une automation placée sur un temps agirait sur le
  son de 0,2 s plus tôt. C'est ce qui fait qu'un bouton tourné à la main
  s'entend 0,2 s plus tard.
- **Le tempo suit la même règle** : un effet calé sur le tempo (étapes
  suivantes) se cale sur la position du son qu'il reçoit, pas sur celle du
  son qui entre.
- **Les affichages suivent ce qu'on entend** : barres d'activité, courbe de
  l'autotune, note chantée, vumètres. Ce que montre la fenêtre correspond au
  son qui sort au même moment, à 50 ms près.
- **L'étape 2 ne bouge pas.** Avec les trois nouveaux modules éteints, le
  plugin rend le même son qu'à l'étape 2, simplement plus tard. Seule
  exception voulue : le de-esser sur un bruit de fond seul (5.6).

### 5.3 Anti-pop

Un pop est un coup de souffle sur le micro, surtout sur « p » et « b » : un
choc grave (en dessous de 200 Hz environ), de 20 à 80 ms, qui n'a pas de
note.

- **Ce qu'il fait** : il baisse le grave seulement pendant le pop, puis le
  rend. Comme il voit le pop arriver, la baisse est en place dès le début.
- **Ce qu'il protège** : la note chantée. Quand une note est chantée, la
  coupe reste en dessous de sa fondamentale. Une note grave tenue, un
  ronflement continu ne déclenchent rien.
- **Réglage** : Quantité (0 = rien ; 100 % = baisse maximale, de l'ordre de
  24 dB au cœur du pop).

### 5.4 Respirations

Une respiration est un souffle entre deux phrases : du bruit sans note, pas
sifflant comme un « s », moins fort que le chant, qui dure de 150 ms à plus
d'une seconde.

- **Comment il la reconnaît** : à son caractère, pas à un seuil à régler. Il
  se cale tout seul sur le niveau du chant qui l'entoure.
- **Ce qu'il fait** : il baisse la respiration en douceur sur toute sa
  durée, dès son premier instant.
- **Réglage Quantité** : c'est un plafond. À 0, rien. En montant, les
  respirations plus fortes que le plafond sont ramenées au plafond, les plus
  douces restent telles quelles : vers le milieu, seules les **fortes**
  respirations sont touchées et deviennent discrètes. À 100 %, tout ce qui
  est reconnu comme respiration est retiré : ramené au niveau du bruit de
  fond de la prise, pas plus bas, pour qu'on n'entende pas un « trou » à la
  place.
- **Réglage Sensibilité** : ce qui compte comme une respiration. Bas =
  seulement les respirations évidentes ; haut = aussi les courtes et les
  faibles, avec plus de risque de toucher une consonne.
- **Ce qu'il protège** :
  - les consonnes soufflées collées à un mot (« f », « h », « ch », fin de
    mot) : un bruit bref qui touche une note chantée est une consonne ;
  - les sifflantes, qui restent l'affaire du de-esser ;
  - le bruit de fond continu, qu'il ne doit pas faire pomper.
- **Limite connue** : dans un passage entièrement chuchoté, rien ne
  distingue sûrement un mot d'un souffle. Le constructeur fait au mieux pour
  que le module s'abstienne ; la notice dit de baisser Quantité à 0 sur ces
  passages (le réglage est automatisable).

### 5.5 Bruits de bouche

Ce sont des clics très brefs (1 à 10 ms, parfois 20), surtout entre 2 et
10 kHz, faits par les lèvres, la langue ou la salive. On les trouve dans les
silences, dans les respirations et par-dessus les notes tenues.

- **Comment il les reconnaît** : une pointe très courte et isolée, qui
  dépasse nettement de ce qu'il y a juste avant et juste après.
- **Ce qu'il fait** : il efface seulement les quelques millisecondes du
  clic. Dans un silence, il baisse tout. Par-dessus une note, il ne baisse
  que la zone aiguë où se trouve le clic, pour ne pas couper la note.
- **Ce qu'il protège** : les consonnes d'attaque (« t », « k », « p ») et les
  débuts de note. Une pointe suivie d'un souffle puis d'une note fait partie
  d'un mot.
- **Réglage** : Sensibilité (0 = rien ; 100 % = même les clics faibles, avec
  plus de risque d'adoucir une consonne).

### 5.6 De-esser

Inchangé, à un détail près : aujourd'hui il baisse un peu l'aigu sur un
simple bruit de fond, et sa barre monte dans les silences. À côté des trois
autres barres, ce serait trompeur. Il ne doit plus réagir quand il n'y a que
du bruit de fond.

### 5.7 Réglages : lesquels s'automatisent

Ableton n'affiche tout seul les réglages d'un plugin que s'il en a 64 au
plus ; LaVoix en a déjà 60. Il reste donc quatre places. Trois sont prises,
une est gardée en réserve.

| Module | Automatisable | Enregistré avec le projet, non automatisable | Ni l'un ni l'autre |
|---|---|---|---|
| Anti-pop | Quantité | Interrupteur | Écoute |
| Respirations | Quantité | Interrupteur, Sensibilité | Écoute |
| Bouche | Sensibilité | Interrupteur | Écoute |

- Le réglage automatisable à 0 équivaut à éteindre le module : c'est ainsi
  qu'on l'allume et l'éteint par automation.
- Les trois **Écoute** font entendre seulement ce que le module retire. Ils
  ne sont pas enregistrés : à l'ouverture d'un projet ils sont toujours
  éteints, pour qu'un export ne parte jamais avec un Écoute oublié. Dans la
  fenêtre, allumer un Écoute éteint les autres, celui du de-esser compris.
  Celui du de-esser reste par ailleurs comme à l'étape 2.
- Les identifiants des réglages existants ne changent pas. Les trois
  nouveaux s'ajoutent à la fin de la liste.

**Valeurs à l'ouverture**

- Plugin posé sur une piste : les trois modules sont **allumés**, sur des
  valeurs douces.
- Projet enregistré avant cette étape : les trois modules sont **éteints**.

### 5.8 Interface

La colonne de gauche garde sa place et à peu près sa taille. Elle devient
« NETTOYAGE » : quatre lignes, une par module, puis les réglages du module
sélectionné, sur le même principe que les tuiles d'effets.

```
┌───────────────────┬────────────────────────────────────────┐
│ NETTOYAGE         │ AUTOTUNE                               │
│ ● De-esser     ▂▅ │   (inchangé)                           │
│ ● Anti-pop     ▂  │                                        │
│ ● Respirations ▂▃ │                                        │
│ ○ Bouche       ·  │                                        │
│ ── Respirations ──│                                        │
│ ◉ Quantité ◉ Sens.│                                        │
│ [Écoute]          │                                        │
├───────────────────┴────────────────────────────────────────┤
│ EFFETS CRÉATIFS   (inchangé)                               │
└────────────────────────────────────────────────────────────┘
```

- Chaque ligne porte l'interrupteur du module et un petit témoin d'activité :
  une barre pour le de-esser, l'anti-pop et les respirations (ce qui est
  retiré), un point qui clignote à chaque clic effacé pour la bouche.
- Un clic sur une ligne affiche ses réglages et son Écoute en dessous. La
  ligne sélectionnée est retenue avec le projet.
- Jamais plus de deux boutons rotatifs visibles à la fois dans la colonne.

## 6. Presets

Le document principal prévoyait environ huit presets. La demande est d'en
avoir davantage, pour la partie effets.

- **Ce qu'un preset règle** : le style. C'est-à-dire les dix effets en
  entier, et le caractère de l'autotune (son interrupteur, Vitesse,
  Humaniser, Quantité).
- **Ce qu'un preset ne touche jamais** : la gamme (tonique, type,
  Écoute/Verrou, notes personnalisées), toute la colonne Nettoyage, les
  gains d'entrée et de sortie. Ces réglages dépendent du morceau et de la
  prise, pas du style.
- **Le menu** : en tête, « Par défaut » remet le style d'origine. Le menu
  affiche le nom du preset choisi ; dès qu'un réglage de style est modifié à
  la main, le nom est suivi de « (modifié) ». Le nom est retenu avec le
  projet. Le choix d'un preset n'est pas automatisable.
- **La liste**, une quinzaine, à titre indicatif : Naturel, Pop moderne,
  Hard-tune, Trap mélodique, Voix doublée, Chœur large, Téléphone, Vieux
  disque, Rêve shimmer, Cathédrale, Écho dub, Glitch, Robot, Voix grave,
  Voix d'hélium.
- **Quand** : le menu et les premiers presets arrivent avec les effets liés
  à la voix (ceux qui n'ont besoin que de l'autotune, des harmonies, du
  doubleur et du formant) ; la liste complète avec les sept autres effets.
  Ils sont revus à l'oreille avec l'utilisateur à la dernière étape.

Les presets personnels restent l'affaire d'Ableton, comme prévu.

## 7. Contraintes

Celles du document principal restent valables. S'y ajoutent ou changent :

- **Latence** : fixe, de 150 à 250 ms, au lieu de 30 à 50 ms.
- **64 réglages automatisables au plus** : 63 après cette étape.
- **Ableton et l'automation** : d'après l'aide d'Ableton, Live décale les
  pistes pour que le son, l'automation et la modulation restent ensemble.
  Le plugin n'a donc à s'occuper que de son retard intérieur (5.2). Une
  exception documentée par Ableton : avec l'option « Latence réduite à
  l'écoute », une automation enregistrée sur une piste armée est mal placée
  quand un plugin à retard est actif. La notice le signale.
- **Pas d'oreilles, et pas d'enregistrements** : le conteneur de
  développement n'a pas accès aux sites de sons libres de droits. Sans
  enregistrement fourni par l'utilisateur, la détection est réglée sur des
  sons de synthèse seulement, puis corrigée d'après ses retours.
- **Voix de l'utilisateur** : le dépôt est public. Aucun enregistrement de
  l'utilisateur n'y est déposé sans son accord explicite.
- **Coût processeur** : les trois modules ensemble coûtent moins que
  l'autotune seul.

## 8. Vérification

Par des mesures rejouées à chaque fabrication, sur des sons de synthèse :

- **Anti-pop** : un choc grave (40 à 120 Hz, 30 à 60 ms) placé devant une
  voyelle est baissé d'au moins 12 dB à Quantité 100 %, dès son début ; la
  voyelle qui suit ne bouge pas (0,5 dB) ; une note grave tenue (70 à
  100 Hz) et un ronflement continu ne bougent pas.
- **Respirations** : un souffle de 300 à 600 ms, 20 dB sous la voix, entre
  deux phrases, est baissé d'au moins 40 dB à 100 %, y compris ses 20
  premières millisecondes ; avec un bruit de fond sous la prise, il s'arrête
  au niveau de ce bruit ; à mi-course, un souffle fort est ramené au
  plafond et un souffle faible ne bouge pas ; un « f » de 100 ms suivi d'une
  voyelle, un « s », un « f » de fin de mot ne bougent pas (1 dB) ; un bruit
  de fond continu ne pompe pas.
- **Bouche** : des clics de 1 à 3 ms entre 2 et 8 kHz, dans un silence et
  par-dessus une voyelle, sont baissés d'au moins 12 dB ; la voyelle autour
  ne bouge pas (0,5 dB) ; un « t » suivi d'une voyelle ne bouge pas.
- **De-esser** : sur un bruit de fond seul, aucune réduction.
- **Étape 2 intacte** : des rendus de référence sont capturés avant les
  travaux, sur des sons sans bruit de fond seul ; modules éteints, le nouveau
  rendu leur est identique, au retard près.
- **Projets existants** : un état enregistré par la version précédente se
  recharge avec les trois modules éteints.
- **Latence** : le retard mesuré est le retard déclaré, quelle que soit la
  combinaison d'interrupteurs.
- **Réglages en face du son** : un réglage changé à un instant de l'entrée
  agit sur la sortie à cet instant plus la latence, à un bloc de traitement
  près ; vérifié pour un module du début de chaîne et un de la fin.
- **Affichages en face du son** : un événement apparaît dans la fenêtre à
  50 ms près du moment où il sort.
- **Pas de clic** en allumant, en éteignant ou en bousculant les réglages ;
  **aucune allocation** dans le traitement ; pas de valeur aberrante.
- **Coût** mesuré et comparé à celui de l'autotune.
- `pluginval` en mode strict sur les trois systèmes, comme avant.

Si l'utilisateur fournit une prise brute, elle sert à régler la détection ;
elle n'entre dans les tests du dépôt qu'avec son accord.

## 9. Étapes (remplace la liste du document principal)

1. **Fondations** — fait.
2. **De-esser et Autotune** — fait.
3. **Nettoyage** : ce document, sections 5, 7 et 8, et la notice mise à
   jour. Livrée en deux temps : d'abord le plugin de l'étape 2 avec le
   nouveau retard seul, pour que l'utilisateur sente les 0,2 s dans Ableton
   et puisse dire non avant que le reste soit bâti dessus ; puis les trois
   modules.
4. **Effets liés à la voix** : Harmonies, Doubleur, Formant ; menu des
   presets et premiers presets.
5. **Les sept autres effets** et la liste complète des presets.
6. **Réglage à l'oreille** d'après les retours de l'utilisateur.

## 10. Décisions

### Prises par l'utilisateur

- Ajouter un anti-pop, un traitement des fortes respirations (les diminuer
  ou les retirer), un traitement des bruits de bouche, et des presets pour
  les effets.
- Garder le fonctionnement en direct plutôt qu'un mode « enregistrer,
  analyser, rejouer ».

### Prises par le concepteur (à corriger si besoin)

- **Le retard porté à environ 0,2 s**, et ses deux conséquences : boutons
  entendus 0,2 s plus tard, plugin à enlever de la piste pour enregistrer.
- Le nettoyage passe avant les effets dans l'ordre des étapes.
- Les réglages et les affichages sont remis en face du son (5.2), y compris
  pour les modules de l'étape 2.
- Un seul réglage automatisable par nouveau module ; interrupteurs et
  Sensibilité des respirations enregistrés mais non automatisables ; Écoute
  non enregistré et un seul à la fois.
- Les trois modules allumés par défaut sur des valeurs douces, éteints dans
  les projets existants.
- Quantité des respirations conçue comme un plafond (les fortes d'abord) ;
  à 100 %, on s'arrête au bruit de fond de la prise plutôt qu'au silence.
- L'étape livrée en deux temps, le retard seul d'abord.
- Ordre dans la chaîne : Anti-pop, Bouche, Respirations, De-esser.
- Le de-esser ne réagit plus au bruit de fond seul.
- Presets : ce qu'ils règlent et ne règlent pas, « Par défaut », la mention
  « (modifié) », la liste indicative, l'arrivée en deux temps.
- La colonne « Nettoyage » en quatre lignes avec réglages en dessous.

## 11. Laissé au constructeur

- La valeur exacte du retard dans la fourchette, et la façon de retarder
  l'analyse, les réglages et les affichages.
- Les méthodes de détection et de réparation des trois modules, les durées
  de fondu, la profondeur et la forme des baisses ; l'ordre des trois
  modules peut changer si les mesures le justifient.
- Les plages, valeurs par défaut et courbes des nouveaux réglages ; leurs
  identifiants.
- Ce qu'on entend exactement en Écoute (comme pour le de-esser aujourd'hui,
  le son retiré peut continuer dans la suite de la chaîne).
- Le détail visuel de la colonne, la largeur qu'elle prend.
- La façon de reconnaître un projet d'avant cette étape.
- Le contenu exact des presets et la façon de les ranger dans le code.
- Les signaux de synthèse et l'outillage de mesure.
