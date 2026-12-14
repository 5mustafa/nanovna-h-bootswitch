/*
 * Copyright (c) 2026 nanovna-h-bootswitch contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version. See LICENSE.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 */
/*
 * NanoVNA-H (STM32F072, 128 KB) firmware seçici / firmware switcher
 *
 * Konum: 0x0801E000, 4 KB (5. kalibrasyon slotunun ilk iki sayfası).
 * Yüklü uygulamanın vektör tablosunda reset vektörü (vec[1]) bu programa
 * yönlendirilir, uygulamanın asıl reset adresi kullanılmayan vec[7]'de saklanır.
 *
 * Açılışta:
 *   jog YUKARI (PA3, LEVER2) basılı  -> SD kökündeki STOCK.BIN yazılır
 *   jog AŞAĞI  (PA1, LEVER1) basılı  -> SD kökündeki DIPSTICK.BIN yazılır
 *   hiçbiri                          -> yüklü uygulama normal başlatılır
 * (Jog içeri basılırsa donanım BOOT0 -> ROM DFU; bu kod hiç çalışmaz.)
 *
 * Ekran: siyah + beyaz ilerleme çubuğu = yazıyor, yeşil = tamam,
 *        mor + N beyaz çizgi = hata kodu N.
 * Her denemenin sonucu 0x0801F000 sayfasına (slot 4'ün son sayfası) yazılır,
 * dfu-util ile okunabilir.
 */
#include <stdint.h>
#include "stm32f072xb.h"

#define BL_ADDR      0x0801E000u
#define BL_ENTRY     (BL_ADDR | 1u)
#define STATUS_ADDR  0x0801F000u
#define APP_START    0x08000000u
#define APP_END      0x08018000u          /* 96 KB uygulama alanı */
#define PAGE_SIZE    2048u
#define STACK_TOP    0x20003F00u          /* 0x20003FF0 DFU sihirli sözcüğüne dokunma */

#define STATUS_MAGIC 0x31575342u          /* "BSW1" */

enum {
  E_OK = 0, E_SDINIT = 1, E_SDREAD = 2, E_FAT = 3, E_NOFILE = 4, E_SIZE = 5,
  E_HEADER = 6, E_FLASH = 7, E_READ2 = 8, E_VECTOR = 9
};

/* ---- pinler ---- */
#define PA_LEVER1    1    /* aşağı */
#define PA_LEVER2    3    /* yukarı */
#define PA_LCD_RST   15
#define PB_SCK       3
#define PB_MISO      4
#define PB_MOSI      5
#define PB_LCD_CS    6
#define PB_LCD_DC    7
#define PB_SD_CS     11

#define PIN_HI(port, n) ((port)->BSRR = (1u << (n)))
#define PIN_LO(port, n) ((port)->BRR  = (1u << (n)))

/* ---- durum ---- */
static uint8_t  sec[512];
static uint8_t  fsec[512];
static uint32_t fsec_lba;
static uint8_t  sd_block;                 /* 1: blok adresleme (SDHC) */
static uint8_t  sd_type;
static uint8_t  fat32;
static uint8_t  spc;                      /* sektör / küme */
static uint32_t part_lba, fat_start, root_start, root_secs, data_start, nclus, root_clus;

typedef struct {
  uint32_t magic, code, sd_type, fat_type, file_size, nclus, part_lba, orig_reset, file_reset, which;
} status_t;
static status_t st;

/* ---- yardımcılar ---- */
static void delay_ms(uint32_t ms) {
  /* HSI 8 MHz, ~4 çevrim/tur */
  while (ms--) for (volatile uint32_t i = 0; i < 2000; i++) ;
}
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

/* gcc'nin üretebileceği çağrılar için */
void *memset(void *d, int c, unsigned n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, unsigned n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }

