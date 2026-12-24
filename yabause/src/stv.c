/*  ST-V, Sega's arcade Saturn: its games' table, its cartridge ROM and its I/O board.
    Modelled on Mednafen 1.32.1's ss/cart/stv.cpp, ss/stvio.cpp and ss/db.cpp (Copyright (C)
    Mednafen Team), GPL-2.0-or-later as this file:

    This program is free software; you can redistribute it and/or modify it under the terms of the
    GNU General Public License as published by the Free Software Foundation; either version 2 of
    the License, or (at your option) any later version.

    This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
    without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See
    the GNU General Public License for more details.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "stv.h"
#include "memory.h"
#include "junzip.h"
#include "miniz.h"   /* libchdr's: zlib's inflate and CRC-32 */
#include "scsp.h"
#include "smpc.h"
#include "stv_db.h"
#include "stv5881.h"

#define STV_ROM_SIZE 0x3000000   /* the cartridge space the table's layouts fill */

const stv_game_t *stv_game = NULL;

/* The cartridge ROM as the SH-2s read it: byte n is the byte at 0x02000000 + n */
static u8 *stv_rom = NULL;

/* Radiant Silvergun's protection: a write of 1 to 0x04FFFFF0 starts a counter that the reads at
   0x04FFFFFC and up return, stepping once a read */
static u8 rsg_on, rsg_counter;

/* The 315-5881's four 32-bit registers at 0x04FFFFF0, as written: 0 enables the chip (bit 16),
   2 holds the stream's address, 3 its sub-key (the high half). Read back while the chip is on,
   or when not zero; the ROM shows through otherwise. */
static u32 prot_reg[4];

/* The I/O board's eight ports, A to H: what the board drives in, what the CPU drives out, and
   the data direction (a bit set: that port is an input) */
static u8 io_in[8], io_out[8], io_dir;

static void StvEepDefault(const stv_game_t *game);

///////////////////////////////////////////////////////////////////////////////
// The set's files

typedef struct
{
   char name[64];
   JZFileHeader header;
} stv_member_t;

typedef struct
{
   stv_member_t m[64];
   int n;
} stv_dir_t;

static int StvDirRecord(JZFile *zip, int index, JZFileHeader *header, char *filename, void *user)
{
   stv_dir_t *dir = (stv_dir_t *)user;
   const char *base = strrchr(filename, '/');
   (void)zip; (void)index;
   base = base ? base + 1 : filename;
   if (dir->n < (int)(sizeof(dir->m) / sizeof(dir->m[0])))
   {
      snprintf(dir->m[dir->n].name, sizeof(dir->m[dir->n].name), "%s", base);
      dir->m[dir->n].header = *header;
      dir->n++;
   }
   return 1;
}

/* The zip's directory; the open file in *zip, NULL when the zip can't be read */
static int StvReadDir(const char *path, JZFile **zip, stv_dir_t *dir)
{
   JZEndRecord end;
   FILE *fp = fopen(path, "rb");
   *zip = NULL;
   dir->n = 0;
   if (!fp)
      return -1;
   *zip = jzfile_from_stdio_file(fp);
   if (jzReadEndRecord(*zip, &end) || jzReadCentralDirectory(*zip, &end, StvDirRecord, dir))
   {
      (*zip)->close(*zip);
      *zip = NULL;
      return -1;
   }
   return 0;
}

static const stv_member_t *StvFind(const stv_dir_t *dir, const char *file)
{
   int i;
   for (i = 0; i < dir->n; i++)
      if (!strcasecmp(dir->m[i].name, file))
         return &dir->m[i];
   return NULL;
}

static int StvReadMember(JZFile *zip, const stv_member_t *m, u8 *buf);

/* The CRC-32 of a member's first 0x80 bytes, as Mednafen's table gives it; 0 when unreadable */
static u32 StvHeadCrc(const char *path, const stv_member_t *m)
{
   stv_dir_t dir;
   JZFile *zip;
   u8 *buf;
   u32 crc = 0;
   if (m->header.uncompressedSize < 0x80 || StvReadDir(path, &zip, &dir))
      return 0;
   buf = (u8 *)malloc(m->header.uncompressedSize);
   if (buf && !StvReadMember(zip, m, buf))
      crc = (u32)crc32(0, buf, 0x80);
   free(buf);
   zip->close(zip);
   return crc;
}

