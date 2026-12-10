# LaVoix

Un plugin tout-en-un pour travailler les voix dans Ableton Live : nettoyage de la prise (de-esser, anti-pop, respirations, bruits de bouche), autotune qui trouve la gamme tout seul, et dix effets créatifs. Formats VST3 (Mac et Windows) et Audio Unit (Mac).

![Aperçu de la fenêtre](https://github.com/17BenJ/LaVoix/releases/download/dernier-build/apercu.png)

![La fenêtre en mode Scan](https://github.com/17BenJ/LaVoix/releases/download/dernier-build/apercu-scan.png)

## Où on en est

**Étape 5 sur 7, deuxième partie — le mode Scan nettoie.** Le bouton **Live | Scan** du bandeau du haut choisit la façon de travailler. En mode Scan, le plugin écoute la prise une fois, en entier, et retient où se trouvent les respirations, les bruits de bouche et les pops. Quand tu la relis, il la reconnaît et **nettoie d'après ce qu'il a retenu** : le même résultat à chaque lecture, en boucle comme à l'export. Une bande « LA PRISE » montre chaque bruit, et **un clic sur une marque** garde ce bruit ou le fait retirer. Le mode Scan a été mis au point sans Ableton, avec un hôte simulé : c'est chez toi qu'il se vérifie. Ce qu'il faut regarder est décrit plus bas, sous [Le mode Scan](#le-mode-scan).

Le reste est comme à l'étape 4 : le nettoyage, l'autotune et trois effets créatifs fonctionnent (**Harmonies**, **Doubleur**, **Formant**), avec un premier menu de **presets**. Les sept autres effets sont dans la fenêtre, marqués « bientôt » : ils **n'agissent pas encore**.

| Étape | Contenu | État |
|---|---|---|
| 1 | Plugin installable, fenêtre complète, réglages enregistrés avec le projet | faite |
| 2 | De-esser et autotune (détection de la gamme, Écoute / Verrou) | faite |
| 3 | Nettoyage : anti-pop, respirations, bruits de bouche | faite |
| 4 | Harmonies, Doubleur, Formant, premiers presets | faite |
| 5 | Deux modes : Live (comme aujourd'hui) et Scan (le plugin écoute toute la prise avant de la corriger) | faite — à vérifier chez toi, dans Ableton |
| 6 | Saturation, Lo-fi, Modulation, Stutter, Reverse, Delay, Reverb, tous les presets | à venir |
| 7 | Réglage fin à l'oreille, d'après tes retours | à venir |

Le détail de ce qui est prévu se trouve dans le [document de conception](docs/superpowers/specs/2026-12-07-lavoix-design.md), son [complément sur le nettoyage](docs/superpowers/specs/2026-12-07-lavoix-nettoyage-design.md) et la [proposition pour les modes Live et Scan](docs/superpowers/specs/2026-12-08-lavoix-modes-design.md).

## Comment s'en servir

Glisse LaVoix sur la piste de voix et lance la lecture.

**Nettoyage** (à gauche). Quatre lignes, une par module : De-esser, Anti-pop, Respirations, Bouche. Chaque ligne a son interrupteur et un petit témoin qui montre ce que le module est en train de retirer : une barre pour les trois premiers, un point qui s'allume à chaque clic effacé pour la bouche. Clique sur une ligne pour afficher ses réglages juste en dessous.

*De-esser.* Il repère tout seul les « s », « ch », « f » et les baisse au moment où ils passent, sans toucher au reste.

- **Quantité** : de combien les sifflantes sont baissées.
- **Douceur** : vers la gauche, le de-esser agit franchement, d'un coup, et relâche vite ; vers la droite, il dose selon la force du sifflement et relâche lentement (plus doux, plus naturel).

*Anti-pop.* Un « pop », c'est le coup de souffle qui cogne le micro sur un « p » ou un « b ». LaVoix baisse le grave juste pendant le coup (environ un vingtième de seconde), puis le rend. Si une note est chantée au même instant, son grave baisse avec le coup pendant ce court moment ; le reste de la voix n'est pas touché.

- **Quantité** : de combien le coup est atténué. Vers la gauche, on l'entend encore un peu ; à fond, il disparaît presque. À 0, le module ne fait rien.

*Respirations.* Il reconnaît les prises d'air entre les phrases et les baisse en douceur, du début à la fin, sans toucher aux mots.

- **Quantité** : c'est un plafond. Vers le milieu, seules les respirations fortes sont baissées, et elles deviennent discrètes ; les petites restent comme elles sont. À fond, toutes les respirations reconnues sont retirées — ramenées au niveau du bruit de fond de la prise, pas plus bas, pour ne pas laisser un « trou ». À 0, le module ne fait rien.
- **Sensibilité** : ce qui compte comme une respiration. Vers la gauche, seulement les respirations évidentes ; vers la droite, aussi les courtes et les faibles, avec plus de risque de toucher une consonne soufflée (« f », « h », fin de mot).
- **Passages chuchotés** : dans un chuchotement, LaVoix ne peut pas toujours distinguer un mot d'un souffle. Sur ces passages, baisse Quantité à 0 (le réglage s'automatise).
- **Au tout début** : LaVoix apprend le niveau de la voix et le bruit de fond de la pièce en écoutant la prise. La respiration qui précède le tout premier mot n'est donc pas baissée. Et quand la prise arrive après un silence complet (juste après l'ouverture du projet, au début d'un export), il lui faut deux ou trois secondes de pauses pour connaître le bruit de fond : d'ici là, avec Quantité vers le haut, le bruit de fond peut être baissé en même temps que les respirations.

*Bouche.* Il efface les petits clics de lèvres, de langue ou de salive, dans les silences comme par-dessus une note tenue. Il ne retire que les quelques millièmes de seconde du clic.

- **Sensibilité** : vers la gauche, seulement les clics nets ; vers la droite, aussi les clics faibles, avec plus de risque d'adoucir un « t » ou un « k ». À 0, le module ne fait rien.

*Écoute* (sous les réglages de chaque ligne) : fait entendre uniquement ce que le module retire, pour régler à l'oreille.

- Une seule Écoute à la fois : en allumer une éteint les autres. La ligne qui est en Écoute est entourée en jaune, même quand tu regardes une autre ligne.
- Les Écoute de l'anti-pop, des respirations et de la bouche ne sont jamais enregistrées : à l'ouverture d'un projet elles sont éteintes. Et quand Ableton calcule un export, LaVoix n'en tient pas compte : une Écoute oubliée ne part pas dans le fichier. (Un export « en temps réel » fait exception : là, éteins-la avant.)
- Celle du de-esser, elle, est enregistrée avec le projet comme avant : pense à la couper.

*Automation.* Chaque module a un réglage qu'Ableton peut automatiser : Quantité pour le de-esser, l'anti-pop et les respirations, Sensibilité pour la bouche. Pour l'anti-pop, les respirations et la bouche, ce réglage à 0 revient à éteindre le module : c'est comme ça qu'on l'allume et l'éteint par automation. Leurs trois interrupteurs et la Sensibilité des respirations sont enregistrés avec le projet, mais ne s'automatisent pas.

*Niveau de la prise.* LaVoix reconnaît le chant en partie à son niveau. Si la voix est enregistrée très bas (crêtes sous −30 dB environ sur le vumètre d'entrée), les notes douces peuvent passer pour du silence : l'autotune ne les corrige pas, et l'anti-pop comme la bouche les traitent comme une pause. Monte alors le bouton Entrée jusqu'à ce que la voix crête entre −18 et −6 dB.

*Anciens projets.* Un projet enregistré avec une version précédente sonne comme avant : l'anti-pop, les respirations et la bouche y sont éteints. Allume-les ligne par ligne si tu veux nettoyer la prise. Sur une piste où tu poses LaVoix pour la première fois, ils sont allumés, sur des réglages doux.

**Autotune** (au centre).

- **Écoute** : le plugin cherche la gamme du morceau en écoutant la voix. Tant qu'il n'est pas sûr, il corrige vers la note la plus proche, toutes notes confondues. Dès qu'il a entendu assez de notes différentes (compte une dizaine de secondes de chant), il affiche la gamme trouvée et corrige dans cette gamme.
- **Verrou** : la gamme est fixée. Un clic sur « Verrou » reprend la gamme qui vient d'être trouvée ; tu peux aussi choisir toi-même la tonique et la gamme, ou cliquer sur les touches du clavier pour autoriser ou interdire une note.
- **Verrouille avant d'exporter.** En Écoute, le plugin se souvient de ce qu'il a entendu tant que le projet reste ouvert, mais il repart de zéro à chaque ouverture du projet : un export pourrait alors ne pas être corrigé comme tu l'as entendu. Une fois verrouillé, le résultat est le même à chaque fois.
- Un clic sur « Écoute » alors qu'on y est déjà fait repartir l'écoute de zéro (utile si le morceau change de gamme).
- **Vitesse** : à fond, la correction est immédiate ; plus bas, la note glisse en douceur vers la bonne hauteur.
- **Humaniser** : garde le vibrato et les petites variations des notes tenues, pour un résultat naturel. À 0, tout est aplati sur la note.
- **Pour l'effet « autotune » marqué** : Vitesse à 100 et Humaniser à 0. Aux réglages d'origine (50 et 50), la correction est volontairement douce : une note très courte n'est ramenée qu'en partie.
- **Quantité** : dose la correction, de 0 % (rien) à 100 % (la correction entière).
- Sur le clavier, un point montre la note chantée et un contour clair la note visée. En dessous, deux courbes : la note chantée (terne) et la note corrigée (en couleur).

**Presets** (en haut, à gauche des gains). Le menu PRESET donne d'un clic un style tout fait :

| Preset | Ce qu'il fait |
|---|---|
| Par défaut | Le plugin comme à l'ouverture : autotune doux, aucun effet |
| Naturel | Autotune discret, qui laisse vivre la voix |
| Pop moderne | Autotune franc et un léger doublage |
| Hard-tune | L'effet « autotune » marqué : la note saute d'un coup |
| Voix doublée | La voix épaissie par deux copies, à gauche et à droite |
| Chœur large | Tierce, quinte et octave basse, étalées dans la stéréo, plus le doublage |
| Robot | Hard-tune, une octave en dessous et un timbre un peu assombri |
| Voix grave | Le timbre descendu, la note inchangée |
| Voix d'hélium | Le timbre monté, la note inchangée |

- Un preset règle **le style** : les dix effets en entier, et le caractère de l'autotune (son interrupteur, Vitesse, Humaniser, Quantité).
- Il ne touche **jamais** à la gamme (tonique, gamme, Écoute / Verrou, clavier), à la colonne Nettoyage ni aux gains Entrée et Sortie : ça, c'est ta prise et ton morceau, pas un style.
- **(modifié)** s'affiche à côté du nom dès qu'un réglage de style n'est plus celui du preset — que tu l'aies tourné à la main ou qu'une automation l'ait déplacé. Rechoisis le preset pour retrouver ses réglages.
- **Par défaut** remet les effets et le caractère de l'autotune comme sur un plugin neuf.
- Le preset choisi est enregistré avec le projet. Le menu lui-même ne s'automatise pas ; chacun des réglages qu'il pose, oui.

**Effets créatifs** (en bas). Une tuile par effet : un clic sur la tuile affiche ses réglages, son interrupteur l'allume. Trois effets fonctionnent ; les sept marqués « bientôt » n'ont pas encore d'interrupteur — leurs réglages sont visibles, estompés, et ne changent rien au son pour l'instant.

*Harmonies.* Trois voix en plus, fabriquées à partir de la tienne, qui chantent avec toi.

- **Voix 1, Voix 2, Voix 3** : la note de chaque voix par rapport à la tienne (Tierce ↑, Quinte ↑, Octave ↓…). Les notes sont prises **dans la gamme de l'autotune** : une tierce est majeure ou mineure selon la note que tu chantes, comme le ferait un choriste.
- **Niveau 1, Niveau 2, Niveau 3** : le volume de chaque voix. À 0, la voix est coupée.
- **Largeur** : écarte les voix — la première à gauche, la deuxième à droite, la troisième au centre. À 0, tout est au centre.
- **Verrouille la gamme pour des harmonies stables.** En Écoute, tant que le plugin n'est pas sûr de la gamme (et aussi en gamme Chromatique), les intervalles sont fixes : la tierce est toujours majeure, par exemple. Quand il trouve la gamme, les harmonies s'y rangent, et une note peut donc changer en cours de route.
- Les harmonies suivent l'autotune : allumé, elles sont justes ; éteint, elles suivent ta voix telle qu'elle est chantée.
- Les consonnes et les souffles ne sont pas repris : seules les notes le sont. Un « s » ne se retrouve pas triplé.

*Doubleur.* Deux copies de ta voix, l'une à gauche, l'autre à droite, très légèrement désaccordées et décalées : comme si tu avais chanté la même prise trois fois.

- **Quantité** : le volume des deux copies. À 0, rien n'est ajouté.
- **Désaccord** : de combien les copies s'écartent de ta note, en centièmes de demi-ton — l'une un peu au-dessus, l'autre un peu en dessous. À 0, il ne reste que le décalage dans le temps.
- **Largeur** : à 100 %, une copie tout à gauche et l'autre tout à droite ; à 0, les deux au centre.
- Le doubleur, lui, reprend tout : consonnes et souffles compris.

*Formant.* Change le timbre de la voix sans changer la note : vers le bas, une voix plus grave, plus large ; vers le haut, une voix plus fine, jusqu'à l'effet « hélium ».

- **Formant** : de −12 à +12 demi-tons. Deux ou trois crans suffisent pour une couleur ; au-delà, c'est un effet.
- Seules les notes changent de timbre ; les consonnes restent comme elles sont.
- Le volume peut bouger avec le réglage (selon la voyelle, la voix ressort plus ou moins) : rattrape avec le bouton Sortie.

*Niveau.* Les harmonies et le doubleur s'ajoutent à ta voix : le son sort plus fort. Garde un œil sur le vumètre de sortie et baisse Sortie s'il monte trop.

*Anciens projets.* Un projet enregistré avant cette étape s'ouvre avec Harmonies, Doubleur et Formant éteints, quoi qu'aient dit leurs interrupteurs (ils ne faisaient rien alors) : il sonne comme avant.

*Limites connues de cette étape.*

- Les harmonies et le doubleur ont été réglés sur des voix de synthèse, pas encore à l'oreille sur de vraies prises : dis-moi ce que tu entends, c'est l'objet de l'étape 7.
- Sur les notes très graves (en dessous de 95 Hz environ, le bas d'une voix de basse), le Formant vers le grave est limité : à fond, le timbre descend moins que sur les autres notes.
- Sur les notes très aiguës, un Formant poussé à fond vers le bas peut faire perdre beaucoup de volume.
- En mono, les copies du doubleur se superposent à la voix : le son s'épaissit mais se colore aussi (un léger effet de chorus). Le doubleur est fait pour la stéréo.
- Allumer ou éteindre le Formant prend quelques centièmes de seconde, le temps d'un fondu : pas de clic, mais pas d'effet instantané non plus.
- Avec une gamme personnalisée de très peu de notes, l'autotune peut déplacer ta voix de plus de deux demi-tons. Une harmonie réglée loin (à l'octave, à la sixte) se rapproche alors d'une octave : elle chante la même note, plus près de ta voix, plutôt qu'une note à côté.

LaVoix retarde le son de 0,2 seconde : le temps d'écouter la voix avant d'agir dessus. Ableton compense ce retard tout seul : à la lecture et à l'export, la voix reste calée sur le reste du morceau, et une automation tombe au bon endroit. Une seule chose à savoir : quand tu tournes un bouton pendant la lecture, tu entends le changement 0,2 seconde plus tard.

## Le mode Scan

Le bouton **Live | Scan**, dans le bandeau du haut, choisit la façon de travailler.

- **Live** : comme jusqu'ici. Le plugin écoute et corrige au fil de la lecture.
- **Scan** : le plugin écoute d'abord la prise en entier, une fois, et retient où se trouvent les respirations, les bruits de bouche et les pops. Ensuite, chaque fois que tu relis la prise, il la reconnaît et nettoie d'après ce qu'il a retenu, au lieu de tout redécider en route. Trois choses y gagnent : le résultat est **le même à chaque lecture**, en boucle comme à l'export ; tu **vois d'avance**, dans une bande, chaque bruit et ce qui lui arrive ; et tu peux **décider bruit par bruit**, d'un clic.

Le mode Scan a été mis au point sans Ableton, avec un hôte simulé. Ce que seul un essai chez toi peut dire est listé à la fin de cette section.

*Pas à pas.*

1. Passe en **Scan**. La fenêtre s'agrandit : une bande « LA PRISE » apparaît sous le bandeau.
2. Clique sur **Scanner**. Le témoin, juste à côté, dit « en attente de la lecture… ».
3. Dans Ableton, en **vue Arrangement**, place-toi un peu avant le début de la prise et lance la lecture. Le témoin passe à « scan en cours » et une zone rouge avance dans la bande.
4. Arrête la lecture après la fin de la prise. Le scan se termine tout seul : la prise apparaît dans la bande, avec ses marques.
5. Relis la prise : le témoin dit « reconnue », et le nettoyage vient maintenant du scan.

Tu peux scanner en plusieurs fois (un couplet, puis un refrain) : chaque passage s'ajoute aux autres. Re-scanner un endroit remplace ce qui y était connu ; tes choix y sont gardés là où le même bruit est retrouvé au même endroit. **Effacer** (deux clics : le bouton demande confirmation) oublie tout, tes choix compris. Le scan et tes choix sont enregistrés avec le projet.

*Ce que le mode Scan fait au son.*

- Là où le témoin dit « **reconnue** » : l'anti-pop, les respirations et les bruits de bouche ne cherchent plus rien par eux-mêmes. Ils appliquent ce que le scan a retenu, corrigé par tes choix et par les réglages du moment. Le de-esser travaille comme en Live, mais il sait d'emblée où cette voix siffle. L'autotune et les effets ne changent pas.
- Partout ailleurs — endroit jamais scanné, prise modifiée ou décalée, scan en cours — le plugin travaille **comme en Live**. Dans le doute, c'est Live qui décide.
- Une réserve : le plugin reconnaît la prise à son volume et à son timbre, par tranches d'un centième de seconde. Si tu remplaces un bout de la prise par un autre qui lui ressemble beaucoup (la même phrase rechantée, par exemple), il peut prendre le début du nouveau bout pour l'ancien pendant une fraction de seconde, et y appliquer l'ancien nettoyage. Donc **re-scanne toujours un passage que tu as modifié**, même si le témoin y dit encore « reconnue » par moments.
- On passe de l'un à l'autre sans clic, et le retard reste de 0,2 seconde dans les deux modes.
- Repasser en **Live** garde le scan sans s'en servir : pratique pour comparer les deux.

*Décider bruit par bruit.*

- **Un clic sur une marque** inverse son sort. Un bruit qui partait est **gardé** : il ressort tel quel. Un bruit laissé est **retiré** autant que le module sait le faire, comme si son réglage était au maximum : une respiration descend jusqu'au bruit de fond, un bruit de bouche est effacé, un pop est atténué comme à Quantité 100 % (un pop ne disparaît jamais tout à fait, en Scan comme en Live). La marque porte alors un **point clair** : c'est ton choix, et Sensibilité et Quantité n'y changent plus rien — sauf à 0 ou module éteint, où plus rien n'est retiré (voir plus bas).
- **Clic droit** sur une marque (ou Ctrl-clic, ou Alt-clic) : elle redevient automatique — ce sont de nouveau les réglages qui décident.
- **Tout auto** (deux clics : le bouton demande confirmation) rend d'un coup toutes les marques aux réglages.
- Laisse la souris sur une marque : une bulle dit ce qui lui arrive et ce qu'un clic ferait.
- Tu peux cliquer pendant la lecture : le changement s'entend presque aussitôt.
- Le **Cmd-Z d'Ableton ne revient pas** sur ces clics, ni sur Effacer. Pour revenir sur un choix, re-clique la marque ou fais un clic droit ; un scan effacé se refait en re-scannant.

*Les réglages du Nettoyage en mode Scan.*

- **Sensibilité** (respirations, bruits de bouche) choisit, parmi les bruits trouvés, ceux qui partent quand tu n'as rien décidé. Elle agit tout de suite, sans re-scanner : les marques deviennent pleines ou estompées sous tes yeux.
- **Quantité** (anti-pop, respirations) agit comme en Live. Pour les respirations elle reste un plafond : une respiration plus douce que ce plafond est laissée, et sa marque est estompée.
- **Module éteint, ou son réglage à 0** (Quantité pour l'anti-pop et les respirations, Sensibilité pour les bruits de bouche) : il ne retire rien, tes choix compris. Ses marques sont estompées et ne répondent plus au clic ; la bulle dit pourquoi. Tes choix ne sont pas perdus : ils reviennent avec le module.
- **Écoute** et l'automation des réglages fonctionnent comme en Live.

*Ce que montre la bande.*

- Le **contour de la prise**, dans une zone un peu plus claire : ce qui a été scanné, à sa place dans le morceau — haut là où ça chante, plat dans les silences. Le trait blanc est la tête de lecture.
- Les **marques** : une plage pour une respiration, un trait surmonté d'un rond pour un bruit de bouche, un trait surmonté d'un carré pour un pop. Une marque est **pleine** quand le bruit est retiré ou baissé, **estompée** quand il est laissé tel quel. Un **point clair** au-dessus d'une marque (et un liseré clair autour d'une plage) : c'est toi qui as décidé.
- **− et +** : voir plus large, ou de plus près. Quand toute la prise tient dans la bande, elle reste en place et c'est la tête de lecture qui avance ; sinon la prise défile sous la tête de lecture. À l'arrêt, fais glisser la bande à la souris (ou à la molette) pour te promener dans la prise ; un clic sans glisser agit sur la marque.
- Le **témoin** dit où en est le plugin pendant la lecture :
  - « reconnue » : ce qu'il entend est bien la prise scannée, au même endroit — c'est le scan qui nettoie ;
  - « hors scan » : la lecture est à un endroit qui n'a pas été scanné ;
  - « prise modifiée » : le son n'est plus celui du scan. L'endroit passe en orange dans la bande : re-scanne ce passage ;
  - « prise décalée de N ms » : il retrouve la prise, mais un peu plus tôt ou plus tard que là où elle a été scannée (un clip qui a bougé) : re-scanne.
- Sous la bande, une ligne dit ce qu'il y a à savoir, le plus pressé d'abord : « Prise modifiée ici : re-scanne ce passage » ; « Un passage n'a pas pu être scanné : re-scanne-le » (l'ordinateur était trop occupé pendant le scan) ; ou, après un export, « **Dernier export : prise reconnue à 100 %** » — ou moins, avec le détail. Après un export, c'est cette ligne qui dit s'il a bien été traité en Scan. Le détail « hors scan : N % » est normal quand l'export contient des parties du morceau que tu n'as jamais scannées. Cette ligne parle du dernier export fait **en mode Scan**.

*Limites.*

- Le plugin reconnaît la prise à sa place dans le morceau : il lui faut la **vue Arrangement**. En vue Session (clips lancés à la volée), il ne la retrouvera pas.
- Si tu **déplaces, étires ou modifies** le clip après le scan, **re-scanne le passage**. En attendant, le plugin ne reconnaît normalement plus la prise à cet endroit : il la traite comme en Live, et le témoin dit « prise modifiée » ou « prise décalée ».
- **Fréquence d'échantillonnage.** Un scan vaut pour la fréquence à laquelle il a été fait. Si tu changes celle du projet, le témoin le dit (« scan fait à 44,1 kHz : Efface-le pour scanner à 48 kHz ») et Scanner reste grisé tant que l'ancien scan n'est pas effacé. Pour la même raison, **exporte à la fréquence du projet** : un export fait à une autre fréquence est traité comme en Live, et la ligne sous la bande le signale.
- Le plugin reconnaît la prise au son qu'il **reçoit**. Un effet placé avant lui sur la piste, s'il ne rend pas exactement le même son à chaque lecture (une modulation, par exemple), l'empêche de la reconnaître : mets LaVoix **en premier sur la piste**.
- Seule une lecture normale est scannée : un export ou un gel de piste ne scanne jamais.
- **30 minutes** de prise au plus. Au-delà, le témoin dit « scan plein (30 min) ».
- Un scan fait avec la version précédente reste valable : le projet s'ouvre avec.

*Ce que j'aimerais que tu regardes, et que tu me dises.*

1. Le scan se fait-il ? (témoin « scan en cours », puis la prise dans la bande.)
2. Le témoin dit-il « reconnue » : en lecture normale ? en boucle, y compris au moment où la boucle repart ? après avoir relancé la lecture ailleurs dans la prise ? En boucle, vois-tu une zone orange ou le message « Prise modifiée ici » près de la fin de la boucle, alors que tu n'as rien modifié ?
3. Après un export — et après un gel de piste — que dit la ligne « Dernier export » ?
4. La bande est-elle lisible ? Les marques tombent-elles sur les bons bruits ?
5. Le témoin dit-il parfois « prise décalée de N ms » ? De combien ? Et si tu ajoutes un autre plugin sur la piste, après LaVoix, est-ce que ça change ?
6. Après un scan, Ableton te propose-t-il d'enregistrer le projet quand tu le fermes ? Une fois le projet rouvert, la prise est-elle toujours dans la bande ?
7. Le son nettoyé est-il le même en lecture, en boucle et à l'export ? Entends-tu quelque chose au moment où une boucle repart, ou quand le témoin change ?
8. Un bruit gardé d'un clic reste-t-il gardé après avoir fermé et rouvert le projet ? Et après avoir re-scanné le passage ? Le clic droit sur une marque fonctionne-t-il dans Ableton ?
9. Clique un trait (bruit de bouche ou pop) **pendant la lecture** : le clic prend-il du premier coup ?
10. Remplace un bout de la prise par un autre, ou déplace le clip, **sans re-scanner** : que dit le témoin à cet endroit, et le son y est-il propre ?

## Télécharger

La dernière version fabriquée est toujours ici : **[LaVoix — dernière fabrication](https://github.com/17BenJ/LaVoix/releases/tag/dernier-build)**

- Mac : `LaVoix-macOS.zip` (Apple Silicon et Intel, macOS 10.15 ou plus récent)
- Windows : `LaVoix-Windows.zip` (64 bits)

## Installation

### macOS

1. Décompresse l'archive (double-clic). Un dossier `LaVoix-macOS` apparaît dans Téléchargements.
2. Ferme Ableton Live.
3. Ouvre l'application Terminal (Cmd + Espace, tape « Terminal », Entrée).
4. Copie ce bloc en entier, colle-le dans le Terminal et appuie sur Entrée :

```bash
cd "$(ls -dt ~/Downloads/LaVoix-macOS*/ | head -1)" && [ -d LaVoix.vst3 ] && [ -d LaVoix.component ] && mkdir -p ~/Library/Audio/Plug-Ins/VST3 ~/Library/Audio/Plug-Ins/Components && rm -rf ~/Library/Audio/Plug-Ins/VST3/LaVoix.vst3 ~/Library/Audio/Plug-Ins/Components/LaVoix.component && cp -R LaVoix.vst3 ~/Library/Audio/Plug-Ins/VST3/ && cp -R LaVoix.component ~/Library/Audio/Plug-Ins/Components/ && { xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/LaVoix.vst3 ~/Library/Audio/Plug-Ins/Components/LaVoix.component; killall -9 AudioComponentRegistrar 2>/dev/null; cd ~; rm -rf ~/Downloads/LaVoix-macOS*/; echo "LaVoix est installé"; } || echo "LaVoix n'a PAS été installé : dossier LaVoix-macOS introuvable ou incomplet dans Téléchargements"
```

   Si macOS demande d'autoriser Terminal à accéder au dossier Téléchargements, accepte.

5. Le Terminal répond « LaVoix est installé ». S'il répond autre chose, rien n'a été modifié : vérifie que l'archive est bien décompressée dans Téléchargements, puis recommence.

Pourquoi le Terminal ? LaVoix n'est pas enregistré auprès d'Apple (il faudrait un compte développeur payant). Sans cette ligne, macOS bloquerait le plugin à l'ouverture. Elle retire l'ancienne version s'il y en a une, copie les deux fichiers du plugin au bon endroit, lève le blocage de macOS — pour LaVoix uniquement — et supprime de Téléchargements le dossier décompressé, devenu inutile (l'archive `.zip` reste).

### Windows

1. Clic droit sur l'archive, puis « Extraire tout ».
2. Ferme Ableton Live.
3. Copie le dossier `LaVoix.vst3` (le dossier entier) dans `C:\Program Files\Common Files\VST3`. Accepte la demande d'autorisation ; remplace l'ancienne version s'il y en a une.

### Dans Ableton Live

1. Ouvre les Préférences (« Réglages » dans Live 12), onglet Plug-Ins.
2. Active les dossiers système VST3. Sur Mac, active aussi les Audio Units v2 (c'est le format de LaVoix sur Mac).
3. Clique sur « Rescanner ».
4. LaVoix apparaît dans le navigateur, sous Plug-Ins. Glisse-le sur une piste audio.

### Mettre à jour

Télécharge la nouvelle archive et refais la même manipulation : la nouvelle version remplace l'ancienne, et tes projets gardent leurs réglages.

Pour savoir quelle version tu as : en haut de la fenêtre du plugin, à côté du nom, un petit code (par exemple `69cb308`) identifie la fabrication. Le même code figure sur la page de téléchargement.

### Pendant l'enregistrement

LaVoix est fait pour travailler une voix déjà enregistrée. Son retard de 0,2 seconde, qu'Ableton compense tout seul à la lecture, s'entend nettement dans le casque pendant qu'on chante. Pour une prise :

- enregistre sur une piste sans LaVoix, ou retire-le de la piste le temps d'enregistrer — dans Ableton, un plugin simplement désactivé garde son retard ;
- si ton retour casque reste en retard parce que LaVoix tourne sur d'autres pistes, gèle ces pistes le temps de la prise (clic droit sur la piste, « Geler la piste »), ou coche « Latence réduite à l'écoute » dans le menu Options ;
- avec « Latence réduite à l'écoute », n'enregistre pas d'automation sur une piste armée : elle serait mal placée.

## Pour les curieux : fabriquer le plugin soi-même

Il faut CMake (3.22 ou plus récent) et un compilateur C++17. JUCE et Catch2 sont téléchargés automatiquement.

Sous Linux (pour les tests seulement, le plugin n'y est pas distribué), il faut d'abord ces paquets :

```bash
sudo apt-get install -y ninja-build xvfb xauth libasound2-dev libjack-jackd2-dev libfontconfig1-dev libfreetype-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libxi-dev
```

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build --config Release
```

```bash
ctest --test-dir build -C Release --output-on-failure
```

Sous Linux, les tests ouvrent la fenêtre du plugin : sans écran, lance-les avec `xvfb-run -a` devant la commande.

Pour écouter ou mesurer le traitement sans ouvrir Ableton, l'outil `lavoix_render` fait passer un fichier WAV (ou une phrase de synthèse, `demo`) dans le plugin :

```bash
cmake --build build --config Release --target lavoix_render
```

```bash
build/lavoix_render demo sortie.wav tuneLock=1 tuneKey=9 tuneScale=1 --spectrogramme spectrogramme.png
```

Les réglages du nettoyage que l'hôte ne voit pas se donnent de la même façon : `popOn=`, `breathOn=`, `mouthOn=` et `popListen=`, `breathListen=`, `mouthListen=` (0 ou 1), `breathSens=` (0 à 100).

Un preset se choisit par son nom ou son rang dans le menu, et `--stereo` joue un son mono sur une piste stéréo, comme le fait Ableton (les harmonies et le doubleur ont alors une gauche et une droite où s'étaler) :

```bash
build/lavoix_render demo choeur.wav preset="Chœur large" tuneLock=1 tuneKey=9 tuneScale=1 --stereo
```

À chaque envoi de code, GitHub refait tout cela pour Mac et Windows, lance les tests et le validateur [pluginval](https://github.com/Tracktion/pluginval), puis publie le résultat (voir [`.github/workflows/build.yml`](.github/workflows/build.yml)).

## Licence

LaVoix est distribué sous licence [AGPL-3.0](LICENSE). Il est construit avec [JUCE](https://juce.com).