/* ---- SPI1 (mod 3, 8 bit) ---- */
static void spi_speed(uint32_t br) {
  SPI1->CR1 &= ~SPI_CR1_SPE;
  SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_CPOL | SPI_CR1_CPHA | br;
  SPI1->CR2 = (7u << SPI_CR2_DS_Pos) | SPI_CR2_FRXTH;
  SPI1->CR1 |= SPI_CR1_SPE;
}
static uint8_t spi_x(uint8_t b) {
  while (!(SPI1->SR & SPI_SR_TXE)) ;
  *(volatile uint8_t *)&SPI1->DR = b;
  while (!(SPI1->SR & SPI_SR_RXNE)) ;
  return *(volatile uint8_t *)&SPI1->DR;
}
static void spi_wait(void) { while (SPI1->SR & SPI_SR_BSY) ; }

static void hw_init(void) {
  RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
  /* çıkışlar önce yüksek */
  PIN_HI(GPIOB, PB_LCD_CS); PIN_HI(GPIOB, PB_SD_CS); PIN_HI(GPIOB, PB_LCD_DC); PIN_HI(GPIOA, PA_LCD_RST);
  GPIOB->MODER = (GPIOB->MODER
                  & ~((3u << PB_SCK*2) | (3u << PB_MISO*2) | (3u << PB_MOSI*2) |
                      (3u << PB_LCD_CS*2) | (3u << PB_LCD_DC*2) | (3u << PB_SD_CS*2)))
                 | (2u << PB_SCK*2) | (2u << PB_MISO*2) | (2u << PB_MOSI*2)
                 | (1u << PB_LCD_CS*2) | (1u << PB_LCD_DC*2) | (1u << PB_SD_CS*2);
  GPIOB->AFR[0] &= ~((0xFu << PB_SCK*4) | (0xFu << PB_MISO*4) | (0xFu << PB_MOSI*4)); /* AF0 */
  GPIOB->OSPEEDR |= (3u << PB_SCK*2) | (3u << PB_MOSI*2);
  GPIOB->PUPDR = (GPIOB->PUPDR & ~(3u << PB_MISO*2)) | (1u << PB_MISO*2);
  GPIOA->MODER = (GPIOA->MODER & ~(3u << PA_LCD_RST*2)) | (1u << PA_LCD_RST*2);
  spi_speed(0); /* /2 = 4 MHz */
}

/* ---- LCD (ILI9341 / ST7789, varsayılan dikey 240x320) ---- */
static void lcd_cmd(uint8_t c, const uint8_t *d, uint32_t n) {
  PIN_LO(GPIOB, PB_LCD_CS);
  PIN_LO(GPIOB, PB_LCD_DC);
  spi_x(c);
  PIN_HI(GPIOB, PB_LCD_DC);
  while (n--) spi_x(*d++);
  spi_wait();
  PIN_HI(GPIOB, PB_LCD_CS);
}
static void lcd_init(void) {
  static const uint8_t colmod = 0x55;
  PIN_LO(GPIOA, PA_LCD_RST); delay_ms(10);
  PIN_HI(GPIOA, PA_LCD_RST); delay_ms(120);
  lcd_cmd(0x11, 0, 0); delay_ms(120);   /* SLPOUT */
  lcd_cmd(0x3A, &colmod, 1);            /* 16 bit */
  lcd_cmd(0x29, 0, 0);                  /* DISPON */
}
static void lcd_rect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t color) {
  uint8_t a[4];
  a[0] = x0 >> 8; a[1] = x0; a[2] = x1 >> 8; a[3] = x1; lcd_cmd(0x2A, a, 4);
  a[0] = y0 >> 8; a[1] = y0; a[2] = y1 >> 8; a[3] = y1; lcd_cmd(0x2B, a, 4);
  uint32_t n = (uint32_t)(x1 - x0 + 1) * (y1 - y0 + 1);
  PIN_LO(GPIOB, PB_LCD_CS);
  PIN_LO(GPIOB, PB_LCD_DC);
  spi_x(0x2C);
  PIN_HI(GPIOB, PB_LCD_DC);
  while (n--) { spi_x(color >> 8); spi_x(color); }
  spi_wait();
  PIN_HI(GPIOB, PB_LCD_CS);
}
#define C_BLACK   0x0000
#define C_WHITE   0xFFFF
#define C_GREEN   0x07E0
#define C_MAGENTA 0xF81F   /* RGB/BGR değişiminden etkilenmez */
static void lcd_fill(uint16_t c) { lcd_rect(0, 0, 239, 319, c); }

