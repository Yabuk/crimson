#!/usr/bin/env bash
set -uo pipefail
cd "$(dirname "$0")"

BLOOD="$(command -v blood || echo "$HOME/.blood/bin/blood")"
MODE="${1:-}"
VERSION="${2:-}"
TAG="v$VERSION"
NAME="crimson"
ASSETS=(dist/crimson-demo-windows-x64.zip dist/crimson-demo-linux-x64.tar.gz)

usage() {
    echo "usage: ./release.sh check|dry|publish VERSION" >&2
    exit 2
}

[ "$#" -eq 2 ] || usage
[[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || usage
case "$MODE" in check|dry|publish) ;; *) usage ;; esac

FAILED=0
pass() { echo "ok   $1"; }
fail() { echo "FAIL $1"; FAILED=1; }
skip() { echo "skip $1"; }

COMMIT="$(git rev-parse HEAD)"
BRANCH="$(git symbolic-ref --short HEAD 2>/dev/null || echo HEAD)"

# Working tree.
if [ -z "$(git status --porcelain)" ]; then
    pass "working tree clean"
else
    fail "working tree clean"
fi

# Branch and remote position.
if [ "$MODE" = dry ]; then
    skip "on main and equal to origin/main (dry run on $BRANCH at ${COMMIT:0:12})"
elif [ "$BRANCH" = main ] && [ "$(git rev-parse origin/main 2>/dev/null || true)" = "$COMMIT" ]; then
    pass "on main and equal to origin/main"
else
    fail "on main and equal to origin/main (on $BRANCH at ${COMMIT:0:12})"
fi

# Manifest version.
MANIFEST_VERSION="$(sed -n 's/^[[:space:]]*version:[[:space:]]*"\([^"]*\)".*/\1/p' package.blood | head -n 1)"
if [ "$MANIFEST_VERSION" = "$VERSION" ]; then
    pass "package.blood version is $VERSION"
else
    fail "package.blood version is $VERSION (found '${MANIFEST_VERSION:-none}')"
fi

# No path dependencies in the root package manifest.
if grep -Eq 'source:[[:space:]]*\.Path' package.blood; then
    fail "no path dependencies in package.blood"
else
    pass "no path dependencies in package.blood"
fi

# Changelog dated section with text.
NOTES="$(awk -v v="$VERSION" '
    index($0, "## [" v "] - ") == 1 && $0 ~ /^## \[[^]]+\] - [0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]$/ {
        found = 1
        next
    }
    found && $0 ~ /^## \[/ { exit }
    found { print; if (NF) body = 1 }
    END { if (!found || !body) exit 1 }
' CHANGELOG.md)"
if [ "$?" -eq 0 ]; then
    pass "CHANGELOG.md has a dated section for $VERSION with text"
else
    fail "CHANGELOG.md has a dated section for $VERSION with text"
    NOTES=""
fi

# Tag absent locally and on origin.
if git rev-parse -q --verify "refs/tags/$TAG" >/dev/null 2>&1; then
    fail "tag $TAG does not exist locally"
else
    pass "tag $TAG does not exist locally"
fi
if remote_tags="$(git ls-remote --tags origin "refs/tags/$TAG" 2>&1)"; then
    if [ -n "$remote_tags" ]; then
        fail "tag $TAG does not exist on origin"
    else
        pass "tag $TAG does not exist on origin"
    fi
else
    fail "tag $TAG does not exist on origin (cannot query origin)"
fi

# Check and tests.
if output="$("$BLOOD" check 2>&1)"; then
    pass "blood check"
else
    fail "blood check"
    printf '%s\n' "$output" | tail -n 20 >&2
fi
# The GPU tests need a graphics card; run every other test in the package.
TEST_ARGS=()
while IFS= read -r line; do
    name="${line%% (depth *}"
    case "$name" in
        "a puppet follows its bones, wears its palette and comes undone along the thread") ;;
        "a soft vertex goes half way between the bones it is half way between") ;;
        "surface colors reach the G-buffer encoded as sRGB, so lighting reads back what the material says") ;;
        "the GPU draws, culls and survives scene changes") ;;
        *) TEST_ARGS+=(-k "$name") ;;
    esac
done < <("$BLOOD" test . --list 2>/dev/null | sed -n 's/^crimson\.//p')
if [ "${#TEST_ARGS[@]}" -gt 0 ] && output="$("$BLOOD" test . --timeout=300 --exact "${TEST_ARGS[@]}" 2>&1)"; then
    pass "blood test . (tests without a graphics card)"
else
    fail "blood test . (tests without a graphics card)"
    printf '%s\n' "${output:-}" | tail -n 20 >&2
fi

# Fetch and use the current commit from an empty package through .Git.
TMP="$(mktemp -d)"
cleanup() { rm -rf "$TMP"; }
trap cleanup EXIT
if [ "$MODE" = dry ]; then
    URL="$PWD"
else
    URL="$(git remote get-url origin)"
fi
if (cd "$TMP" && "$BLOOD" new app >/dev/null 2>&1) &&
   cat > "$TMP/app/package.blood" <<PKG &&
Package {
    name: "app"
    version: "0.1.0"
    entry: "app.main"
    deps: [
        Dep { name: "crimson", source: .Git { url: "$URL", rev: "$COMMIT" }, caps: [.Fs], allow_ffi: true },
    ]
}
PKG
   cat > "$TMP/app/main.blood" <<'MAIN' &&
namespace app

