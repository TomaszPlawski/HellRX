#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
HERE=$PWD
CC=${CC:-arm-none-eabi-gcc}
OBJCOPY=${OBJCOPY:-arm-none-eabi-objcopy}
APP_VMA=${APP_VMA:-0x20000280}

"$CC" -mcpu=cortex-m0plus -mthumb -Oz -fno-jump-tables -std=gnu11 \
  -ffreestanding -fno-builtin -fno-common -fomit-frame-pointer \
  -ffunction-sections -fdata-sections -Wall -Wextra -I.. \
  -nostdlib -nostartfiles -T app.ld -Wl,--defsym,APP_VMA="$APP_VMA" \
  -Wl,--gc-sections -Wl,-Map=HellRX.map -Wl,--build-id=none \
  -Wl,--no-warn-rwx-segments hellrx_app.c -lgcc -o HellRX.elf
"$OBJCOPY" -O binary HellRX.elf HellRX.bin
python3 ../pack_app.py HellRX.bin HellRX.app --name "Hell RX" --ver "0.2" \
  --api-min 3 --vma "$APP_VMA" --shortcut none --require beam2
size=$(wc -c < HellRX.bin)
if (( size > 4096 )); then
  echo "Hell RX does not fit in the 4 KiB overlay ($size bytes)" >&2
  exit 1
fi
echo "Built HellRX.app: $size bytes of overlay code/data"
