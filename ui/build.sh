#!/usr/bin/env bash
# Rebuilds the PocketJS bundles and their exported host profiles.
#
# PocketJS is not a Registry dependency: point POCKETJS_DIR at a checkout of
# pocket-nexus/pocketjs at the pinned commit (f4800cde1422c51cc2fe38b36f4234e40146610e)
# with its Bun dependencies installed, and BUN at that Bun binary.
#
# Chinese labels arrive from macropad.yaml at run time, so the bundle bakes a
# fixed glyph set instead of the strings in the source: POCKET_FONT_REGULAR is
# a CJK font file and POCKET_EXTRA_CHARS the characters that must be in the
# atlas. Labels outside that set render with a missing-glyph placeholder.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
POCKETJS_DIR="${POCKETJS_DIR:?set POCKETJS_DIR to the pocketjs checkout}"
BUN="${BUN:-bun}"
QUICKJS_SOURCE="${POCKETJS_QUICKJS_SOURCE:-$here/../managed_components/espressif__quickjs-ng/quickjs-ng}"

# The checked-in OFL subset covers the UI, built-in layout and original sample.
# A custom deck can supply its own full font and additional characters.
POCKET_FONT_REGULAR="${POCKET_FONT_REGULAR:-$here/fonts/DeckSans.ttf}"
POCKET_EXTRA_CHARS="$(PYTHONIOENCODING=utf-8 python "$here/../tools/ui_font.py")${POCKET_EXTRA_CHARS:-}"
# Native Windows Bun does not translate environment variables containing MSYS paths.
if command -v cygpath >/dev/null; then
    POCKET_FONT_REGULAR="$(cygpath -am "$POCKET_FONT_REGULAR")"
    QUICKJS_SOURCE="$(cygpath -am "$QUICKJS_SOURCE")"
fi

# The bundled CLI resolves fonts from CLI flags only; forward the two build
# options through its environment. The edit is idempotent.
compile_app="$POCKETJS_DIR/tools/compile-app.ts"
if ! grep -q "POCKET_FONT_REGULAR" "$compile_app"; then
    "$BUN" -e '
const path = process.argv[1];
const fs = require("node:fs");
let text = fs.readFileSync(path, "utf8");
const marker = "...(options.depfile ? [`--inputs-file=${inputsFile}`] : [])";
if (!text.includes(marker)) { console.error("compile-app.ts spawn line changed; patch the font flags manually"); process.exit(1); }
text = text.replace(marker, `...(process.env.POCKET_FONT_REGULAR ? [\`--font-regular=\${process.env.POCKET_FONT_REGULAR}\`] : []), ...(process.env.POCKET_EXTRA_CHARS ? [\`--extra-chars=\${process.env.POCKET_EXTRA_CHARS}\`] : []), ${marker}`);
fs.writeFileSync(path, text);
' "$compile_app"
fi

stage="$POCKETJS_DIR/.pocket-build/macropad-ui"
mkdir -p "$stage" "$here/dist"
cp "$here"/*.tsx "$here"/*.ts "$here"/*.json "$stage/"
cp -r "$here/icons" "$stage/"
mkdir -p "$stage/fonts"
cp "$here/fonts/"*.ttf "$stage/fonts/"

for variant in landscape portrait; do
    config="$stage/pocket.host.$variant.config.ts"
    out="$stage/.pocket-build/macropad-out/$variant"
    POCKETJS_QUICKJS_SOURCE="$QUICKJS_SOURCE" \
    POCKET_FONT_REGULAR="$POCKET_FONT_REGULAR" \
    POCKET_EXTRA_CHARS="$POCKET_EXTRA_CHARS" \
    "$BUN" "$POCKETJS_DIR/tools/pocket.ts" compile \
        --config "$config" \
        --project-root "$stage" \
        --outdir "$out" \
        --plan-dir "$out/plans" \
        --output "$out/macropad-$variant.pkb"
    "$BUN" "$POCKETJS_DIR/tools/pocket.ts" host export \
        --config "$config" \
        --out "$out/profile"
    # Publish only a complete bundle (idf.py may be reading it concurrently).
    tmp="$(mktemp "$here/dist/.macropad-$variant.XXXXXX")"
    cp "$out/macropad-$variant.pkb" "$tmp"
    mv -f "$tmp" "$here/dist/macropad-$variant.pkb"
    mkdir -p "$here/dist/$variant-profile"
    cp "$out/profile/pocket_profile.h" "$out/profile/pocket_profile.rs" \
        "$out/profile/pocket.host.json" "$here/dist/$variant-profile/"
    # The native runtime must use the same profile hash as the embedded PKB.
    header="$here/../main/profiles/$variant/pocket_profile.h"
    if ! cmp -s "$out/profile/pocket_profile.h" "$header"; then
        cp "$out/profile/pocket_profile.h" "$header"
    fi
done

echo "bundles and profiles updated in $here/dist"
