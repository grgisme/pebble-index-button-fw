#!/bin/sh
# Link the harness against the button_core object the REAL firmware build produced
# (same compiler, same flags, built through the SDK CMake project), not a re-compile.
set -e
cd "$(dirname "$0")/.."
OBJ=${1:-../build/CMakeFiles/DA14531_App.dir/src/button_core.c.obj}
[ -f "$OBJ" ] || { echo "build the firmware first: $OBJ missing"; exit 1; }
arm-none-eabi-gcc -mcpu=cortex-m0plus -mthumb -Os -flto -ffunction-sections -fdata-sections -nostartfiles \
  -Wl,--gc-sections -Wl,-u,t_edge -Wl,-u,t_timer -Wl,-u,t_idle -Wl,-u,t_init -Wl,-u,t_ready -Wl,-u,t_stopped \
  -Wl,-u,t_failed -Wl,-u,t_conn -Wl,-u,t_disc -Wl,-u,t_cp -Wl,-u,t_clearlog -Wl,-Map,m0/m0.map -Tm0/link.ld \
  --specs=nano.specs --specs=nosys.specs -o m0/m0.elf m0/m0_hal.c "$OBJ" -lgcc -lc
arm-none-eabi-objcopy -O binary m0/m0.elf m0/m0.bin
arm-none-eabi-size m0/m0.elf
sha256sum "$OBJ" > m0/obj.sha256
