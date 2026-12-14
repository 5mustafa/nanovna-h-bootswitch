# SPDX-License-Identifier: GPL-3.0-or-later
"""dfu-util ile okunan 0x0801F000 sayfasındaki son deneme kaydını çöz."""
import struct, sys
sys.stdout.reconfigure(encoding="utf-8")
d = open(sys.argv[1], 'rb').read()
f = struct.unpack_from('<10I', d, 0)
names = ['magic','code','sd_type','fat_type','file_size','nclus','part_lba','orig_reset','file_reset','which']
if f[0] != 0x31575342: print('kayıt yok'); sys.exit()
codes = {0:'TAMAM',1:'SD başlatılamadı',2:'SD okuma hatası',3:'FAT bulunamadı/desteklenmiyor',4:'dosya yok',5:'dosya boyutu hatalı',6:'imaj başlığı hatalı',7:'flash hatası',8:'yazarken SD okuma hatası',9:'geçersiz uygulama vektörü'}
for n, v in zip(names, f): print(f'{n:11s} {v:#010x} {v}')
print('sonuç:', codes.get(f[1], '?'))
