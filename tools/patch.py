# SPDX-License-Identifier: GPL-3.0-or-later
"""Uygulama imajını seçici için yamala: vec[7] = asıl reset, vec[1] = seçici girişi."""
import struct, sys
sys.stdout.reconfigure(encoding="utf-8")
BL_ENTRY = 0x0801E001
src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
assert len(d) <= 0x18000, 'imaj 96 KB sınırını aşıyor'
sp, rst = struct.unpack_from('<II', d, 0)
orig = struct.unpack_from('<I', d, 28)[0] if rst == BL_ENTRY else rst
assert sp & 0xFFFFC000 == 0x20000000 and orig & 1 and 0x08000000 <= orig < 0x08000000 + len(d), 'geçersiz vektör'
struct.pack_into('<I', d, 28, orig)
struct.pack_into('<I', d, 4, BL_ENTRY)
open(dst, 'wb').write(d)
print(f'{dst}: {len(d)} bayt, asıl reset {orig:#x}')
