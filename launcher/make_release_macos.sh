#!/usr/bin/env bash
# Builds the macOS release: dist/OpenJamboree-v<version>-macOS-arm64.tar.xz
# Same layout as the Linux package (make_release.sh): the tracked source, recomplauncher.json at the top and
# tools/nsp_extract (self-contained osx-arm64). The player's Mac builds the runtime and the game
# (launcher/prepare.sh). No game files or keys. Works with BSD tar/cp on macOS.
#   launcher/make_release_macos.sh 0.1.0
set -euo pipefail
VERSION=${1:?version}
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
dotnet publish tools/nsp_extract -c Release -r osx-arm64 -o tools/nsp_extract/out-macos -v q
STAGE="dist/OpenJamboree-v$VERSION"
rm -rf "$STAGE"; mkdir -p "$STAGE/tools"
git ls-files -z | tar --null -T - -cf - | tar -C "$STAGE" -xf -
# the version in the launcher's done file, so an update runs the setup step again (bug 45)
sed "s/0\.0\.0-dev/$VERSION/g" recomplauncher.json > "$STAGE/recomplauncher.json"
# tools/nsp_extract is the source folder, so the binary goes where launcher/prepare.py looks second
mkdir -p "$STAGE/tools/nsp_extract/out"
cp tools/nsp_extract/out-macos/nsp_extract "$STAGE/tools/nsp_extract/out/nsp_extract"
chmod +x "$STAGE/tools/nsp_extract/out/nsp_extract" "$STAGE/launcher/prepare.sh"
for f in "$STAGE"/tools/build_*.sh; do chmod +x "$f"; done
cat > "$STAGE/README-macOS.txt" <<'TXT'
OpenJamboree for macOS (Apple Silicon)
Needs Homebrew and the Xcode command line tools (xcode-select --install). Then:
  brew install sdl3 cmake pkg-config python3 mesa
Mesa (OpenGL 4.6 through zink on KosmicKrisp, llvmpipe as fallback) is loaded at run time from Homebrew, not shipped here.
The first launch builds the runtime and the game from your own dump (20 to 40 minutes).
TXT
if find "$STAGE" -type f \( -name '*.nsp' -o -name '*.nca' -o -name '*.xci' -o -name '*.nso' -o -name '*.nro' -o -name '*.keys' \) | grep -q .; then
  echo "game files in the release" >&2; exit 1; fi
tar -C "$STAGE" -cJf "dist/OpenJamboree-v$VERSION-macOS-arm64.tar.xz" .
echo "dist/OpenJamboree-v$VERSION-macOS-arm64.tar.xz"