/* ---- SD (SPI modu) ---- */
static void sd_deselect(void) { spi_wait(); PIN_HI(GPIOB, PB_SD_CS); spi_x(0xFF); }
static int sd_select(void) {
  PIN_LO(GPIOB, PB_SD_CS);
  spi_x(0xFF);
  for (uint32_t i = 0; i < 50000; i++) if (spi_x(0xFF) == 0xFF) return 1;
  sd_deselect();
  return 0;
}
static uint8_t sd_cmd(uint8_t cmd, uint32_t arg) {
  uint8_t r;
  if (cmd & 0x80) {
    cmd &= 0x7F;
    r = sd_cmd(55, 0);
    if (r > 1) return r;
  }
  sd_deselect();
  if (!sd_select()) return 0xFF;
  spi_x(0x40 | cmd);
  spi_x(arg >> 24); spi_x(arg >> 16); spi_x(arg >> 8); spi_x(arg);
  spi_x(cmd == 0 ? 0x95 : cmd == 8 ? 0x87 : 0x01);
  if (cmd == 12) spi_x(0xFF);
  uint8_t n = 10;
  do r = spi_x(0xFF); while ((r & 0x80) && --n);
  return r;
}
static int sd_init(void) {
  uint8_t ocr[4];
  PIN_HI(GPIOB, PB_LCD_CS);
  spi_speed(SPI_CR1_BR_2);             /* /32 = 250 kHz */
  PIN_HI(GPIOB, PB_SD_CS);
  for (int i = 0; i < 10; i++) spi_x(0xFF);
  sd_type = 0; sd_block = 0;
  if (sd_cmd(0, 0) == 1) {
    if (sd_cmd(8, 0x1AA) == 1) {
      for (int i = 0; i < 4; i++) ocr[i] = spi_x(0xFF);
      if (ocr[2] == 0x01 && ocr[3] == 0xAA) {
        uint32_t t = 1000;
        while (sd_cmd(0x80 | 41, 1u << 30) && --t) delay_ms(1);
        if (t && sd_cmd(58, 0) == 0) {
          for (int i = 0; i < 4; i++) ocr[i] = spi_x(0xFF);
          sd_block = (ocr[0] & 0x40) ? 1 : 0;
          sd_type = sd_block ? 3 : 2;
        }
      }
    } else {
      uint8_t c = (sd_cmd(0x80 | 41, 0) <= 1) ? (0x80 | 41) : 1;
      uint32_t t = 1000;
      while (sd_cmd(c, 0) && --t) delay_ms(1);
      if (t && sd_cmd(16, 512) == 0) sd_type = 1;
    }
  }
  sd_deselect();
  spi_speed(0);                        /* 4 MHz */
  return sd_type != 0;
}
static int sd_read(uint32_t lba, uint8_t *buf) {
  int ok = 0;
  if (!sd_block) lba <<= 9;
  if (sd_cmd(17, lba) == 0) {
    uint8_t t = 0xFF;
    for (uint32_t i = 0; i < 100000 && t == 0xFF; i++) t = spi_x(0xFF);
    if (t == 0xFE) {
      for (int i = 0; i < 512; i++) buf[i] = spi_x(0xFF);
      spi_x(0xFF); spi_x(0xFF);
      ok = 1;
    }
  }
  sd_deselect();
  return ok;
}