const stv_game_t *StvLookup(const char *path)
{
   stv_dir_t dir;
   JZFile *zip;
   const stv_game_t *best = NULL;
   int best_files = 0;
   size_t g;

   if (StvReadDir(path, &zip, &dir))
      return NULL;
   zip->close(zip);

   for (g = 0; g < sizeof(stv_games) / sizeof(stv_games[0]); g++)
   {
      const stv_game_t *game = &stv_games[g];
      int r, files = 0, ok = 1;
      for (r = 0; r < 16 && game->roms[r].size; r++)
      {
         const stv_member_t *m = StvFind(&dir, game->roms[r].file);
         if (!m || m->header.uncompressedSize != game->roms[r].size)
         {
            ok = 0;
            break;
         }
         files++;
      }
      if (ok && game->roms[0].head_crc32)
         ok = StvHeadCrc(path, StvFind(&dir, game->roms[0].file)) == game->roms[0].head_crc32;
      if (ok && files > best_files)
      {
         best = game;
         best_files = files;
      }
   }
   return best;
}

static int StvReadMember(JZFile *zip, const stv_member_t *m, u8 *buf)
{
   JZFileHeader header;
   char name[256];
   if (zip->seek(zip, m->header.offset, SEEK_SET))
      return -1;
   if (jzReadLocalFileHeader(zip, &header, name, sizeof(name)))
      return -1;
   /* The central directory's sizes stand: some writers leave the local header's empty */
   header.compressedSize = m->header.compressedSize;
   header.uncompressedSize = m->header.uncompressedSize;
   header.compressionMethod = m->header.compressionMethod;
   return jzReadData(zip, &header, buf) == 0 ? 0 : -1;
}

/* The SanJeon set's ROM bits are scrambled; every byte is inverted and its bits permuted */
static u8 StvSanjeon(u8 v)
{
   v = ~v;
   return ((v & 0x04) >> 2) | ((v & 0x01) << 6) | (v & 0x20) | ((v & 0x10) >> 3)
        | ((v & 0x40) << 1) | ((v & 0x08) >> 1) | ((v & 0x80) >> 3) | ((v & 0x02) << 2);
}

int StvLoadRom(const char *path, const stv_game_t *game)
{
   stv_dir_t dir;
   JZFile *zip;
   u8 *file = NULL;
   int r;

   StvFreeRom();
   if (StvReadDir(path, &zip, &dir))
      return -1;
   if ((stv_rom = (u8 *)malloc(STV_ROM_SIZE)) == NULL)
      goto fail;
   memset(stv_rom, 0xFF, STV_ROM_SIZE);

   for (r = 0; r < 16 && game->roms[r].size; r++)
   {
      const stv_rom_t *rl = &game->roms[r];
      const stv_rom_t *prev = r ? &game->roms[r - 1] : NULL;
      u32 j;

      if (rl->offset + (rl->map == STV_MAP_BYTE ? rl->size * 2 - 1 : rl->size) > STV_ROM_SIZE)
         goto fail;
      /* A file named twice in a row is the same chip seen at a second address */
      if (prev && !strcmp(prev->file, rl->file))
      {
         if (rl->map == STV_MAP_BYTE)
            for (j = 0; j < rl->size; j++)
               stv_rom[rl->offset + j * 2] = stv_rom[prev->offset + j * 2];
         else
            memmove(stv_rom + rl->offset, stv_rom + prev->offset, rl->size);
         continue;
      }
      {
         const stv_member_t *m = StvFind(&dir, rl->file);
         if (!m || !(file = (u8 *)realloc(file, rl->size)) || StvReadMember(zip, m, file))
            goto fail;
      }
      switch (rl->map)
      {
         case STV_MAP_BYTE:   /* an 8-bit chip on one half of the bus */
            for (j = 0; j < rl->size; j++)
               stv_rom[rl->offset + j * 2] = file[j];
            break;
         case STV_MAP_16LE:
            for (j = 0; j + 1 < rl->size; j += 2)
            {
               stv_rom[rl->offset + j] = file[j + 1];
               stv_rom[rl->offset + j + 1] = file[j];
            }
            break;
         default:
            memcpy(stv_rom + rl->offset, file, rl->size);
            break;
      }
   }
   if (game->twiddle == STV_TWIDDLE_SANJEON)
   {
      u32 i;
      for (i = 0; i < STV_ROM_SIZE; i++)
         stv_rom[i] = StvSanjeon(stv_rom[i]);
   }
   free(file);
   zip->close(zip);
   stv_game = game;
   StvReset();
   StvEepDefault(game);
   return 0;

fail:
   free(file);
   zip->close(zip);
   StvFreeRom();
   return -1;
}

