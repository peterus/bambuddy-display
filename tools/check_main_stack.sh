#!/bin/sh
# Worst-case main-thread stack of a firmware build (docs/zephyr.md, "Main
# thread stack"). The build must have been made with
#   -DEXTRA_CFLAGS=-fcallgraph-info=su -DEXTRA_CXXFLAGS=-fcallgraph-info=su
# and without ccache (CCACHE_DISABLE=1): a cache hit restores the object but
# not its .ci file.
# Usage: tools/check_main_stack.sh <build dir> [budget bytes]
# SPDX-License-Identifier: AGPL-3.0-or-later
set -eu
build=$1
# CONFIG_MAIN_STACK_SIZE is 16 KB. The estimate counts recursion (the JSON
# parser) once, and leaves out interrupt frames and the few calls it cannot
# resolve: half of the stack is the budget, the rest that margin.
budget=${2:-8192}
here=$(dirname "$0")
set --
# Function pointers of LVGL and Zephyr on the main thread's paths: what
# they point to in this firmware.
for m in sendto recvfrom connect sendmsg recvmsg setsockopt getsockopt close2 bind listen \
         accept getpeername getsockname ioctl; do
  set -- "$@" --link "VTABLE_CALL=sock_${m}_vmeth"
done
# --max-unresolved: the function pointers still unresolved on the paths from
# main() (154 on the 7", 166 on the 5" battery, mostly network and LVGL
# internals): a new one on the paths fails, to be resolved with --link.
exec python3 "$here/stack_report.py" "$build" --budget "$budget" --max-frame 2048 \
  --max-unresolved 175 \
  --source-root "$here/../src" --source-root "$here/../zephyr/app/src" \
  --exclude 'DemoClient|pocket::\{anonymous\}::(a1|p1s)\(' \
  --link 'timer_cb=lv_display_refr_timer' --link 'timer_cb=anim_timer' \
  --link 'timer_cb=lv_indev_read_timer_cb' \
  --link 'dispatch_cb=dispatch' \
  --link 'lv_draw_label_iterate_characters:cb=draw_letter_cb' \
  --link 'lv_draw_unit_draw_letter_internal$part$0:cb=draw_letter_cb' \
  --link 'get_glyph_bitmap=lv_font_get_bitmap_fmt_txt' \
  --link 'get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt' \
  --link 'event_cb=lv_obj_event' --link 'event_cb=lv_label_event' \
  --link 'flush_cb=_ZN6pocket8LvglView7flushCbEP13_lv_display_tPK9lv_area_tPh' \
  --link 'read_cb=_ZN6pocket8LvglView6readCbEP11_lv_indev_tP15lv_indev_data_t' \
  "$@"
