#!/bin/sh
# Packages the built addon into dist/sen-gdscript-<version>-windows-x64.zip.
# The zip contains addons/godot_sen/ (with bin/ and licenses/): unzip it into a Godot project root.
# Run build.bat first. Needs SEN_RELEASE_DIR (for the license files).
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
: "${SEN_RELEASE_DIR:?set SEN_RELEASE_DIR to the Sen release root}"
ADDON="$ROOT/project/addons/godot_sen"
VERSION="$(sed -n 's/^version="\(.*\)"/\1/p' "$ADDON/plugin.cfg")"
NAME="sen-gdscript-$VERSION-windows-x64"
STAGE="$ROOT/build/package/$NAME"

# Only these go into bin/. The editor leaves working copies (~godot_sen.dll, *.TMP, pdbs) that must not ship.
BIN_FILES="godot_sen.dll core.dll kernel.dll util.dll spdlog.dll ether.dll"
for f in $BIN_FILES; do
  [ -f "$ADDON/bin/$f" ] || { echo "missing $ADDON/bin/$f: run build.bat first"; exit 1; }
done

rm -rf "$STAGE"
mkdir -p "$STAGE/addons"
cp -r "$ADDON" "$STAGE/addons/"
rm -rf "$STAGE/addons/godot_sen/bin"
mkdir -p "$STAGE/addons/godot_sen/bin"
for f in $BIN_FILES; do cp "$ADDON/bin/$f" "$STAGE/addons/godot_sen/bin/"; done

L="$STAGE/addons/godot_sen/licenses"
mkdir -p "$L/third_party"
cp "$ROOT/LICENSE" "$L/sen-gdscript.LICENSE.txt"
cp "$SEN_RELEASE_DIR/LICENSE.txt" "$L/sen.LICENSE.txt"
cp "$ROOT/extern/godot-cpp/LICENSE.md" "$L/godot-cpp.LICENSE.md"
cp -r "$SEN_RELEASE_DIR/foss_licenses/C++ (Conan)/." "$L/third_party/"

cat > "$STAGE/addons/godot_sen/INSTALL.txt" <<TXT
sen-gdscript $VERSION (Windows x64, Godot 4.7, Sen 0.7.2)

1. Unzip into your Godot project root, so that res://addons/godot_sen/ exists.
2. Requires the Microsoft Visual C++ 2015-2022 x64 runtime (usually already installed):
   https://aka.ms/vs/17/release/vc_redist.x64.exe
3. Open the project, Project > Project Settings > Plugins > enable "Godot Sen".
   This adds the "Sen" autoload and the "Sen" tab in the bottom panel, where you
   add FOM folders / STL files and click "Generate GDScript".
4. Runtime settings: Project Settings > sen/config.

Documentation: https://github.com/Sanmopre/sen-gdscript
TXT

mkdir -p "$ROOT/dist"
ZIP="$ROOT/dist/$NAME.zip"
rm -f "$ZIP"
python - "$STAGE" "$ZIP" <<'PY'
import os, sys, zipfile
stage, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for base, _, files in os.walk(os.path.join(stage, "addons")):
        for f in files:
            full = os.path.join(base, f)
            z.write(full, os.path.relpath(full, stage).replace(os.sep, "/"))
PY
echo "created $ZIP"