int StvExtract(const char *zippath, const char *member, const char *outpath)
{
   stv_dir_t dir;
   JZFile *zip;
   const stv_member_t *m;
   u8 *buf = NULL;
   FILE *out;
   int ret = -1;

   if (StvReadDir(zippath, &zip, &dir))
      return -1;
   if ((m = StvFind(&dir, member)) && (buf = (u8 *)malloc(m->header.uncompressedSize ? m->header.uncompressedSize : 1))
       && !StvReadMember(zip, m, buf) && (out = fopen(outpath, "wb")))
   {
      if (fwrite(buf, 1, m->header.uncompressedSize, out) == m->header.uncompressedSize)
         ret = 0;
      if (fclose(out))
         ret = -1;
      if (ret)
         remove(outpath);
   }
   free(buf);
   zip->close(zip);
   return ret;
}

const char *StvBiosName(const stv_game_t *game)
{
   if (game->area == 0x1 || game->area == 0x2)
      return "epr-20091.ic8";
   if (game->area == 0xC)
      return "epr-17954a.ic8";
   return "epr-17952a.ic8";
}

void StvFreeRom(void)
{
   free(stv_rom);
   stv_rom = NULL;
   stv_game = NULL;
   StvEepAttach(NULL);
}

///////////////////////////////////////////////////////////////////////////////
// The cartridge space

static INLINE u32 StvRomOffset(u32 addr)
{
   return (addr - 0x02000000) & 0x3FFFFFF;
}

static INLINE int StvIs5881(void)
{
   return stv_game && stv_game->chip == STV_CHIP_315_5881;
}

/* A 16-bit read of the 315-5881's window, 0x04FFFFF0-0x04FFFFFF: each read of the data port at
   0x04FFFFFC or 0x04FFFFFE takes the stream's next word */
static u16 Stv5881BusRead(u32 addr)
{
   u32 o = StvRomOffset(addr);
   u32 reg = prot_reg[(addr >> 2) & 3];
   int on = (prot_reg[0] & 0x00010000) != 0;
   if (on && addr >= 0x04FFFFFC)
      return Stv5881Read();
   if (on || reg)
      return (addr & 2) ? (u16)reg : (u16)(reg >> 16);
   return (u16)((stv_rom[o] << 8) | stv_rom[o + 1]);
}

static void Stv5881BusWrite(u32 addr, u16 val)
{
   int n = (addr >> 2) & 3;
   if (addr & 2)
      prot_reg[n] = (prot_reg[n] & 0xFFFF0000) | val;
   else
      prot_reg[n] = (prot_reg[n] & 0x0000FFFF) | ((u32)val << 16);
   if (n == 2)
   {
      if (addr & 2)
         Stv5881SetAddrHigh(val);
      else
         Stv5881SetAddrLow(val);
   }
   else if (n == 3)
      Stv5881SetSubkey((u16)(prot_reg[3] >> 16));
}

u8 FASTCALL StvCartReadByte(SH2_struct *sh, u32 addr)
{
   u32 o = StvRomOffset(addr & 0x0FFFFFFF);
   (void)sh;
   if ((addr & 0x0FFFFFF0) == 0x04FFFFF0 && StvIs5881())
   {
      u16 w = Stv5881BusRead(addr & 0x0FFFFFFE);
      return (addr & 1) ? (u8)w : (u8)(w >> 8);
   }
   if ((addr & 0x0FFFFFFF) >= 0x04FFFFFC && rsg_on)
   {
      u16 w = StvCartReadWord(sh, addr & ~1);
      return (addr & 1) ? (u8)w : (u8)(w >> 8);
   }
   return o < STV_ROM_SIZE ? stv_rom[o] : 0xFF;
}

