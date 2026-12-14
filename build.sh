#!/bin/sh
# Seçiciyi derler. arm-none-eabi-gcc PATH'te olmalı ya da TC ile klasörü verilmeli:
#   TC=/c/arm-gcc/bin ./build.sh
set -e
cd "$(dirname "$0")"
P="${TC:+$TC/}arm-none-eabi-"
mkdir -p build
"${P}gcc" -mcpu=cortex-m0 -mthumb -Os -ffreestanding -fno-builtin -ffunction-sections -fdata-sections \
  -Wall -Wextra -Wno-unused-parameter -Ithird_party/cmsis -DSTM32F072xB \
  -nostdlib -T src/bl.ld -Wl,--gc-sections -Wl,-Map=build/bl.map src/bl.c -lgcc -o build/bl.elf
"${P}objcopy" -O binary build/bl.elf build/bl.bin
"${P}size" build/bl.elf
SZ=$(wc -c < build/bl.bin)
[ "$SZ" -le 4096 ] || { echo "HATA: bl.bin 4096 baytı aşıyor ($SZ)"; exit 1; }
echo "build/bl.bin: $SZ bayt"
