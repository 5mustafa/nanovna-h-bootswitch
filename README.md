# NanoVNA-H firmware seçici (bootswitch)

2.8" **NanoVNA-H** (STM32F072, 128 KB flash) için küçük bir açılış programı.
SD karttaki iki firmware arasında **bilgisayarsız** geçiş yapar: örneğin tüm
özellikleriyle stok [NanoVNA-D](https://github.com/DiSlord/NanoVNA-D) ve sahada
pratik anten analizörü [DipStick Lite](https://github.com/HamRadioDude/NanoVNA-DipStick).

> **English summary:** a 4 KB SD-card firmware switcher for the 2.8" NanoVNA-H
> (STM32F072). Hold the jog *up* at power-on to flash `STOCK.BIN`, *down* to flash
> `DIPSTICK.BIN`, nothing to boot normally. It lives in calibration slot 4, runs the
> official firmware images unmodified (only the reset vector is redirected), and can
> be write-protected with the chip's option bytes. GPL-3.0-or-later.

| Açılışta | Sonuç |
|---|---|
| Jog **yukarı** basılı | SD kökündeki `STOCK.BIN` çipe yazılır |
| Jog **aşağı** basılı | SD kökündeki `DIPSTICK.BIN` çipe yazılır |
| Hiçbir şey | Yüklü firmware normal açılır |
| Jog **içeri** basılı | ROM DFU modu (donanımsal, seçiciden bağımsız) |

Ekran: siyah + beyaz ilerleme çubuğu = yazıyor, **yeşil** = tamam (jog bırakılınca
yeni firmware açılır), **mor + N beyaz çizgi** = hata kodu N.

## Neden gerekli?

NanoVNA-H'de firmware kodu için 96 KB yer var. Stok NanoVNA-D bunun 95,5 KB'ını,
DipStick Lite 91,4 KB'ını kullanıyor; ikisini tek firmware'de birleştirmek mümkün
değil. SD kart program belleği olarak kullanılamaz (çip yalnızca kendi flash'ından
kod çalıştırır, 16 KB RAM'e de sığmaz). Bu proje kartı firmware deposu olarak
kullanıp seçilen firmware'i açılışta çipe yazar.

## Nasıl çalışır?

Flash düzeni (NanoVNA-D ve DipStick Lite ile aynı):

```
0x08000000  ┌──────────────────────────┐
            │ uygulama (≤ 96 KB)       │  STOCK.BIN / DIPSTICK.BIN buraya yazılır
0x08018000  ├──────────────────────────┤
            │ kalibrasyon slot 0..3    │  4 × 6 KB, değişmez
0x0801E000  ├──────────────────────────┤
            │ SEÇİCİ (4 KB)            │  slot 4'ün ilk iki sayfası, yazma korumalı olabilir
0x0801F000  ├──────────────────────────┤
            │ son deneme kaydı (2 KB)  │  slot 4'ün son sayfası
0x0801F800  ├──────────────────────────┤
            │ config (2 KB)            │  değişmez
0x08020000  └──────────────────────────┘
```

- Seçici, yazdığı imajın vektör tablosunda reset vektörünü (`vec[1]`) kendine
  (`0x0801E001`) yönlendirir; uygulamanın asıl reset adresini Cortex-M0'da
  kullanılmayan `vec[7]`'ye saklar. Firmware dosyaları **değiştirilmeden**,
  resmî hâlleriyle kullanılır.
- Her açılışta önce seçici çalışır. Düğmeye basılmamışsa GPIO'yu sıfırlayıp
  `vec[0]`/`vec[7]` ile uygulamayı başlatır (birkaç ms).
- Yazarken ilk sayfa en son, `vec[1]` de en son yazılır; her yarım sözcük geri
  okunarak doğrulanır.
- SD kart SPI modunda (SDv1, SDv2, SDHC), FAT16/FAT32 (MBR'li ya da bölümsüz)
  desteklenir; dosyalar kök dizinde 8.3 adla aranır.
- Uygulamanın yazılımla DFU'ya geçişi (`reset dfu`, menü) seçiciyle de çalışır:
  seçici `0x20003FF0`'daki sihirli sözcüğe dokunmaz.

**Bedeli:** stok firmware'de 5. kalibrasyon slotu kullanılamaz (DipStick Lite zaten
yalnızca 0-2'yi kullanıyor).

## Kurulum

Gerekenler: [dfu-util](https://dfu-util.sourceforge.net/) (Windows'ta
[DipStick Lite Windows kiti](https://github.com/HamRadioDude/NanoVNA-DipStick/releases/tag/lite-0.16)
içinde de var), Python 3, FAT16/FAT32 bir SD kart.

1. **Cihazı DFU'ya alın:** kapalıyken jog içeri basılıyken açın ve USB'ye bağlayın
   (ya da seri konsoldan `reset dfu`). `dfu-util -l` çıktısında
   `/0x08000000/064*0002Kg` görünmeli (128 KB'lık H). **H4'e kurmayın.**
2. **Önce tam yedek alın:**
   ```
   dfu-util -d 0483:df11 -a 0 -s 0x08000000:131072 -U h-backup.bin
   ```
3. **Seçiciyi yazın:**
   ```
   dfu-util -d 0483:df11 -a 0 -s 0x0801E000 -D prebuilt/bl.bin
   ```
4. **Başlangıç firmware'ini yamalayıp yazın** (seçicinin devreye girmesi için):
   ```
   python tools/patch.py NanoVNA-H_DipStick-Lite-0.16.bin app_patched.bin
   dfu-util -d 0483:df11 -a 0 -s 0x08000000:leave -D app_patched.bin
   ```
5. **SD kart dosyalarını hazırlayın:** `.\tools\get-firmware.ps1` iki dosyayı
   resmî sayfalarından indirip SHA-256 ile doğrular ve `SD-kart/` klasörüne koyar.
   `STOCK.BIN` ve `DIPSTICK.BIN`'i kartın köküne kopyalayın. Dosyaları aynı adla
   değiştirerek başka sürümler de kullanılabilir (NanoVNA-H için derlenmiş, ≤ 96 KB).
6. İsteğe bağlı: **yazma koruması** (aşağıda).

Jog yönleri cihaza göre ters olabilir; ilk denemede hangi dosyanın yazıldığına bakın.

## Yazma koruması (isteğe bağlı, önerilir)

Korumasız durumda stok firmware'de 5. slota kayıt yapmak ya da **Clear config /
Reset** seçiciyi siler ve cihaz açılmaz (DFU ile kurtarılır). Seçicinin 4 KB'ı
çipin option bytes'ındaki yazma korumasıyla kilitlenebilir (WRP3 bit 6):

```
dfu-util -d 0483:df11 -a 1 -s 0x1FFFF800:16 -U ob_mevcut.bin      # önce okuyun
dfu-util -d 0483:df11 -a 1 -s 0x1FFFF800:will-reset -D option-bytes/ob_protect_switcher.bin
```

`ob_protect_switcher.bin` = `aa 55 ff 00 ff 00 ff 00 ff 00 ff 00 ff 00 bf 40`.
Bu dosya **varsayılan option bytes'a sahip** bir çip içindir: okuduğunuz
`ob_mevcut.bin` `aa 55 ff 00 ff 00 ff 00 ff 00 ff 00 ff 00 ff 00` değilse dosyayı
kendi değerlerinizden türetin (yalnızca son iki baytı değiştirin).

> ⚠️ **İlk bayt çifti (RDP) her zaman `aa 55` olmalı.** `cc` değeri çipi
> **kalıcı olarak** kilitler; başka değerler okuma korumasını açar.

Korumayı kaldırmak (seçiciyi güncellemek ya da 128 KB tam yedeği geri yüklemek için):

```
dfu-util -d 0483:df11 -a 1 -s 0x1FFFF800:will-reset -D option-bytes/ob_no_protection.bin
```

## Hata kodları

| N | Anlamı | Uygulama |
|---|---|---|
| 1 | SD kart başlatılamadı | sağlam, 4 sn sonra açılır |
| 2 | SD okuma hatası | sağlam |
| 3 | FAT bulunamadı / FAT12 | sağlam |
| 4 | Dosya yok | sağlam |
| 5 | Dosya boyutu hatalı (< 1 KB ya da > 96 KB) | sağlam |
| 6 | İmaj başlığı geçersiz | sağlam |
| 7 | Flash silme/yazma hatası | **bozuk**: tekrar deneyin ya da DFU |
| 8 | Yazarken SD okuma hatası | **bozuk**: tekrar deneyin ya da DFU |
| 9 | Geçersiz uygulama vektörü | DFU ile yamalı firmware yazın |

Her denemenin ayrıntısı `0x0801F000`'a yazılır:

```
dfu-util -d 0483:df11 -a 0 -s 0x0801F000:64 -U st.bin
python tools/status.py st.bin
```

## Kaldırma

Herhangi bir resmî `.bin`'i DFU ile normal şekilde yüklemek yeterli: reset vektörü
artık seçiciyi göstermez, seçici atıl kalır. Tamamen eski hâle dönmek için önce
korumayı kaldırıp 2. adımdaki `h-backup.bin`'i `-s 0x08000000:leave -D` ile yazın.

## Derleme

```
./build.sh                      # arm-none-eabi-gcc PATH'teyse
TC=/c/arm-gcc/bin ./build.sh    # değilse
```

Çıktı `build/bl.bin`; 4096 baytı aşarsa betik hata verir. xPack
arm-none-eabi-gcc 15.2.1 ile `prebuilt/bl.bin` birebir aynı çıkar (3700 bayt).

## Test edilen donanım

- NanoVNA-H 2.8" (STM32F072, 128 KB), 128 MB SDv1 kart, FAT32 (1 KB küme)
- NanoVNA-D v1.2.46 ↔ DipStick Lite 0.16, iki yönde geçiş, `reset dfu`, yazma koruması

Başka kartlar ve ekran sürücüleri (ST7789) denenmedi; sonuçlarınızı paylaşın.

## Lisans ve teşekkür

- Bu proje: **GPL-3.0-or-later** (`LICENSE`).
- `third_party/cmsis/`: ARM CMSIS ve STMicroelectronics başlıkları, kendi BSD
  lisanslarıyla (dosya başlıklarında). Derlenmiş seçici bu başlıklardan türetilmiş
  sabitler içerir; ilgili telif bildirimleri bu dosyalardadır.
- [NanoVNA-D](https://github.com/DiSlord/NanoVNA-D) (DiSlord) ve
  [NanoVNA-DipStick](https://github.com/HamRadioDude/NanoVNA-DipStick) (HamRadioDude):
  flash düzeni, SD kart ve ekran ayrıntıları bu projelerden öğrenildi. Bu depo onların
  firmware dosyalarını içermez; `tools/get-firmware.ps1` resmî sürümlerini indirir.

Garanti yoktur; kendi sorumluluğunuzda kullanın. Seçici ROM DFU'ya dokunmadığı için
hatalı bir yazma her zaman DFU ile düzeltilebilir.