pub fn main() -> u8 {
    let v = crimson.vec3(1.0, 2.0, 3.0)
    if v.x == 1.0 && v.y == 2.0 && v.z == 3.0 { 0 } else { 1 }
}
MAIN
   output="$(cd "$TMP/app" && "$BLOOD" pkg lock 2>&1 && "$BLOOD" run 2>&1)"
then
    pass "an empty package fetches and uses $NAME at ${COMMIT:0:12} through .Git"
else
    fail "an empty package fetches and uses $NAME at ${COMMIT:0:12} through .Git"
    printf '%s\n' "${output:-}" | tail -n 20 >&2
fi

# What people download, built from this commit.
build_linux() {
    local stage="$TMP/linux/crimson-demo-linux-x64"
    mkdir -p "$stage" dist
    "$BLOOD" build crimson.demo.main --release -o "$stage/crimson-demo" || return 1
    pack_linux "$stage"
}
pack_linux() {
    local stage="$1"
    cp LICENSE "$stage/LICENSE"
    cat > "$stage/README.txt" <<'TXT'
Crimson demo for Linux x86-64

Run ./crimson-demo --window. It needs X11 (or XWayland), EGL, an OpenGL 4.6 driver
and glibc 2.38 or newer (Ubuntu 24.04, Fedora 39, Debian 13).

Keys:
  WASD, arrows, mouse drag   move and look around
  Q / E                      down / up
  Shift                      move faster
  T / G                      move the sun
  F1                         toggle GPU timings
  Esc                        close

./crimson-demo --help lists headless rendering options and scenes.
TXT
    tar -C "$(dirname "$stage")" --owner=0 --group=0 --numeric-owner -czf dist/crimson-demo-linux-x64.tar.gz "$(basename "$stage")"
}
build_assets() {
    local vc kits sdk stage zip
    build_linux || return 1
    vc="$(ls -d "/mnt/c/Program Files"*"/Microsoft Visual Studio/2022/"*"/VC/Tools/MSVC/"* 2>/dev/null | tail -n 1)"
    kits="/mnt/c/Program Files (x86)/Windows Kits/10"
    sdk="$(ls "$kits/Lib" 2>/dev/null | tail -n 1)"
    [ -n "$vc" ] && [ -n "$sdk" ] || { echo "Visual Studio Build Tools not found under /mnt/c"; return 1; }
    export LIB="$vc/lib/x64;$kits/Lib/$sdk/um/x64;$kits/Lib/$sdk/ucrt/x64"
    export INCLUDE="$vc/include;$kits/Include/$sdk/ucrt;$kits/Include/$sdk/um;$kits/Include/$sdk/shared"
    stage="$TMP/win"
    mkdir -p "$stage" dist
    "$BLOOD" build crimson.demo.main --release --target x86_64-pc-windows-msvc -o "$stage/crimson-demo.exe" || return 1
    cp LICENSE "$stage/LICENSE"
    cat > "$stage/README.txt" <<'TXT'
Crimson demo for Windows x64

Run crimson-demo.exe. It needs a Windows desktop with an OpenGL 4.6 driver.

Keys:
  WASD, arrows, mouse drag   move and look around
  Q / E                      down / up
  Shift                      move faster
  T / G                      move the sun
  F1                         toggle GPU timings
  Esc                        close

crimson-demo.exe --help lists headless rendering options and scenes.
TXT
    zip="dist/crimson-demo-windows-x64.zip"
    rm -f "$zip"
    python3 - "$stage" "$zip" <<'PY'
import os, sys, zipfile
stage, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for name in ("crimson-demo.exe", "LICENSE", "README.txt"):
        z.write(os.path.join(stage, name), name)
PY
}
if output="$(build_assets 2>&1)"; then
    pass "built ${ASSETS[*]}"
else
    fail "built ${ASSETS[*]}"
    printf '%s\n' "$output" | tail -n 20 >&2
fi
if [ -n "$(git status --porcelain)" ]; then fail "working tree still clean after building assets"; else pass "working tree still clean after building assets"; fi

if [ "$MODE" = check ]; then
    exit "$FAILED"
fi

ASSET_FILES=()
for f in "${ASSETS[@]}"; do
    [ -f "$f" ] && ASSET_FILES+=("$f")
done

if [ "$MODE" = dry ]; then
    echo "dry: publish would run:"
    echo "  git tag -a $TAG -m \"Release $VERSION\""
    echo "  git push origin $TAG"
    if [ "${#ASSET_FILES[@]}" -gt 0 ]; then
        echo "  gh release create $TAG --title $TAG --notes-file <changelog section> ${ASSET_FILES[*]}"
        for f in "${ASSET_FILES[@]}"; do
            echo "  asset $f ($(wc -c < "$f") bytes)"
        done
    else
        echo "  gh release create $TAG --title $TAG --notes-file <changelog section> (no assets)"
    fi
    exit "$FAILED"
fi

if [ "$FAILED" -ne 0 ]; then
    echo "release: checks failed, nothing published" >&2
    exit 1
fi

NOTES_FILE="$TMP/notes.md"
printf '%s\n' "$NOTES" > "$NOTES_FILE"
if ! git tag -a "$TAG" -m "Release $VERSION"; then
    echo "release: could not create tag $TAG" >&2
    exit 1
fi
if ! git push origin "$TAG"; then
    echo "release: could not push tag $TAG" >&2
    exit 1
fi
if ! gh release create "$TAG" --title "$TAG" --notes-file "$NOTES_FILE" "${ASSET_FILES[@]}"; then
    echo "release: could not create the GitHub release" >&2
    exit 1
fi
