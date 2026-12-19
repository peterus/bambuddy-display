#!/usr/bin/env bash
# Generates the LVGL fonts of the GUI (src/ui/fonts/*.c) with lv_font_conv:
# pocket_compact_* for 320x240, pocket_wide_{compact_,,large_}* for the
# densities Kompakt / Normal / Groß of 800x480 (src/ui/theme.h).
#
# Text: Noto Sans (SIL Open Font License 1.1, LICENSES/OFL-1.1.txt),
# Latin-1 plus a few typographic characters (umlauts, ß, °, –, …).
# Icons: FontAwesome 5 Free Solid (font: SIL OFL 1.1), the copy shipped with
# LVGL (scripts/built_in_font/), merged into every font.
# The generated files are committed: neither CI nor the firmware build needs
# node. Run this only when the font set changes:
#
#   tools/gen_lv_fonts.sh [noto-dir] [fontawesome.woff]
#
# Icon code points must match src/ui/icons.h.
set -euo pipefail

NOTO=${1:-/usr/share/fonts/truetype/noto}
# Default: the LVGL checkout of the host tests (build/test, test/CMakeLists.txt).
FA=${2:-build/test/_deps/lvgl-src/scripts/built_in_font/FontAwesome5-Solid+Brands+Regular.woff}
OUT=src/ui/fonts
CONV=(npx -y lv_font_conv@1.5.3)

LATIN="0x20-0x7E,0xA0-0xFF"
EXTRA="–—…·•€→"
# Keep in sync with src/ui/icons.h.
ICONS="0xf009,0xf02f,0xf0ca,0xf783,0xf013,0xf0f3,0xf1eb,0xf2f1,0xf00c,0xf00d,\
0xf071,0xf06a,0xf05a,0xf030,0xf2c9,0xf017,0xf054,0xf053,0xf04c,0xf04b,0xf04d,\
0xf11e,0xf057,0xf058,0xf186,0xf185,0xf028,0xf019,0xf0e2,0xf05b,0xf1e6,0xf240,\
0xf242,0xf243,0xf244,0xf0e7,0xf5fd,0xf252,0xf061,0xf233,0xf084,0xf1c0,0xf1de,\
0xf2db,0xf576,0xf0c9"
HERO_CHARS="0123456789%:-–.,/ "

gen() {  # name size ttf [with icons] [chars instead of Latin-1]
  local name=$1 size=$2 ttf=$3 icons=${4:-} chars=${5:-}
  local args=(--bpp 4 --size "$size" --format lvgl --no-compress --lv-include lvgl.h
              --lv-font-name "$name" -o "$OUT/$name.c" --font "$NOTO/$ttf")
  if [[ -n $chars ]]; then
    args+=("--symbols=$chars")
  else
    args+=(-r "$LATIN" "--symbols=$EXTRA")
  fi
  if [[ -n $icons ]]; then
    args+=(--font "$FA" -r "$ICONS")
  fi
  "${CONV[@]}" "${args[@]}"
  # One switch per resolution: the CYD compiles the 320x240 set only, the
  # 800x480 boards all three densities (Kompakt / Normal / Groß).
  local guard=POCKET_UI_COMPACT
  [[ $name == pocket_wide_* ]] && guard=POCKET_UI_WIDE
  { echo "#ifdef $guard"; cat "$OUT/$name.c"; echo "#endif  // $guard"; } > "$OUT/$name.c.tmp"
  mv "$OUT/$name.c.tmp" "$OUT/$name.c"
  echo "$OUT/$name.c"
}

gen pocket_compact_small 12 NotoSans-Regular.ttf icons
gen pocket_compact_body 15 NotoSans-Regular.ttf icons
gen pocket_compact_bold 15 NotoSans-SemiBold.ttf icons
gen pocket_compact_title 19 NotoSans-SemiBold.ttf icons
gen pocket_compact_hero 34 NotoSans-Bold.ttf icons "$HERO_CHARS"
gen pocket_wide_small 18 NotoSans-Regular.ttf icons
gen pocket_wide_body 22 NotoSans-Regular.ttf icons
gen pocket_wide_bold 22 NotoSans-SemiBold.ttf icons
gen pocket_wide_title 28 NotoSans-SemiBold.ttf icons
gen pocket_wide_hero 56 NotoSans-Bold.ttf icons "$HERO_CHARS"
gen pocket_wide_compact_small 14 NotoSans-Regular.ttf icons
gen pocket_wide_compact_body 17 NotoSans-Regular.ttf icons
gen pocket_wide_compact_bold 17 NotoSans-SemiBold.ttf icons
gen pocket_wide_compact_title 23 NotoSans-SemiBold.ttf icons
gen pocket_wide_compact_hero 40 NotoSans-Bold.ttf icons "$HERO_CHARS"
gen pocket_wide_large_small 21 NotoSans-Regular.ttf icons
gen pocket_wide_large_body 26 NotoSans-Regular.ttf icons
gen pocket_wide_large_bold 26 NotoSans-SemiBold.ttf icons
gen pocket_wide_large_title 34 NotoSans-SemiBold.ttf icons
gen pocket_wide_large_hero 68 NotoSans-Bold.ttf icons "$HERO_CHARS"
