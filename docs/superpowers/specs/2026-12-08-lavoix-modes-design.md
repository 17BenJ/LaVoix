# LaVoix — complément de conception n° 2 : les modes Live et Scan

Date : 2026-12-08

Ce document complète `2026-12-07-lavoix-design.md` (le « document
principal ») et `2026-12-07-lavoix-nettoyage-design.md` (le « complément
nettoyage »). Il décrit un **bouton de mode** et le nouveau mode **Scan**. Là
où les documents se contredisent, celui-ci l'emporte.

## 1. Intention

L'utilisateur a reçu l'étape 3 (anti-pop, respirations, bruits de bouche) et
demande :

> « met un bouton pour changer de mode (mode melodyne like (trouve un nom) et
> un mode live) »

Il avait déjà évoqué ce fonctionnement avant l'étape 3 : « une façon de
marcher un peu comme Melodyne, genre enregistrer, analyser et rejouer ».
L'idée avait alors été écartée comme trop grosse ; il la redemande, à côté du
fonctionnement actuel.

Pourquoi c'est utile, tel que le concepteur le comprend (l'utilisateur ne l'a
pas dit lui-même) :

- **Voir et corriger.** Les détections du nettoyage ont été réglées sur des
  sons de synthèse. Elles se tromperont sur de vraies voix. Aujourd'hui,
  quand LaVoix prend une consonne pour une respiration, la seule parade est
  de baisser un bouton pour toute la prise ou d'écrire une automation. Avec
  la prise affichée et chaque bruit repéré, un clic suffit.
- **Tout savoir d'avance.** En direct, LaVoix apprend le bruit de fond et le
  niveau du chant au fil de l'écoute : les premières secondes d'une lecture
  ou d'un export sont traitées moins bien que la suite. Une prise déjà
  écoutée est connue dès son premier instant.
- **Le même résultat à chaque fois.** En direct, ce que fait le nettoyage au
  début d'un export dépend de ce que le plugin a entendu juste avant. Une
  prise mémorisée est traitée pareil à chaque lecture et à l'export.

## 2. Ce que ça change pour l'utilisateur, en clair

- En haut de la fenêtre, un bouton à deux positions : **Live** et **Scan**.
- **Live** : exactement le plugin d'aujourd'hui. Il traite la piste pendant
  la lecture et ne retient rien de la prise.
- **Scan** : une bande « LA PRISE » apparaît dans la fenêtre.
  1. On appuie sur **Scanner**, on lance la lecture dans Ableton, on laisse
     passer la prise (ou le morceau entier) une fois, on arrête.
  2. La prise se dessine dans la bande, avec chaque respiration, chaque
     bruit de bouche et chaque pop que LaVoix a trouvé.
  3. On clique sur un bruit pour le **garder** ou le **retirer**.
  4. À chaque lecture et à l'export, LaVoix applique ce qui est affiché, dès
     le premier instant.
- Le son vient toujours de la piste : LaVoix mémorise ce qu'il a compris de
  la prise, pas un enregistrement. Si le clip est modifié ou déplacé, LaVoix
  s'en aperçoit, le montre dans la bande, et traite ce passage comme en Live
  jusqu'au prochain scan.
- Le retard du plugin ne change pas : 0,2 s dans les deux modes.
- Un projet enregistré avec une version précédente s'ouvre en Live et sonne
  pareil qu'avant.

## 3. Objectifs, non-objectifs, anti-objectifs

### Objectifs

- Un bouton de mode visible et sans ambiguïté ; changer de mode ne fait ni
  clic ni saut de son, et ne change pas le retard.
- **Scanner est simple** : un bouton, une lecture. On peut scanner tout le
  morceau en une fois ou seulement un passage ; un nouveau scan complète ou
  remplace ce qui était connu à cet endroit.
- **La prise se voit** : son contour, et chaque bruit trouvé à sa place, avec
  ce que LaVoix en fait (retiré ou laissé).
