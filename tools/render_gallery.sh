#!/bin/bash
# Render every screen the emulator can shoot into a folder, plus an index.html
# gallery, so a change can be looked at before it is flashed.
#
#   bash tools/render_gallery.sh [OUT_DIR] [shot ...]
#
# OUT_DIR defaults to ../renders (next to the sketch folder, outside the repo).
# With no shot names it renders every --shot name the emulator knows. Unlike
# tools/make_screens.sh it never touches docs/screens/.
set -e
cd "$(dirname "$0")/.."
OUT="${1:-../renders}"
shift || true
mkdir -p "$OUT"

if [ -z "$(ls tools/sdcard/mons/*.bin 2>/dev/null)" ]; then
  echo "No sprites in tools/sdcard/mons; restoring them from web/*.pak..."
  python3 tools/unpack_bundle.py >/dev/null
fi

echo "Building the emulator..."
bash tools/emu/build.sh >/dev/null

SHOTS="$*"
if [ -z "$SHOTS" ]; then
  # the player-facing --shot names in tools/emu/main_sdl.cpp
  SHOTS="main egg region starter menu settings clock train speed quiz game steps today
         medals medals2 profile progress player player2 party box gallery gallery2 dexpick
         jukebox dance explore wild battle btlmenu btlmoves btlswitch gympick gyms gymfight
         win learn evopick movepick lan lanready lanbattle"
fi

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
done_list=""
for s in $SHOTS; do
  if tools/emu/tamapoke-emu --shot "$s" --out "$TMP/$s.ppm" >/dev/null 2>&1 &&
     sips -s format png "$TMP/$s.ppm" --out "$OUT/$s.png" >/dev/null 2>&1; then
    done_list="$done_list $s"
  else
    echo "  $s: failed"
  fi
done

{
  echo '<!doctype html><meta charset="utf-8"><title>TamaPoke renders</title>'
  echo '<style>body{font:14px system-ui;background:#1e1e1e;color:#ddd;margin:16px}'
  echo 'main{display:grid;grid-template-columns:repeat(auto-fill,minmax(240px,1fr));gap:16px}'
  echo 'figure{margin:0;text-align:center}img{width:100%;max-width:300px;border-radius:50%;background:#000}'
  echo 'figcaption{margin-top:4px}</style>'
  echo "<h1>TamaPoke renders</h1><p>$(git log -1 --format='%h %s' 2>/dev/null) &middot; $(date '+%Y-%m-%d %H:%M')</p><main>"
  for s in $done_list; do echo "<figure><img src=\"$s.png\" alt=\"$s\"><figcaption>$s</figcaption></figure>"; done
  echo '</main>'
} > "$OUT/index.html"

echo "Rendered $(echo $done_list | wc -w | tr -d ' ') screens -> $OUT/index.html"
