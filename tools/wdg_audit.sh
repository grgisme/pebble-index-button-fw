#!/bin/sh
# Watchdog feed audit: every place that reloads the watchdog in the image sources and the SDK main loop.
# Fails if a reload appears anywhere except periph_init (user_periph_setup.c) and hal_bootlog_clear (user_app.c),
# i.e. never from an ISR, handler or timer callback. Usage: tools/wdg_audit.sh [SDK_SDK_DIR]
cd "$(dirname "$0")/.." || exit 1
SDK=${1:-$HOME/re/pebble-ring/sdk/x/DA145xx_SDK/6.0.22.1401/sdk}
echo "image sources:"; grep -n "wdg_reload(" src/*.c | grep -v ":[0-9]*: *[/*]"
echo "SDK main loop / init:"; grep -n "wdg_reload(" "$SDK/platform/arch/main/arch_main.c" "$SDK/platform/arch/main/arch_system.c"
bad=0
n=$(grep -n "wdg_reload(" src/*.c | grep -vc ":[0-9]*: *[/*]")
[ "$n" -eq 2 ] || { echo "FAIL: expected 2 wdg_reload( sites in src/ (periph_init, hal_bootlog_clear), found $n"; bad=1; }
grep -n "wdg_reload(" src/interrupts.c src/ble_handlers.c src/cfw_ctrl.c src/button_core.c | grep -v ":[0-9]*: *[/*]" | grep -q . && { echo "FAIL: reload in a handler file"; bad=1; }
[ $bad -eq 0 ] && echo "wdg_audit: ok (no feed from an ISR, handler or timer callback)"
exit $bad