u16 FASTCALL StvCartReadWord(SH2_struct *sh, u32 addr)
{
   u32 o = StvRomOffset(addr & 0x0FFFFFFE);
   (void)sh;
   if ((addr & 0x0FFFFFF0) == 0x04FFFFF0 && StvIs5881())
      return Stv5881BusRead(addr & 0x0FFFFFFE);
   if ((addr & 0x0FFFFFFF) >= 0x04FFFFFC && rsg_on)
   {
      u16 w = (u16)(((((rsg_counter & 0x7F) << 1) + 0) << 8) | ((((rsg_counter & 0x7F) << 1) + 1) << 0))
            & (u16)(0xF0F0 >> ((rsg_counter & 0x80) >> 5));
      rsg_counter++;
      return w;
   }
   return o + 1 < STV_ROM_SIZE ? (u16)((stv_rom[o] << 8) | stv_rom[o + 1]) : 0xFFFF;
}

u32 FASTCALL StvCartReadLong(SH2_struct *sh, u32 addr)
{
   /* The high half is read first: the data ports return words in turn */
   u32 hi = StvCartReadWord(sh, addr);
   return (hi << 16) | StvCartReadWord(sh, addr + 2);
}

void FASTCALL StvCartWriteWord(SH2_struct *sh, u32 addr, u16 val)
{
   (void)sh;
   if ((addr & 0x0FFFFFF0) == 0x04FFFFF0 && StvIs5881())
      Stv5881BusWrite(addr & 0x0FFFFFFE, val);
   else if (stv_game && stv_game->chip == STV_CHIP_RSG && (addr & 0x0FFFFFFE) == 0x04FFFFF0)
   {
      rsg_on = val & 1;
      rsg_counter = 0;
   }
}

void FASTCALL StvCartWriteByte(SH2_struct *sh, u32 addr, u8 val)
{
   if (addr & 1)
      StvCartWriteWord(sh, addr & ~1, val);
}

void FASTCALL StvCartWriteLong(SH2_struct *sh, u32 addr, u32 val)
{
   StvCartWriteWord(sh, addr, (u16)(val >> 16));
   StvCartWriteWord(sh, addr + 2, (u16)val);
}

///////////////////////////////////////////////////////////////////////////////
// The I/O board: registers on the odd bytes of 0x00400000-0x0040007F, 0-7 the ports' data,
// 8 the data direction; the even bytes read 0xFF

static u8 StvIoRead(u32 addr)
{
   u32 a = (addr & 0x7F) >> 1;
   if (a == 8)
      return io_dir;
   if (a < 8)
   {
      u8 v = io_in[a];
      if (!(io_dir & (1U << a)))
         v &= io_out[a];
      return v;
   }
   return 0xFF;
}

static void StvIoWrite(u32 addr, u8 val)
{
   u32 a = (addr & 0x7F) >> 1;
   if (a < 8)
      io_out[a] = val;
   else if (a == 8)
      io_dir = val;
}

u8 FASTCALL StvIoReadByte(SH2_struct *sh, u32 addr)
{
   (void)sh;
   return (addr & 1) ? StvIoRead(addr) : 0xFF;
}

u16 FASTCALL StvIoReadWord(SH2_struct *sh, u32 addr)
{
   (void)sh;
   return 0xFF00 | StvIoRead(addr);
}

u32 FASTCALL StvIoReadLong(SH2_struct *sh, u32 addr)
{
   return ((u32)StvIoReadWord(sh, addr) << 16) | StvIoReadWord(sh, addr + 2);
}

void FASTCALL StvIoWriteByte(SH2_struct *sh, u32 addr, u8 val)
{
   (void)sh;
   if (addr & 1)
      StvIoWrite(addr, val);
}

