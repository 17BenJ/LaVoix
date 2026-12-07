# LaVoix

Un plugin tout-en-un pour travailler les voix dans Ableton Live : de-esser intelligent, autotune qui trouve la gamme tout seul, et dix effets créatifs. Formats VST3 (Mac et Windows) et Audio Unit (Mac).

![Aperçu de la fenêtre](https://github.com/17BenJ/LaVoix/releases/download/dernier-build/apercu.png)

## Où on en est

**Étape 1 sur 5 — les fondations.** La fenêtre est complète et tous les réglages existent, mais **le son n'est pas encore traité** : la voix ressort telle qu'elle est entrée (seuls les gains d'entrée et de sortie agissent). Cette étape sert à vérifier que le plugin s'installe et s'ouvre bien dans Ableton.

| Étape | Contenu | État |
|---|---|---|
| 1 | Plugin installable, fenêtre complète, réglages enregistrés avec le projet | faite |
| 2 | De-esser et autotune (détection de la gamme, Écoute / Verrou) | à venir |
| 3 | Harmonies, Doubleur, Formant | à venir |
| 4 | Saturation, Lo-fi, Modulation, Stutter, Reverse, Delay, Reverb, préréglages | à venir |
| 5 | Réglage fin à l'oreille, d'après tes retours | à venir |

Le détail de ce qui est prévu se trouve dans le [document de conception](docs/superpowers/specs/2026-12-07-lavoix-design.md).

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
2. Active les dossiers système VST3. Sur Mac, active aussi les Audio Units.
3. Clique sur « Rescanner ».
4. LaVoix apparaît dans le navigateur, sous Plug-Ins. Glisse-le sur une piste audio.

### Mettre à jour

Télécharge la nouvelle archive et refais la même manipulation : la nouvelle version remplace l'ancienne, et tes projets gardent leurs réglages.

Pour savoir quelle version tu as : en haut de la fenêtre du plugin, à côté du nom, un petit code (par exemple `69cb308`) identifie la fabrication. Le même code figure sur la page de téléchargement.

### Pendant l'enregistrement

LaVoix est fait pour travailler une voix déjà enregistrée. Pour une prise, écoute-toi sans le plugin : à partir de l'étape 2, il ajoutera un léger retard, qu'Ableton compense tout seul au mixage mais qui gêne dans le casque pendant qu'on chante.

## Pour les curieux : fabriquer le plugin soi-même

Il faut CMake (3.22 ou plus récent) et un compilateur C++17. JUCE et Catch2 sont téléchargés automatiquement.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build --config Release
```

```bash
ctest --test-dir build -C Release --output-on-failure
```

À chaque envoi de code, GitHub refait tout cela pour Mac et Windows, lance les tests et le validateur [pluginval](https://github.com/Tracktion/pluginval), puis publie le résultat (voir [`.github/workflows/build.yml`](.github/workflows/build.yml)).

## Licence

LaVoix est distribué sous licence [AGPL-3.0](LICENSE). Il est construit avec [JUCE](https://juce.com).