- **Chaque bruit se corrige d'un clic**, dans les deux sens : garder un bruit
  que LaVoix retire, retirer un bruit que LaVoix laisse. Un choix fait à la
  main l'emporte sur les réglages et se voit dans la bande.
- **Connu dès le premier instant** : dans un passage scanné, la première
  respiration avant le premier mot est traitée comme les autres, et le bruit
  de fond n'est jamais pris pour une respiration faute de l'avoir appris.
- **Reproductible** : dans un passage scanné, ce que retire le nettoyage est
  le même à chaque lecture, d'où qu'on parte, et à l'export.
- **Sûr** : une analyse mémorisée n'est jamais appliquée à un son qui n'est
  pas celui qui a été scanné.
- Les réglages gardent leur sens : Quantité et Sensibilité agissent sur une
  prise scannée sans qu'il faille la re-scanner.
- Le scan est enregistré avec le projet et ne l'alourdit pas.

### Non-objectifs

- **Un mode sans retard pour s'entendre en enregistrant ou jouer sur
  scène.** « Live » désigne ici le traitement en direct pendant la lecture,
  avec les 0,2 s de retard que Ableton compense. Voir la question ouverte en
  section 10.
- Enregistrer le son de la prise dans le plugin et le rejouer à la place de
  la piste (voir l'approche 1).
- Éditer la prise : déplacer, couper, étirer, changer une note à la main.
- Améliorer l'autotune ou le de-esser grâce au scan (décider chaque note en
  la connaissant en entier, afficher les notes dans la bande). À
  reconsidérer une fois le Scan éprouvé sur le nettoyage. Seule exception :
  le de-esser profite de ce que le scan sait de la voix (5.4).
- Ajouter à la main un bruit que LaVoix n'a pas trouvé du tout, ou changer
  les bords d'un bruit trouvé.
- Suivre un clip qu'on déplace, qu'on copie ailleurs ou dont on change le
  tempo : il faut re-scanner. De même pour les clips lancés en vue Session,
  qui ne suivent pas la position du morceau.
