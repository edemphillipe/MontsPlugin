#!/bin/bash
# Installs the Guitar Studio Pro plugins (VST3 and AU) for the current user:
#   ~/Library/Audio/Plug-Ins/VST3/Guitar Studio Pro.vst3
#   ~/Library/Audio/Plug-Ins/Components/Guitar Studio Pro.component
# Double-click it in the .dmg (the first time: right-click > Abrir).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"
mkdir -p "$VST3_DIR" "$AU_DIR"

echo "Instalando os plugins do Guitar Studio Pro..."
rm -rf "$VST3_DIR/Guitar Studio Pro.vst3" "$AU_DIR/Guitar Studio Pro.component"
cp -R "$HERE/Guitar Studio Pro.vst3" "$VST3_DIR/"
cp -R "$HERE/Guitar Studio Pro.component" "$AU_DIR/"
# downloaded files are marked as "from the internet"; DAWs refuse to load unsigned plugins with that mark
xattr -dr com.apple.quarantine "$VST3_DIR/Guitar Studio Pro.vst3" "$AU_DIR/Guitar Studio Pro.component" 2>/dev/null || true
# makes Logic / GarageBand see the new AU without restarting the Mac
killall -9 AudioComponentRegistrar 2>/dev/null || true

echo
echo "Pronto:"
echo "  VST3: $VST3_DIR/Guitar Studio Pro.vst3"
echo "  AU:   $AU_DIR/Guitar Studio Pro.component"
echo
echo "Abra (ou reinicie) a sua DAW e procure por \"Guitar Studio Pro\" (fabricante MontsPlugin)."
echo "Pode fechar esta janela."