/* ---- FAT16 / FAT32 (salt okunur) ---- */
static int is_vbr(const uint8_t *b) {
  return (b[0] == 0xEB || b[0] == 0xE9) && le16(b + 11) == 512 && b[13] && !(b[13] & (b[13] - 1));
}
static int fat_mount(void) {
  if (!sd_read(0, sec)) return E_SDREAD;
  if (le16(sec + 510) != 0xAA55) return E_FAT;
  part_lba = 0;
  if (!is_vbr(sec)) {
    part_lba = le32(sec + 0x1C6);
    if (!sd_read(part_lba, sec)) return E_SDREAD;
    if (le16(sec + 510) != 0xAA55 || !is_vbr(sec)) return E_FAT;
  }
  spc = sec[13];
  uint32_t rsv = le16(sec + 14), nfat = sec[16], rootent = le16(sec + 17);
  uint32_t tot = le16(sec + 19); if (!tot) tot = le32(sec + 32);
  uint32_t fsz = le16(sec + 22); if (!fsz) fsz = le32(sec + 36);
  if (!rsv || !nfat || !fsz) return E_FAT;
  root_secs  = (rootent * 32 + 511) / 512;
  fat_start  = part_lba + rsv;
  root_start = fat_start + nfat * fsz;
  data_start = root_start + root_secs;
  uint32_t meta = rsv + nfat * fsz + root_secs;
  if (tot <= meta) return E_FAT;
  nclus = (tot - meta) / spc;
  if (nclus < 4085) return E_FAT;      /* FAT12 desteklenmiyor */
  fat32 = nclus >= 65525;
  root_clus = fat32 ? le32(sec + 44) : 0;
  fsec_lba = 0xFFFFFFFFu;
  st.fat_type = fat32 ? 32 : 16;
  st.nclus = nclus;
  st.part_lba = part_lba;
  return E_OK;
}
static int clus_ok(uint32_t c) { return c >= 2 && c < nclus + 2; }
static uint32_t clus_lba(uint32_t c) { return data_start + (c - 2) * spc; }
/* sonraki küme; hata/son = 0 */
static uint32_t fat_next(uint32_t c) {
  uint32_t off = fat32 ? c * 4 : c * 2;
  uint32_t lba = fat_start + (off >> 9);
  if (lba != fsec_lba) {
    if (!sd_read(lba, fsec)) return 0;
    fsec_lba = lba;
  }
  uint32_t v = fat32 ? (le32(fsec + (off & 511)) & 0x0FFFFFFFu) : le16(fsec + (off & 511));
  return clus_ok(v) ? v : 0;
}
/* kök dizinde 8.3 ad ara: 1 bulundu, 0 yok, <0 hata */
static int dir_scan(const uint8_t *s, const char *name, uint32_t *clus, uint32_t *size) {
  for (int e = 0; e < 512; e += 32) {
    const uint8_t *d = s + e;
    if (d[0] == 0) return -100;          /* dizin sonu */
    if (d[0] == 0xE5 || (d[11] & 0x0F) == 0x0F || (d[11] & 0x18)) continue;
    int k = 0;
    while (k < 11 && d[k] == (uint8_t)name[k]) k++;
    if (k == 11) {
      *clus = ((uint32_t)le16(d + 20) << 16) | le16(d + 26);
      if (!fat32) *clus &= 0xFFFF;
      *size = le32(d + 28);
      return 1;
    }
  }
  return 0;
}
static int find_file(const char *name, uint32_t *clus, uint32_t *size) {
  int r;
  if (!fat32) {
    for (uint32_t i = 0; i < root_secs; i++) {
      if (!sd_read(root_start + i, sec)) return E_SDREAD;
      r = dir_scan(sec, name, clus, size);
      if (r == 1) return E_OK;
      if (r < 0) return E_NOFILE;
    }
    return E_NOFILE;
  }
  uint32_t c = root_clus;
  for (uint32_t guard = 0; clus_ok(c) && guard < 4096; guard++) {
    for (uint32_t i = 0; i < spc; i++) {
      if (!sd_read(clus_lba(c) + i, sec)) return E_SDREAD;
      r = dir_scan(sec, name, clus, size);
      if (r == 1) return E_OK;
      if (r < 0) return E_NOFILE;
    }
    c = fat_next(c);
  }
  return E_NOFILE;
}

/* sıralı dosya okuyucu */
static uint32_t rd_clus, rd_sec, f_first;
static void rd_open(void) { rd_clus = f_first; rd_sec = 0; }
static int rd_next(uint8_t *buf) {
  if (!clus_ok(rd_clus)) return 0;
  if (!sd_read(clus_lba(rd_clus) + rd_sec, buf)) return 0;
  if (++rd_sec == spc) { rd_sec = 0; rd_clus = fat_next(rd_clus); }
  return 1;
}