void FASTCALL StvIoWriteWord(SH2_struct *sh, u32 addr, u16 val)
{
   (void)sh;
   StvIoWrite(addr, (u8)val);
}

void FASTCALL StvIoWriteLong(SH2_struct *sh, u32 addr, u32 val)
{
   StvIoWriteWord(sh, addr, (u16)(val >> 16));
   StvIoWriteWord(sh, addr + 2, (u16)val);
}


///////////////////////////////////////////////////////////////////////////////
// The EEPROM, a 93C46 (64 words of 16 bits) on the SMPC's port 1 (chip select, clock and data in on
// bits 2-4) and port 2 (data out on bit 0). Mednafen's AK93C45 model: a start bit, a 2-bit opcode
// and a 6-bit address, then 16 data bits, on the clock's rising edges; a write keeps the chip busy
// a while, data out low, before it reads ready.

enum { EEP_IDLE, EEP_WAIT_START, EEP_OPCODE, EEP_ADDR, EEP_DATA, EEP_WRITE_PENDING, EEP_WRITING };

static struct
{
   u16 mem[0x40];
   u16 addr, data;
   u8 counter, opcode, phase, dout, prev_sk;
   int busy;      /* the write's time left, in port accesses */
} eep;

static char eep_path[1024];
static int eep_changed;      /* written since the file was */
int stv_eep_written;

/* A write's time, in accesses of the SMPC's ports: the chip's 10 ms are not modelled, only that it
   stays busy for the next few polls */
#define EEP_WRITE_ACCESSES 64

static void StvEepPower(void)
{
   eep.addr = eep.data = 0;
   eep.counter = eep.opcode = 0;
   eep.phase = EEP_IDLE;
   eep.dout = 1;
   eep.prev_sk = 1;
   eep.busy = 0;
}

static u8 StvEepBus(int cs, int sk, int di)
{
   if (eep.phase == EEP_WRITING && --eep.busy <= 0)
   {
      eep.dout = 1;
      eep.phase = EEP_IDLE;
   }
   if (!cs)
   {
      if (eep.phase == EEP_WRITE_PENDING)
      {
         if (eep.addr == 0xFFFF)   /* write all */
         {
            int i;
            for (i = 0; i < 0x40; i++)
               eep.mem[i] = eep.data;
         }
         else
            eep.mem[eep.addr & 0x3F] = eep.data;
         eep_changed = stv_eep_written = 1;
         eep.phase = EEP_WRITING;
         eep.busy = EEP_WRITE_ACCESSES;
      }
      else if (eep.phase != EEP_WRITING)
         eep.phase = EEP_IDLE;
      eep.dout = 1;
   }
   else if (eep.phase == EEP_WRITING)
      eep.dout = 0;
   else if (sk && !eep.prev_sk)
   {
      switch (eep.phase)
      {
         case EEP_IDLE:
            if (!di)
               eep.phase++;
            break;
         case EEP_WAIT_START:
            if (di)
            {
               eep.phase++;
               eep.counter = 2;
               eep.opcode = 0;
            }
            break;
         case EEP_OPCODE:
            eep.opcode = (u8)((eep.opcode << 1) | di);
            if (!--eep.counter)
            {
               eep.phase++;
               eep.counter = 6;
               eep.addr = 0;
            }
            break;
         case EEP_ADDR:
            eep.addr = (u16)((eep.addr << 1) | di);
            if (!--eep.counter)
            {
               if (eep.opcode == 0x2)        /* read */
               {
                  eep.phase++;
                  eep.dout = 0;
                  eep.data = eep.mem[eep.addr & 0x3F];
                  eep.addr = (eep.addr + 1) & 0x3F;
                  eep.counter = 16;
               }
               else if (eep.opcode == 0x1)   /* write */
               {
                  eep.data = 0;
                  eep.phase++;
                  eep.counter = 16;
               }
               else if (eep.opcode == 0x0)
               {
                  switch (eep.addr & 0x30)
                  {
                     case 0x00:   /* write disable */
                     case 0x30:   /* write enable */
                        eep.phase = EEP_IDLE;
                        break;
                     case 0x10:   /* write all */
                        eep.addr = 0xFFFF;
                        eep.data = 0;
                        eep.phase++;
                        eep.counter = 16;
                        break;
                  }
               }
            }
            break;
         case EEP_DATA:
            if (eep.opcode == 0x2)
            {
               eep.dout = (eep.data & 0x8000) != 0;
               eep.data <<= 1;
               if (!--eep.counter)
               {
                  eep.data = eep.mem[eep.addr & 0x3F];
                  eep.addr = (eep.addr + 1) & 0x3F;
                  eep.counter = 16;
               }
            }
            else
            {
               eep.data = (u16)((eep.data << 1) | di);
               if (!--eep.counter)
                  eep.phase = EEP_WRITE_PENDING;
            }
            break;
      }
   }
   eep.prev_sk = (u8)sk;
   return eep.dout;
}

