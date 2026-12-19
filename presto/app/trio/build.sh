#!/usr/bin/env bash
# R40.5 Splash. Build both BBC images locally before placing the A3000 child.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
app="$(cd "$here/.." && pwd)"
export ELITE_VERSION=bbc-auto-20261215
bash "$app/dual/build.sh"
cd "$app/build"
mkdir -p out
b=out/arc-child
arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -Os -ffreestanding -nostdlib \
  -DR39W_FLIGHT_TEST -DAPP_LOADED=1 -I"$here/api" -DARC_SPLASH \
  "$here/pilot.c" "$app/../elite_splash.c" \
  -Wl,--defsym=APP_SLOT_XIP=0x10eb7000,--defsym=APP_RAM_BASE=0x11740000,--defsym=APP_RAM_SIZE=0x40000 \
  -T "$app/app.ld" -Wl,-Map,"$b.map" -o "$b.elf"
arm-none-eabi-objcopy -O binary "$b.elf" "$b.raw"
python3 "$app/pack.py" "$b.raw" - "$b.bin"
python3 "$here/trio.py" dual/elite-agent.bin "$@"
mkdir -p trio
cp out/acorn-trio.bin trio/elite-agent.bin
cp out/arc-child.{elf,map} trio/
printf 'Install %s/trio/elite-agent.bin through the web panel.\n' "$PWD"
