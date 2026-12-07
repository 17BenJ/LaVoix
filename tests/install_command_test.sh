#!/usr/bin/env bash
# Rehearses the one-line macOS install command printed in
# packaging/INSTALLATION.txt, inside a throw-away home folder.
#
# Usage: tests/install_command_test.sh [shell]     (default: bash; macOS uses zsh)
#
# Nothing outside the temporary folder is touched. On Linux the Mac-only
# tools (xattr, killall) are replaced by stand-ins.
set -u

SHELL_UNDER_TEST="${1:-bash}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SUCCESS_LINE="LaVoix est installé"

COMMAND_LINE="$(grep -E '^cd ' "$ROOT/packaging/INSTALLATION.txt")"

if [ "$(printf '%s\n' "$COMMAND_LINE" | grep -c .)" -ne 1 ]; then
    echo "ÉCHEC : INSTALLATION.txt doit contenir exactement une ligne de commande commençant par « cd »"
    exit 1
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

STUBS="$WORK/stubs"
mkdir -p "$STUBS"
command -v xattr > /dev/null 2>&1 || printf '#!/bin/sh\nexit 0\n' > "$STUBS/xattr"
printf '#!/bin/sh\nexit 1\n' > "$STUBS/killall" # never touch real processes
chmod +x "$STUBS"/*

failures=0
checks=0

check() # <description> <command...>
{
    local description="$1"
    shift
    checks=$((checks + 1))

    if "$@" > /dev/null 2>&1; then
        echo "  ok    $description"
    else
        echo "  ÉCHEC $description"
        failures=$((failures + 1))
    fi
}

absent() { [ ! -e "$1" ]; }
holds() { [ "$(cat "$1" 2> /dev/null)" = "$2" ]; }
says_installed() { grep -qxF "$SUCCESS_LINE" "$1"; }
silent_about_success() { ! grep -qxF "$SUCCESS_LINE" "$1"; }

# A folder as the archive unpacks it, its plugin files marked with a version.
unpack() # <folder> <marker>
{
    mkdir -p "$1/LaVoix.vst3/Contents/MacOS" "$1/LaVoix.component/Contents/MacOS"
    echo "$2" > "$1/LaVoix.vst3/Contents/MacOS/LaVoix"
    echo "$2" > "$1/LaVoix.component/Contents/MacOS/LaVoix"
    echo "notice" > "$1/INSTALLATION.txt"
}

# What an earlier installation left in the plug-in folders.
installed_before() # <home> <marker>
{
    mkdir -p "$1/Library/Audio/Plug-Ins/VST3/LaVoix.vst3/Contents/MacOS" \
             "$1/Library/Audio/Plug-Ins/Components/LaVoix.component/Contents/MacOS"
    echo "$2" > "$1/Library/Audio/Plug-Ins/VST3/LaVoix.vst3/Contents/MacOS/LaVoix"
    echo "$2" > "$1/Library/Audio/Plug-Ins/Components/LaVoix.component/Contents/MacOS/LaVoix"
    echo "leftover" > "$1/Library/Audio/Plug-Ins/VST3/LaVoix.vst3/Contents/ancien-fichier"
}

new_home() # <name>
{
    local home="$WORK/$1"
    mkdir -p "$home/Downloads"
    echo "$home"
}

paste_command() # <home>  — output goes to <home>/terminal.txt, status to <home>/status
{
    (
        cd "$1" || exit 99
        HOME="$1" PATH="$STUBS:$PATH" "$SHELL_UNDER_TEST" -c "$COMMAND_LINE"
    ) > "$1/terminal.txt" 2>&1
    echo $? > "$1/status"
}

VST3="Library/Audio/Plug-Ins/VST3/LaVoix.vst3"
AU="Library/Audio/Plug-Ins/Components/LaVoix.component"

echo "Commande d'installation macOS, avec $SHELL_UNDER_TEST"

echo "README.md"
check "le README donne exactement la même commande" grep -qxF -- "$COMMAND_LINE" "$ROOT/README.md"

echo "Première installation"
H="$(new_home premiere)"
unpack "$H/Downloads/LaVoix-macOS" v1
echo "archive" > "$H/Downloads/LaVoix-macOS.zip"
paste_command "$H"
check "le VST3 est en place" holds "$H/$VST3/Contents/MacOS/LaVoix" v1
check "l'Audio Unit est en place" holds "$H/$AU/Contents/MacOS/LaVoix" v1
check "le Terminal confirme" says_installed "$H/terminal.txt"
check "le dossier décompressé est retiré de Téléchargements" absent "$H/Downloads/LaVoix-macOS"
check "l'archive téléchargée est conservée" holds "$H/Downloads/LaVoix-macOS.zip" archive

echo "Mise à jour, l'ancien dossier décompressé traînant encore"
H="$(new_home mise-a-jour)"
installed_before "$H" v1
unpack "$H/Downloads/LaVoix-macOS" v1
touch -t 202601010000 "$H/Downloads/LaVoix-macOS"
unpack "$H/Downloads/LaVoix-macOS 2" v2
touch -t 202606010000 "$H/Downloads/LaVoix-macOS 2"
paste_command "$H"
check "c'est la nouvelle version qui est installée (VST3)" holds "$H/$VST3/Contents/MacOS/LaVoix" v2
check "c'est la nouvelle version qui est installée (Audio Unit)" holds "$H/$AU/Contents/MacOS/LaVoix" v2
check "rien ne reste de l'ancienne version" absent "$H/$VST3/Contents/ancien-fichier"
check "le Terminal confirme" says_installed "$H/terminal.txt"
check "l'ancien dossier décompressé est retiré" absent "$H/Downloads/LaVoix-macOS"
check "le nouveau dossier décompressé est retiré" absent "$H/Downloads/LaVoix-macOS 2"

echo "Dossier décompressé incomplet"
H="$(new_home incomplet)"
installed_before "$H" v1
mkdir -p "$H/Downloads/LaVoix-macOS"
echo "notice" > "$H/Downloads/LaVoix-macOS/INSTALLATION.txt"
paste_command "$H"
check "la version déjà installée reste intacte (VST3)" holds "$H/$VST3/Contents/MacOS/LaVoix" v1
check "la version déjà installée reste intacte (Audio Unit)" holds "$H/$AU/Contents/MacOS/LaVoix" v1
check "le Terminal n'annonce pas une installation réussie" silent_about_success "$H/terminal.txt"

echo "Archive pas encore décompressée"
H="$(new_home rien)"
installed_before "$H" v1
echo "archive" > "$H/Downloads/LaVoix-macOS.zip"
paste_command "$H"
check "la version déjà installée reste intacte (VST3)" holds "$H/$VST3/Contents/MacOS/LaVoix" v1
check "la version déjà installée reste intacte (Audio Unit)" holds "$H/$AU/Contents/MacOS/LaVoix" v1
check "le Terminal n'annonce pas une installation réussie" silent_about_success "$H/terminal.txt"
check "l'archive téléchargée est conservée" holds "$H/Downloads/LaVoix-macOS.zip" archive

# Only a real Mac marks downloads as quarantined; check that the mark goes.
if [ "$(uname)" = "Darwin" ]; then
    echo "Blocage de macOS (quarantaine)"
    H="$(new_home quarantaine)"
    unpack "$H/Downloads/LaVoix-macOS" v1
    xattr -r -w com.apple.quarantine "0081;00000000;Safari;" "$H/Downloads/LaVoix-macOS"
    paste_command "$H"
    no_quarantine() { ! xattr -r -l "$1" | grep -q com.apple.quarantine; }
    check "le VST3 installé n'est plus bloqué" no_quarantine "$H/$VST3"
    check "l'Audio Unit installé n'est plus bloqué" no_quarantine "$H/$AU"
    check "le Terminal confirme" says_installed "$H/terminal.txt"
fi

echo
if [ "$failures" -eq 0 ]; then
    echo "Tout est bon ($checks vérifications)."
else
    echo "$failures vérification(s) en échec sur $checks."
    exit 1
fi