static u16 StvCrc16(u16 crc, const u8 *p, int n)
{
   int i, b;
   for (i = 0; i < n; i++)
   {
      crc ^= (u16)(p[i] << 8);
      for (b = 0; b < 8; b++)
         crc = (crc & 0x8000) ? (u16)((crc << 1) ^ 0x1021) : (u16)(crc << 1);
   }
   return crc;
}

/* The EEPROM a cabinet set up for the game would hold (Mednafen's InitEEPROM): 'SEGA', the
   settings (cabinet players from the game's header, 'alone', advertise sound on, the screen's
   orientation), the game's ID and settings from its header, a CRC, and the whole copied once. The
   BIOS then goes to the game instead of a first-boot setup. */
static void StvEepDefault(const stv_game_t *game)
{
   u8 hdr[0x1000], tmp[0x80];
   unsigned players = 2, a;
   u16 settings, crc;
   int i;

   memset(eep.mem, 0xFF, sizeof(eep.mem));
   /* The header is on the 8-bit ROM's odd bytes, or 16-bit at 0x200000 */
   for (i = 1; i >= 0; i--)
   {
      u32 o;
      for (o = 0; o < 0x1000; o++)
         hdr[o] = stv_rom[(o << i) | (u32)i | ((u32)!i << 21)];
      if (!memcmp(hdr, "SEGA ST-V(TITAN)", 16))
         break;
      if (!i)
         return;
   }
   switch (hdr[0xF46])
   {
      case 0x01: case 0x03: players = 1; break;
      case 0x10: players = 3; break;
   }
   memset(tmp, 0xFF, sizeof(tmp));
   memcpy(tmp, "SEGA", 4);
   settings = (u16)((game->rotate << 12) | (players - 1) | (1U << 5) | (1U << 6) | 0x089C);
   memset(tmp + 0x0C, 0, 0x0E);
   tmp[0x0F] = (u8)(0x01 + (settings != 0x08FD));
   tmp[0x10] = 0x01; tmp[0x12] = 0x01; tmp[0x13] = 0x01; tmp[0x19] = 0x08;
   tmp[0x1A] = (u8)(settings >> 8); tmp[0x1B] = (u8)settings;
   memcpy(tmp + 0x1C, hdr + 0xF40, 2);
   memcpy(tmp + 0x1E, hdr + 0xF48, 8);
   crc = StvCrc16(0x5A81, tmp + 0x0C, 0x38 - 0x02);
   crc ^= (u16)((tmp[0x42] << 8) | tmp[0x43]);
   tmp[0x08] = (u8)(crc >> 8); tmp[0x09] = (u8)crc;
   memcpy(tmp + 0x44, tmp + 0x08, 0x3C);
   for (a = 0; a < 0x40; a++)
      eep.mem[a] = (u16)((tmp[a * 2] << 8) | tmp[a * 2 + 1]);
}

void StvEepAttach(const char *path)
{
   u8 buf[0x80];
   FILE *f;
   int i;

   snprintf(eep_path, sizeof(eep_path), "%s", path ? path : "");
   eep_changed = stv_eep_written = 0;
   if (!eep_path[0] || !(f = fopen(eep_path, "rb")))
      return;
   if (fread(buf, 1, sizeof(buf), f) == sizeof(buf) && fgetc(f) == EOF)
      for (i = 0; i < 0x40; i++)
         eep.mem[i] = (u16)((buf[i * 2] << 8) | buf[i * 2 + 1]);
   fclose(f);
}