- Lire le clip directement dans Ableton, sans passe de scan (ARA 2, voir
  l'approche 3).
- Automatiser le mode ou le bouton Scanner.

### Anti-objectifs (ce qui en ferait un échec même si « ça marche »)

- Des décisions d'un ancien scan appliquées à une prise qui a changé : des
  trous dans les mots, des baisses au mauvais endroit.
- Un export qui ne sonne pas comme la lecture.
- Un projet qui ne sonne plus pareil après avoir été fermé et rouvert.
- Un projet Ableton qui grossit de plusieurs mégaoctets, ou qui devient lent
  à enregistrer, à cause du scan.
- Des clics ou des craquements pendant le scan, pendant que LaVoix
  « digère » la prise, ou en passant d'un passage scanné à un passage qui ne
  l'est pas.
- Une bande illisible : des marques trop petites pour être cliquées, ou si
  nombreuses qu'on ne voit plus la prise.
- Des choix faits à la main qui disparaissent sans prévenir.
- Un mode Scan dont on ne sait pas s'il agit : l'utilisateur doit toujours
  voir si le passage en cours est reconnu ou traité comme en Live.

## 4. Approches envisagées

### Pour le mode « à la Melodyne »

1. **Mémoriser le son et le rejouer.** C'est ce que fait Melodyne quand
   l'hôte ne lui donne pas accès au clip : le plugin enregistre la prise et
   la joue lui-même. Tout devient possible sur le son mémorisé. Mais le
   plugin joue alors **sa copie**, pas la piste : si le clip est modifié,
   on entend l'ancienne version sans comprendre pourquoi. Et le projet
   grossit de plusieurs mégaoctets par minute de prise.
2. **Mémoriser l'analyse, laisser le son venir de la piste (retenue).** Le
   plugin écoute la prise une fois et retient, instant par instant, ce qu'il
   y a trouvé, avec une empreinte du son pour le reconnaître. À la lecture,
   le son vient de la piste comme toujours ; le plugin sait seulement
   d'avance ce qui arrive. Si le son ne correspond plus à l'empreinte, il
   revient au fonctionnement Live. Le scan pèse quelques dizaines de
   kilooctets par minute. Limite : on ne peut que décider du sort de ce que
   LaVoix a trouvé, pas retoucher le son lui-même.
3. **ARA 2, la technique de Melodyne dans les hôtes récents.** Le plugin lit
   le clip directement : plus de passe de scan, et il suit le clip quand on
   le déplace. Mais Ableton ne la prendra en charge qu'à partir de Live 13,
   annoncé pour début 2027 et encore en bêta ; rien ne marcherait dans
   Live 11 ni 12, et le conteneur de développement n'a aucun hôte ARA pour
   la tester. À reconsidérer quand l'utilisateur sera sous Live 13 : la
   bande, les marques et la relecture du Scan resteraient, seule la passe de
   scan disparaîtrait.
4. **Apprendre seulement les niveaux de la prise** (bruit de fond, niveau du
   chant), sans rien retenir dans le temps. Très simple, mais rien à voir ni
   à corriger : ce n'est pas ce qui est demandé.

L'utilisateur laisse le choix du « comment » au concepteur. Le concepteur
retient l'approche 2 : elle donne ce qui fait l'intérêt du mode (voir,
corriger, savoir d'avance, résultat stable) sans le danger de l'approche 1,
qui tombe droit dans l'anti-objectif principal.

### Pour le mode Live

- **Le fonctionnement actuel, inchangé (retenu).** Rien à construire, aucun
  projet existant ne change.
- **Un vrai mode à faible retard**, pour s'entendre dans le casque. Il
  demande de refaire l'analyse et le moteur de hauteur pour qu'ils décident
  sans voir venir le son, avec un nettoyage moins fin. C'est un chantier
  séparé, que la demande ne réclame pas explicitement (section 10).

## 5. Ce que fait le plugin

### 5.1 Le bouton de mode

- Dans le bandeau du haut, à deux positions : **Live | Scan**.
- Enregistré avec le projet, non automatisable (il ne prend pas la dernière
  place libre des 64 réglages).
- Plugin posé sur une piste : **Live**. Projet d'une version précédente :
  **Live**.
- En Live, la bande « LA PRISE » est cachée et un scan déjà fait est
  conservé mais ignoré : on peut comparer les deux modes en basculant.
- En Scan sans aucun scan, le plugin se comporte comme en Live et la bande
  dit quoi faire (« Appuie sur Scanner, puis lance la lecture »).

### 5.2 Scanner

- **Scanner** arme l'écoute. Tant qu'Ableton ne joue pas, rien ne se passe
  (la bande dit « En attente de la lecture… »). Dès que la lecture démarre,
  LaVoix mémorise ce qui passe, avec sa position dans le morceau. Le scan
  s'arrête quand la lecture s'arrête ou quand on rappuie sur Scanner.
- Pendant le scan, le son sort comme en Live : on écoute normalement.
- LaVoix « digère » ensuite la prise en arrière-plan, sans jamais gêner le
  son. La bande montre que c'est en cours ; pour une prise de quelques
  minutes, c'est l'affaire de quelques secondes au plus.
- **Par morceaux.** Chaque scan s'ajoute à ce qui est déjà connu. Re-scanner
  un passage remplace ce qui était connu à cet endroit, et seulement là.
- **Les choix faits à la main survivent à un re-scan** là où la prise n'a
  pas changé : si un bruit de même nature est retrouvé au même endroit, il
  garde le choix qui lui avait été donné. Les choix qui ne retrouvent pas
  leur bruit sont abandonnés.
- **Effacer** oublie tout le scan et les choix faits à la main, après une
  confirmation.
- L'état « armé » n'est pas enregistré : un projet s'ouvre toujours désarmé,
  et un export ne scanne jamais.
- Une lecture en boucle pendant le scan ne pose pas de problème : le
  dernier passage entendu à un endroit est celui qui compte.

### 5.3 Ce que le scan retient

Pour chaque instant des passages scannés :

- ce que les trois modules de nettoyage y ont trouvé, **pour toutes les
  valeurs de Sensibilité** : c'est ce qui permet de tourner le bouton après
  coup sans re-scanner ;
- de quoi appliquer Quantité au moment de la lecture (par exemple le niveau
  d'une respiration par rapport au chant et au bruit de fond) ;
- une **empreinte** du son, qui sert à le reconnaître et à le dessiner ;
- ce que LaVoix apprend d'ordinaire au fil de l'écoute : niveau du chant,
  bruit de fond de la pièce, place des sifflantes de cette voix.

Et pour la prise : les choix faits à la main.

**Le son lui-même n'est pas conservé** au-delà du temps qu'il faut pour le
digérer.

Les décisions sont prises avec **les mêmes règles qu'en Live** : mêmes
protections des consonnes, des fins de mot, des débuts de note. La
différence est que la prise est connue : ce qui s'apprend en chemin est su
d'emblée. Là où les 0,2 s d'avance limitaient une décision en Live, le
constructeur peut faire mieux en Scan, sans y être obligé.

### 5.4 Rejouer

En mode Scan, pendant la lecture ou l'export, pour chaque instant :

- **Passage scanné et son reconnu** : les trois modules de nettoyage
  appliquent ce qui a été mémorisé, corrigé par les choix faits à la main et
  par les réglages du moment (5.6). Ils ne décident rien par eux-mêmes.
- **Sinon** (passage jamais scanné, son qui ne correspond pas à l'empreinte,
  lecture arrêtée, hôte qui ne donne pas la position) : les modules
  travaillent comme en Live.
- Le passage de l'un à l'autre se fait sans clic.

**Reconnaître le son.** LaVoix compare ce qui arrive à l'empreinte mémorisée
à cette position du morceau, pendant que le son attend ses 0,2 s. La
décision est donc prise avant que le son sorte : au démarrage de la lecture
au milieu d'un passage scanné, le tout premier son est déjà traité en Scan.

- La même prise jouée plus fort ou moins fort (gain du clip, bouton Entrée)
  reste reconnue.
- Une autre prise, la même prise décalée, coupée ou étirée, un silence à la
  place du son : non reconnus.
- En cas de doute, c'est non : mieux vaut traiter comme en Live que
  d'appliquer des décisions au mauvais endroit.

**Le reste de la chaîne.** L'autotune et les effets ne changent pas. Le
de-esser garde sa détection en direct, mais dans un passage reconnu il part
de ce que le scan sait de la voix (place des sifflantes, bruit de fond) au
lieu de le réapprendre.

**Le retard** reste de 0,2 s, déclaré à l'hôte, dans les deux modes, pendant
le scan et pendant la digestion.

### 5.5 La bande « LA PRISE »

Visible seulement en mode Scan, sur toute la largeur de la fenêtre, entre le
bandeau du haut et les colonnes.

```
┌────────────────────────────────────────────────────────────┐
│ LAVOIX      [ Live | Scan ]         Preset ▾   In ▮  Out ▮ │
├────────────────────────────────────────────────────────────┤
│ LA PRISE  [● Scanner] [Effacer]   ● reconnue        [−][+] │
│ ▁▃▆█▇▅▂▁ ▒▒▒▒ ▁▅▇█▆▃▁ ┃▁▂ ░░ ▃▆█▇▆▅▃ ╎ ▁▃▅▇▆▃ ▒▒▒▒▒ ▂▅▇█  │
│          resp.        ▲    resp.     clic       resp.      │
│                    lecture (laissée)                       │
├───────────────────┬────────────────────────────────────────┤
│ NETTOYAGE         │ AUTOTUNE                               │
│ …                 │ …                                      │
```

- **Ce qu'elle montre** : le contour de la prise dans le temps, la position
  de lecture, et une marque par bruit trouvé, de la couleur de son module :
  une plage pour une respiration, un trait pour un bruit de bouche ou un
  pop.
- **Deux aspects pour une marque** : *pleine* quand le bruit est retiré ou
  baissé, *estompée* quand il est laissé tel quel (parce que la Sensibilité
  ou la Quantité du moment ne le retiennent pas, ou parce que l'utilisateur
  l'a gardé). Une marque décidée à la main porte un signe distinctif.
- **Un clic sur une marque** inverse son sort : retiré ↔ laissé. Cela
  devient un choix fait à la main. Un autre geste simple rend la marque à
  LaVoix (« automatique ») ; un bouton ou un menu le fait pour toute la
  prise.
- **Au survol**, une bulle dit ce que c'est et ce qui lui arrive
  (« Respiration — retirée (ton choix) »).
- **Les passages non scannés** et **les passages où le son n'est plus
  reconnu** se distinguent du reste ; pour les seconds, la bande invite à
  re-scanner.
- **Un témoin** dit en permanence ce qui se passe à la position de lecture :
  « reconnue », « hors scan », « prise modifiée », « en attente de la
  lecture », « scan en cours », « analyse en cours ».
- **Après un export**, la bande garde une ligne de bilan jusqu'à l'export
  suivant : quelle part de ce qui a été rendu était reconnue (« Dernier
  export : prise reconnue à 100 % »). Pendant un export personne ne regarde
  le témoin ; c'est ce bilan qui dit si l'export a bien été traité en Scan.
  Il n'est pas enregistré avec le projet.
- **Échelle** : par défaut la bande montre une dizaine de secondes autour de
  la position de lecture, pour qu'une respiration soit assez large pour être
  cliquée ; on peut élargir jusqu'à voir toute la prise et resserrer.
  Pendant la lecture elle suit la position ; à l'arrêt on peut la faire
  défiler.
- La colonne « NETTOYAGE » garde ses barres d'activité et ses Écoute : ils
  montrent ce qui est retiré à l'instant, en Scan comme en Live.

### 5.6 Les réglages en mode Scan

- **Interrupteur d'un module éteint, ou son réglage automatisable à 0** :
  le module ne retire rien, choix faits à la main compris.
- **Sensibilité** (respirations, bouche) : décide quels bruits trouvés sont
  retirés quand l'utilisateur n'a rien choisi. Elle agit tout de suite, sans
  re-scanner, et les marques changent d'aspect en conséquence.
- **Quantité** (anti-pop, respirations) : comme en Live. Pour les
  respirations elle reste un plafond : une respiration plus douce que le
  plafond est laissée, et sa marque est estompée.
- **Un bruit retiré à la main** est retiré complètement (pour une
  respiration : ramenée au bruit de fond, comme à Quantité 100 %), quels que
  soient Sensibilité et le plafond.
- **Un bruit gardé à la main** ressort intact.
- **Écoute** fonctionne comme en Live.
- L'automation des réglages agit en face du son, comme en Live.

### 5.7 Ce qui est enregistré

- Avec le projet : le mode, le scan (5.3), les choix faits à la main,
  l'échelle de la bande.
- Jamais : l'état armé, le son de la prise.
- Le scan vaut pour la fréquence d'échantillonnage à laquelle il a été
  fait. Si elle change, le scan est conservé mais n'est plus reconnu, et la
  bande invite à re-scanner.

## 6. Contraintes

Celles des deux autres documents restent valables. S'y ajoutent :

- **Temps réel** : ni allocation, ni verrou, ni accès disque dans le
  traitement audio, y compris pendant le scan et quand un scan digéré est
  mis en service. La digestion se fait hors du traitement audio.
- **Taille** : le scan pèse moins de **100 ko par minute** de prise dans
  l'état enregistré. Le plugin accepte au moins **20 minutes** de prise
  scannée ; au-delà il le dit et n'efface rien.
- **Coût** : rejouer un scan ne coûte pas plus cher que le mode Live.
  Scanner non plus.
- **Latence** : 0,2 s, inchangée, quel que soit le mode ou l'état du scan.
- **Projets existants** : un état enregistré par une version précédente se
  recharge en Live, sans scan, et sonne pareil.
- **Ableton ne peut pas être essayé ici.** Le plugin apprend sa position
  dans le morceau par ce que l'hôte lui donne à chaque bloc (lecture en
  cours ou non, position). Ce qu'Ableton donne exactement en lecture, en
  boucle, à l'export et au gel d'une piste est supposé conforme aux
  standards VST3 et AU, et ne sera vérifié que chez l'utilisateur. D'où la
  livraison en deux temps (section 8).
- **Vue Session** : un clip lancé en vue Session ne suit pas la position du
  morceau ; il ne sera pas reconnu. La notice le dit : le Scan est fait pour
  la vue Arrangement.
- **Voix de l'utilisateur** : rien ne quitte sa machine. Le scan ne contient
  pas de son, et n'est écrit que dans son projet Ableton.

## 7. Vérification

Par des mesures rejouées à chaque fabrication, sur des sons de synthèse, avec
un faux hôte qui donne la position du morceau :

- **Fidélité au Live** : sur une prise où le mode Live a eu le temps
  d'apprendre, le Scan retire les mêmes bruits et protège les mêmes
  consonnes, à 1 dB près.
- **Dès le premier instant** : la respiration qui précède le premier mot est
  baissée d'au moins 40 dB à Quantité 100 % (en Live elle ne l'est pas) ; un
  bruit de fond présent dès le début n'est pas baissé.
- **D'où qu'on parte** : deux lectures lancées à deux endroits différents
  d'un passage scanné donnent le même son sur leur partie commune, à
  0,1 dB près.
- **Export** : un rendu hors temps réel donne le même son que la lecture.
- **Boucle** : une lecture qui boucle garde les bonnes décisions de part et
  d'autre du point de bouclage.
- **Son non reconnu** : une autre prise au même endroit, la même prise
  décalée de 50 ms, un silence : aucune décision mémorisée n'est appliquée,
  le résultat est celui du Live ; pas de clic aux transitions.
- **Même prise à un autre niveau** (6 dB de plus, 6 dB de moins) : reconnue.
- **Choix à la main** : un bruit gardé ressort identique à l'entrée ; une
  respiration faible retirée à la main descend au bruit de fond.
- **Réglages après coup** : Sensibilité et Quantité changés après le scan
  agissent sans re-scan, et le résultat reste proche de celui du Live aux
  mêmes réglages.
- **Re-scan** : re-scanner une prise inchangée conserve les choix faits à la
  main ; re-scanner un passage ne touche pas aux autres.
- **Projet** : un état enregistré puis rechargé donne le même son ; sa
  taille respecte la contrainte ; un état d'une version précédente se
  recharge en Live.
- **Changement de mode** pendant la lecture : pas de clic.
- **Latence** identique dans les deux modes, pendant le scan et la
  digestion.
- **Temps réel** : aucune allocation dans le traitement audio pendant le
  scan, la digestion et la relecture ; digestion d'une prise de cinq minutes
  mesurée.
- **Coût** de la relecture comparé à celui du Live.
- **Bande** : les marques apparaissent au bon endroit, changent d'aspect
  avec Sensibilité, s'inversent au clic ; le témoin dit le bon état ; le
  bilan d'export dit la part reconnue d'un rendu hors temps réel.
- `pluginval` en mode strict sur les trois systèmes, comme avant.

## 8. Étapes (remplace la liste du complément nettoyage)

1. **Fondations** — fait.
2. **De-esser et Autotune** — fait.
3. **Nettoyage** — fait.
4. **Effets liés à la voix** : Harmonies, Doubleur, Formant ; menu des
   presets et premiers presets. Inchangée, construite en premier parce que
   sa conception est déjà validée.
5. **Modes Live et Scan** : ce document. Son plan s'écrit une fois l'étape 4
   construite, sur le code tel qu'il sera alors (bandeau avec le menu des
   presets, état enregistré, fenêtre). Livrée en deux temps, **chacun avec
   son propre plan** :
   - d'abord le bouton de mode, le scan, la bande avec ses marques, le
     témoin « reconnue » et le bilan d'export, **sans rien changer au
     son** : l'utilisateur vérifie dans son Ableton que le scan se fait, que
     la prise est reconnue en lecture, en boucle et à l'export, et dit si la
     bande est lisible. Le travail s'arrête là et attend son retour ;
   - puis la relecture (5.4), les clics sur les marques et les réglages
     (5.6), planifiés d'après ce que ce premier essai aura appris sur
     Ableton.
6. **Les sept autres effets** et la liste complète des presets.
7. **Réglage à l'oreille** d'après les retours de l'utilisateur.

## 9. Décisions

### Prises par l'utilisateur

- Un bouton pour changer de mode, entre un mode « à la Melodyne »
  (enregistrer, analyser, rejouer) et un mode live.
- Le nom du mode « à la Melodyne » est laissé au concepteur.

### Prises par le concepteur (à corriger si besoin)

- Le nom **Scan** (autres noms envisagés : Studio, Capture, Mémoire).
- **Live = le fonctionnement actuel**, avec ses 0,2 s de retard ; pas de
  mode à faible retard (section 10).
- L'approche : mémoriser l'analyse et non le son ; revenir au Live quand le
  son n'est pas reconnu.
- Le Scan ne concerne que le nettoyage (et un peu le de-esser) ; l'autotune
  et les effets n'en profitent pas dans cette étape.
- On ne peut que changer le sort des bruits trouvés par LaVoix, pas en
  ajouter ni en redessiner.
- Un bruit retiré à la main est retiré complètement ; un module éteint ou à
  0 ne retire rien, choix à la main compris.
- Sensibilité et Quantité agissent après coup, sans re-scan.
- Le scan se fait par morceaux et les choix à la main survivent à un re-scan
  quand la prise n'a pas changé.
- Déplacer, copier ou étirer un clip, changer de fréquence
  d'échantillonnage : il faut re-scanner. Vue Session non prise en charge.
- Le mode n'est pas automatisable ; plugin neuf et anciens projets en Live.
- La bande n'apparaît qu'en mode Scan.
- L'ordre des étapes : les effets liés à la voix d'abord, le Scan ensuite,
  livré en deux temps, le second planifié après l'essai du premier dans
  Ableton.
- Le bilan gardé après un export, pour que la reconnaissance à l'export se
  vérifie dès la première livraison.

## 10. Question ouverte

**« Live » veut-il dire « sans retard » ?** Tel que conçu, le mode Live
garde 0,2 s de retard : parfait à la lecture, inutilisable pour s'entendre
dans le casque en enregistrant ou pour la scène. Le document principal avait
déjà posé la question et retenu « non » par défaut. Si l'utilisateur veut un
vrai mode à faible retard, c'est une étape de plus, à concevoir à part :
analyse et moteur de hauteur refaits pour décider sans voir venir le son,
nettoyage moins fin, et un retard qui change avec le mode.

## 11. Laissé au constructeur

- Ce que contient exactement le scan, son format, sa compression, la façon
  de l'enregistrer dans l'état du projet et de le garder lisible par les
  versions futures.
- La façon de mémoriser le son le temps de le digérer, de digérer hors du
  traitement audio, et de mettre le résultat en service sans à-coup.
- L'empreinte et la règle de reconnaissance : sa tolérance au niveau, le
  temps qu'il lui faut, ce qui se passe aux bords d'un passage scanné.
- La façon d'obtenir les décisions « pour toutes les valeurs de
  Sensibilité », et la finesse de ce « toutes » (un changement de
  Sensibilité doit rester progressif à l'oreille).
- La façon dont les modules appliquent une décision mémorisée, et la façon
  de garantir « d'où qu'on parte, le même son ».
- Ce qui est mieux décidé en Scan qu'en Live au-delà de l'apprentissage des
  niveaux.
- Le détail de la bande : sa hauteur, la façon de lui faire place dans la
  fenêtre, le dessin des marques, le geste qui rend une marque à
  l'automatique, les textes exacts du témoin et des bulles, l'échelle et le
  défilement.
- La durée maximale de prise scannée au-delà de 20 minutes, et le message
  quand elle est atteinte.
- Le faux hôte et les signaux de synthèse des tests.
