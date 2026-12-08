# LaVoix

Un plugin tout-en-un pour travailler les voix dans Ableton Live : de-esser intelligent, autotune qui trouve la gamme tout seul, et dix effets créatifs. Formats VST3 (Mac et Windows) et Audio Unit (Mac).

![Aperçu de la fenêtre](https://github.com/17BenJ/LaVoix/releases/download/dernier-build/apercu.png)

## Où on en est

**Étape 2 sur 5 — le de-esser et l'autotune.** Le plugin traite maintenant le son : le de-esser adoucit les « s » et l'autotune ramène les notes dans la gamme, qu'il trouve en écoutant la voix. Les dix effets créatifs sont déjà dans la fenêtre mais **n'agissent pas encore** : ils arrivent aux étapes 3 et 4.

| Étape | Contenu | État |
|---|---|---|
| 1 | Plugin installable, fenêtre complète, réglages enregistrés avec le projet | faite |
| 2 | De-esser et autotune (détection de la gamme, Écoute / Verrou) | faite |
| 3 | Harmonies, Doubleur, Formant | à venir |
| 4 | Saturation, Lo-fi, Modulation, Stutter, Reverse, Delay, Reverb, préréglages | à venir |
| 5 | Réglage fin à l'oreille, d'après tes retours | à venir |

Le détail de ce qui est prévu se trouve dans le [document de conception](docs/superpowers/specs/2026-12-07-lavoix-design.md).

## Comment s'en servir

Glisse LaVoix sur la piste de voix et lance la lecture.

**De-esser** (à gauche). Il repère tout seul les « s », « ch », « f » et les baisse au moment où ils passent, sans toucher au reste.

- **Quantité** : de combien les sifflantes sont baissées.
- **Douceur** : vers la gauche, le de-esser agit franchement, d'un coup, et relâche vite ; vers la droite, il dose selon la force du sifflement et relâche lentement (plus doux, plus naturel).
- **Écoute** : fait entendre uniquement ce qui est retiré, pour régler à l'oreille. À couper ensuite.
- La barre **Réduction** montre de combien de décibels le son est baissé à chaque sifflante.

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

LaVoix retarde le son de 0,2 seconde : le temps d'écouter la voix avant d'agir dessus. Ableton compense ce retard tout seul : à la lecture et à l'export, la voix reste calée sur le reste du morceau, et une automation tombe au bon endroit. Une seule chose à savoir : quand tu tournes un bouton pendant la lecture, tu entends le changement 0,2 seconde plus tard.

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

À chaque envoi de code, GitHub refait tout cela pour Mac et Windows, lance les tests et le validateur [pluginval](https://github.com/Tracktion/pluginval), puis publie le résultat (voir [`.github/workflows/build.yml`](.github/workflows/build.yml)).

## Licence

LaVoix est distribué sous licence [AGPL-3.0](LICENSE). Il est construit avec [JUCE](https://juce.com).