/* Written beside the file and renamed over it, so a cut leaves the old or the new whole */
void StvEepFlush(void)
{
   char tmp[sizeof(eep_path) + 4];
   u8 buf[0x80];
   FILE *f;
   int i, ok;

   if (!eep_path[0] || !eep_changed)
      return;
   for (i = 0; i < 0x40; i++)
   {
      buf[i * 2] = (u8)(eep.mem[i] >> 8);
      buf[i * 2 + 1] = (u8)eep.mem[i];
   }
   snprintf(tmp, sizeof(tmp), "%s.new", eep_path);
   if (!(f = fopen(tmp, "wb")))
      return;
   ok = fwrite(buf, 1, sizeof(buf), f) == sizeof(buf);
   ok = (fclose(f) == 0) && ok;
   if (ok && rename(tmp, eep_path) == 0)
      eep_changed = 0;
   else
      remove(tmp);
}

///////////////////////////////////////////////////////////////////////////////
// The SMPC's two ports, in ST-V wiring: port 1 the EEPROM's inputs; port 2 the EEPROM's output on
// bit 0, and on bits 3 and 4 the sound side held in reset (the SCSP and the 68000 run when both are
// clear). Each read and write of a port's data or direction drives the lines again.

static u8 prev_sctrl = 0xFF, prev_ectrl = 0x1C;

u8 StvSmpcPort(int port, u8 pdr, u8 ddr)
{
   u8 tmp = 0x7F;
   if (port == 0)
   {
      u8 ectrl = pdr & 0x1C;
      StvEepBus((ectrl & 0x04) != 0, (ectrl & 0x08) != 0, (ectrl & 0x10) != 0);
      prev_ectrl = ectrl;
      tmp &= (u8)~0x23;
   }
   else
   {
      u8 sctrl = pdr & 0x18;
      tmp = (u8)((tmp & ~1) | StvEepBus((prev_ectrl & 0x04) != 0, (prev_ectrl & 0x08) != 0, (prev_ectrl & 0x10) != 0));
      if (prev_sctrl != sctrl)
      {
         if ((prev_sctrl ^ sctrl) & 0x08)
            ScspReset();
         if (sctrl == 0x00)
            M68KStart();
         else
            M68KStop();
      }
      prev_sctrl = sctrl;
   }
   return (u8)((pdr & ddr) | (tmp & ~ddr));
}

void StvSmpcPortsLoaded(u8 pdr1, u8 pdr2)
{
   prev_ectrl = pdr1 & 0x1C;
   prev_sctrl = pdr2 & 0x18;
   eep.phase = EEP_IDLE;
   eep.prev_sk = (prev_ectrl & 0x08) != 0;
   eep.dout = 1;
   eep.busy = 0;
}


///////////////////////////////////////////////////////////////////////////////
// The cabinet's controls (Mednafen's STVIO_UpdateInput). Each player's buttons as Mednafen's
// gamepad word: bit 0 Z, 1 Y, 2 X, 4 up, 5 down, 6 left, 7 right, 8 B, 9 C, 10 A, 11 Start. Port A
// is player 1's stick and switches 1-3, port B player 2's; port F switches 4-6 (player 1 low,
// player 2 high); port C the coin (bit 0), Test (2), Service (3) and the Starts (4, 5); all active
// low.

static int coin_pending, coin_frames, coin_prev;

