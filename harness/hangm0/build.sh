#!/bin/sh
# Build the hang bodies for hang_m0.py with the firmware's CPU flags.
set -e
cd "$(dirname "$0")"
arm-none-eabi-gcc -mcpu=cortex-m0plus -mthumb -Os -nostartfiles -nostdlib -ffreestanding -Wl,-Tlink.ld -o hang_m0.elf hang_m0.c
arm-none-eabi-objcopy -O binary hang_m0.elf hang_m0.bin
