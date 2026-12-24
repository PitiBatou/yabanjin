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

#ifndef STV_H
#define STV_H

#include "core.h"
#include "sh2core.h"

enum { STV_CTL_3B, STV_CTL_6B, STV_CTL_HAMMER, STV_CTL_RSG };
enum { STV_CHIP_NONE, STV_CHIP_315_5881, STV_CHIP_315_5838, STV_CHIP_RSG };
enum { STV_TWIDDLE_NONE, STV_TWIDDLE_SANJEON };
enum { STV_MAP_BYTE, STV_MAP_16LE, STV_MAP_16BE };

typedef struct
{
   u32 offset, size;
   u8 map;
   const char *file;
   u32 head_crc32;   /* the CRC-32 of the file's first 0x80 bytes, 0 when its name tells the set */
} stv_rom_t;

typedef struct
{
   const char *name;
   u8 area;      /* SMPC area code */
   u8 control;
   u8 chip;
   u8 twiddle;
   u8 rotate;
   u8 broken;    /* not working: Mednafen's list, less the games the 315-5881 runs */
   stv_rom_t roms[16];
} stv_game_t;

/* The game in the ST-V set at path (a MAME-style zip), or NULL: every file of a table entry
   present with its size, and its first file's head CRC-32 when the entry gives one; the entry
   with the most files when several match. */
const stv_game_t *StvLookup(const char *path);

/* The cartridge ROM from the set, laid out as the SH-2s read it. 0 on success. */
int StvLoadRom(const char *path, const stv_game_t *game);
void StvFreeRom(void);

/* Copies one file out of a zip (the ST-V BIOS from stvbios.zip). 0 on success. */
int StvExtract(const char *zippath, const char *member, const char *outpath);

/* The ST-V BIOS a game boots from, by its area: Japan's for Japan and Asia, Europe's for Europe,
   North America's otherwise */
const char *StvBiosName(const stv_game_t *game);

extern const stv_game_t *stv_game;   /* the game loaded, NULL on a Saturn */

/* The cartridge space, 0x02000000-0x04FFFFFF */
u8 FASTCALL StvCartReadByte(SH2_struct *sh, u32 addr);
u16 FASTCALL StvCartReadWord(SH2_struct *sh, u32 addr);
u32 FASTCALL StvCartReadLong(SH2_struct *sh, u32 addr);
void FASTCALL StvCartWriteByte(SH2_struct *sh, u32 addr, u8 val);
void FASTCALL StvCartWriteWord(SH2_struct *sh, u32 addr, u16 val);
void FASTCALL StvCartWriteLong(SH2_struct *sh, u32 addr, u32 val);

/* The I/O board, 0x00400000-0x0040007F (mirrored over the page) */
u8 FASTCALL StvIoReadByte(SH2_struct *sh, u32 addr);
u16 FASTCALL StvIoReadWord(SH2_struct *sh, u32 addr);
u32 FASTCALL StvIoReadLong(SH2_struct *sh, u32 addr);
void FASTCALL StvIoWriteByte(SH2_struct *sh, u32 addr, u8 val);
void FASTCALL StvIoWriteWord(SH2_struct *sh, u32 addr, u16 val);
void FASTCALL StvIoWriteLong(SH2_struct *sh, u32 addr, u32 val);

void StvReset(void);

/* The game's EEPROM kept in a file, 64 big-endian words: read over the cabinet's default once the
   ROM is loaded (StvLoadRom), written again by StvEepFlush. An empty path keeps none. */
void StvEepAttach(const char *path);
void StvEepFlush(void);
extern int stv_eep_written;   /* set when the game writes the EEPROM; the frontend clears it */

/* The cabinet's controls for this frame: each player's buttons as Mednafen's gamepad word (bit 0 Z,
   1 Y, 2 X, 4-7 up, down, left, right, 8 B, 9 C, 10 A, 11 Start), the coin, Test and Service */
void StvSetInput(u16 p1, u16 p2, int coin, int test, int service);

/* The SMPC's port 1 or 2 (port 0 or 1 here) as an ST-V wires it, after a write of its data (pdr)
   or direction (ddr) or before a read: what the port's data register reads */
u8 StvSmpcPort(int port, u8 pdr, u8 ddr);

/* After a state load: the lines as the ports' data registers left them, taken as already driven,
   so the next access changes nothing it didn't change before; the EEPROM between commands */
void StvSmpcPortsLoaded(u8 pdr1, u8 pdr2);

/* The ST-V BIOS images store their 16-bit words little-endian: swaps each word of the BIOS as
   loaded, so the SH-2s read it as a Saturn BIOS. */
void StvSwapBios(u8 *biosrom);

/* The cartridge protection's state, written after the save state's last section and read
   from there when present */
void StvSaveState(void **stream);
void StvLoadState(const void *stream, int end);

#endif