void StvSetInput(u16 p1, u16 p2, int coin, int test, int service)
{
   u16 pad[2];
   int i;

   pad[0] = p1;
   pad[1] = p2;
   memset(io_in, 0xFF, sizeof(io_in));
   for (i = 0; i < 2; i++)
   {
      u16 t = pad[i];
      io_in[i] ^= (u8)((((t & 0xA0) >> 1) | ((t & 0x50) << 1)) | ((t >> 10) & 0x01) | ((t >> 7) & 0x06));
      if (stv_game && stv_game->control == STV_CTL_RSG)
      {
         /* Radiant Silvergun's three buttons and their pairs, as the home port's extra buttons */
         if (t & 0x1) io_in[i] &= (u8)~0x3;
         if (t & 0x2) io_in[i] &= (u8)~0x5;
         if (t & 0x4) io_in[i] &= (u8)~0x6;
         if (t & 0x8) io_in[i] &= (u8)~0x7;
      }
      else
         io_in[5] ^= (u8)((((t >> 2) & 0x01) | (t & 0x02) | ((t << 2) & 0x04)) << (i * 4));
      io_in[2] ^= (u8)((t & 0x0800) >> (7 - i));
   }
   if (test)
      io_in[2] ^= 0x04;
   if (service)
      io_in[2] ^= 0x08;

   /* A coin is a pulse the board sees for a few frames, with a gap before the next */
   if (coin && !coin_prev)
      coin_pending++;
   coin_prev = coin;
   if (coin_frames > 0)
      coin_frames--;
   else if (coin_frames < 0)
      coin_frames++;
   else if (coin_pending)
   {
      coin_pending--;
      coin_frames = 5;
   }
   if (coin_frames > 0)
   {
      io_in[2] ^= 0x01;
      if (coin_frames == 1)
         coin_frames = -5;
   }
   io_in[3] = 0x00;
}

void StvReset(void)
{
   rsg_on = 0;
   rsg_counter = 0;
   memset(prot_reg, 0, sizeof(prot_reg));
   if (StvIs5881())
      Stv5881Reset(Stv5881Key(stv_game->name), stv_rom, STV_ROM_SIZE);
   io_dir = 0xFF;
   memset(io_out, 0xFF, sizeof(io_out));
   memset(io_in, 0xFF, sizeof(io_in));
   io_in[3] = 0x00;
   coin_pending = coin_frames = coin_prev = 0;
   StvEepPower();
   prev_sctrl = 0xFF;
   prev_ectrl = 0x1C;
}

///////////////////////////////////////////////////////////////////////////////

/* The cartridge's protection in a save state: an "STVC" block after the state's last section,
   skipped by cores that don't know it and missing from older states (then left as reset) */
#define STV_STATE_FIXED (4 + 4 * 4)

void StvSaveState(void **stream)
{
   static u8 chip[4096];
   u32 flags = rsg_on | ((u32)rsg_counter << 8);
   int n = Stv5881StateSize(), offset;
   if (!stv_game || n > (int)sizeof(chip))
      return;
   memset(chip, 0, sizeof(chip));
   if (StvIs5881())
      Stv5881StateSave(chip);
   offset = MemStateWriteHeader(stream, "STVC", 1);
   MemStateWrite((void *)&flags, 4, 1, stream);
   MemStateWrite((void *)prot_reg, 4, 4, stream);
   MemStateWrite((void *)chip, 1, n, stream);
   MemStateFinishHeader(stream, offset);
}

void StvLoadState(const void *stream, int end)
{
   static u8 chip[4096];
   int version, size, at = MemStateGetOffset(), n = Stv5881StateSize();
   u32 flags;
   if (!stv_game || at + 12 > end || n > (int)sizeof(chip))
      return;
   if (MemStateCheckRetrieveHeader(stream, "STVC", &version, &size) != 0 || version != 1
       || size != STV_STATE_FIXED + n || at + 12 + size > end)
   {
      MemStateSetOffset(at);
      return;
   }
   MemStateRead((void *)&flags, 4, 1, stream);
   MemStateRead((void *)prot_reg, 4, 4, stream);
   MemStateRead((void *)chip, 1, n, stream);
   rsg_on = flags & 1;
   rsg_counter = (u8)(flags >> 8);
   if (StvIs5881())
      Stv5881StateLoad(chip);
}

void StvSwapBios(u8 *biosrom)
{
   u32 i;
   for (i = 0; i < 0x80000; i += 2)
   {
      u8 a = T2ReadByte(biosrom, i), b = T2ReadByte(biosrom, i + 1);
      T2WriteByte(biosrom, i, b);
      T2WriteByte(biosrom, i + 1, a);
   }
}