/* ---- flash ---- */
static void flash_wait(void) { while (FLASH->SR & FLASH_SR_BSY) ; FLASH->SR = FLASH_SR_EOP | FLASH_SR_PGERR | FLASH_SR_WRPERR; }
static void flash_unlock(void) {
  if (FLASH->CR & FLASH_CR_LOCK) { FLASH->KEYR = FLASH_KEY1; FLASH->KEYR = FLASH_KEY2; }
}
static int addr_writable(uint32_t a) {
  return (a >= APP_START && a < APP_END) || (a >= STATUS_ADDR && a < STATUS_ADDR + PAGE_SIZE);
}
static int flash_erase(uint32_t a) {
  if (!addr_writable(a)) return 0;
  flash_wait();
  FLASH->CR = FLASH_CR_PER;
  FLASH->AR = a;
  FLASH->CR = FLASH_CR_PER | FLASH_CR_STRT;
  flash_wait();
  FLASH->CR = 0;
  return *(volatile uint32_t *)a == 0xFFFFFFFFu;
}
static int flash_write(uint32_t a, const uint8_t *d, uint32_t n) {
  for (uint32_t i = 0; i < n; i += 2) {
    uint16_t v = d[i] | ((i + 1 < n ? d[i + 1] : 0xFF) << 8);
    if (!addr_writable(a + i)) return 0;
    if (v == 0xFFFF) continue;
    FLASH->CR = FLASH_CR_PG;
    *(volatile uint16_t *)(a + i) = v;
    flash_wait();
    FLASH->CR = 0;
    if (*(volatile uint16_t *)(a + i) != v) return 0;
  }
  return 1;
}
static void status_save(uint32_t code) {
  st.magic = STATUS_MAGIC;
  st.code = code;
  st.sd_type = sd_type;
  flash_unlock();
  if (flash_erase(STATUS_ADDR)) flash_write(STATUS_ADDR, (const uint8_t *)&st, sizeof st);
}

/* ---- butonlar ---- */
static uint32_t buttons(void) { return GPIOA->IDR & ((1u << PA_LEVER1) | (1u << PA_LEVER2)); }

static void fail(int code, int app_intact) {
  status_save(code);
  FLASH->CR = FLASH_CR_LOCK;
  lcd_fill(C_MAGENTA);
  for (int i = 0; i < code; i++) lcd_rect(40, 20 + i * 30, 199, 35 + i * 30, C_WHITE);
  if (app_intact) {
    delay_ms(4000);
    while (buttons()) ;
    NVIC_SystemReset();
  }
  for (;;) ;
}

/* ---- yükleme ---- */
static void do_flash(const char *name) {
  uint32_t size;
  int r;
  hw_init();
  lcd_init();
  lcd_fill(C_BLACK);
  lcd_rect(20, 150, 219, 151, C_WHITE);
  lcd_rect(20, 168, 219, 169, C_WHITE);

  if (!sd_init()) fail(E_SDINIT, 1);
  if ((r = fat_mount()) != E_OK) fail(r, 1);
  if ((r = find_file(name, &f_first, &size)) != E_OK) fail(r, 1);
  st.file_size = size;
  if (size < 1024 || size > APP_END - APP_START || !clus_ok(f_first)) fail(E_SIZE, 1);

  /* başlık denetimi */
  rd_open();
  if (!rd_next(sec)) fail(E_SDREAD, 1);
  uint32_t sp = le32(sec), rst = le32(sec + 4), orig = rst;
  if (rst == BL_ENTRY) orig = le32(sec + 28);         /* zaten yamalı imaj */
  st.file_reset = rst; st.orig_reset = orig;
  if ((sp & 0xFFFFC000u) != 0x20000000u || !(orig & 1) || orig < APP_START || orig >= APP_START + size)
    fail(E_HEADER, 1);

  /* bundan sonra uygulama bozulur */
  flash_unlock();
  uint32_t nsec = (size + 511) >> 9;
  uint32_t npages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
  for (uint32_t p = 1; p < npages; p++)
    if (!flash_erase(APP_START + p * PAGE_SIZE)) fail(E_FLASH, 0);

  /* 1. geçiş: 2048. bayttan sonrası */
  rd_open();
  for (uint32_t i = 0; i < nsec; i++) {
    if (!rd_next(sec)) fail(E_READ2, 0);
    if (i < 4) continue;
    uint32_t n = size - i * 512; if (n > 512) n = 512;
    if (!flash_write(APP_START + i * 512, sec, n)) fail(E_FLASH, 0);
    if ((i & 3) == 3) lcd_rect(22, 153, 22 + (196 * i) / nsec, 166, C_WHITE);
  }
  /* 2. geçiş: ilk sayfa, yamalı vektörlerle, en son */
  if (!flash_erase(APP_START)) fail(E_FLASH, 0);
  rd_open();
  for (uint32_t i = 0; i < 4 && i < nsec; i++) {
    if (!rd_next(sec)) fail(E_READ2, 0);
    uint32_t n = size - i * 512; if (n > 512) n = 512;
    if (i == 0) {
      sec[28] = orig; sec[29] = orig >> 8; sec[30] = orig >> 16; sec[31] = orig >> 24;
      /* vec[1]'i en son yaz: önce 8. bayttan sonrası, sonra ilk 8 bayt */
      if (!flash_write(APP_START + 8, sec + 8, n - 8)) fail(E_FLASH, 0);
      sec[4] = (uint8_t)BL_ENTRY; sec[5] = (uint8_t)(BL_ENTRY >> 8); sec[6] = (uint8_t)(BL_ENTRY >> 16); sec[7] = (uint8_t)(BL_ENTRY >> 24);
      if (!flash_write(APP_START, sec, 8)) fail(E_FLASH, 0);
    } else {
      if (!flash_write(APP_START + i * 512, sec, n)) fail(E_FLASH, 0);
    }
  }
  status_save(E_OK);
  FLASH->CR = FLASH_CR_LOCK;
  lcd_fill(C_GREEN);
  delay_ms(800);
  while (buttons()) ;
  delay_ms(100);
  NVIC_SystemReset();
}

static void start_app(void) {
  const uint32_t *vt = (const uint32_t *)APP_START;
  uint32_t sp = vt[0], pc = vt[7];
  if ((sp & 0xFFFFC000u) != 0x20000000u || !(pc & 1) || pc < APP_START || pc >= APP_END) {
    hw_init(); lcd_init();
    fail(E_VECTOR, 0);
  }
  /* GPIO'yu sıfır durumuna döndür */
  RCC->AHBRSTR |= RCC_AHBRSTR_GPIOARST | RCC_AHBRSTR_GPIOBRST;
  RCC->AHBRSTR &= ~(RCC_AHBRSTR_GPIOARST | RCC_AHBRSTR_GPIOBRST);
  RCC->AHBENR = 0x00000014u;           /* sıfırlama değeri: SRAM + FLITF */
  __asm volatile("msr msp, %0\n bx %1\n" :: "r"(sp), "r"(pc));
  for (;;) ;
}

void bl_main(void) {
  extern uint32_t __bss_start, __bss_end;
  for (uint32_t *p = &__bss_start; p < &__bss_end; p++) *p = 0;

  RCC->AHBENR |= RCC_AHBENR_GPIOAEN | RCC_AHBENR_GPIOBEN;
  GPIOA->PUPDR = (GPIOA->PUPDR & ~((3u << PA_LEVER1*2) | (3u << PA_LEVER2*2)))
                 | (2u << PA_LEVER1*2) | (2u << PA_LEVER2*2);   /* aşağı çekme */
  delay_ms(5);
  uint32_t b = buttons();
  for (int i = 0; i < 30 && b; i++) { delay_ms(1); b &= buttons(); }

  if (b == (1u << PA_LEVER2)) { st.which = 1; do_flash("STOCK   BIN"); }
  if (b == (1u << PA_LEVER1)) { st.which = 2; do_flash("DIPSTICKBIN"); }
  start_app();
}

__attribute__((naked, noreturn, section(".entry"))) void bl_entry(void) {
  __asm volatile(
    "ldr r0, =0x20003F00\n"
    "mov sp, r0\n"
    "bl bl_main\n"
    "b .\n"
    ".ltorg\n");
}
