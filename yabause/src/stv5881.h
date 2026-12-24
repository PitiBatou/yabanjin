/*  The 315-5881, the ST-V cartridges' decryption and decompression chip.
    Ported from MAME 0.289's src/mame/sega/315-5881_crypt.cpp (BSD-3-Clause, copyright holders
    Andreas Naive, Olivier Galibert, David Haywood); THIRD-PARTY-NOTICES.txt holds its licence. */

#ifndef STV5881_H
#define STV5881_H

#include "core.h"

/* Powers the chip on with the game's key; it reads its data from rom, the cartridge space as the
   SH-2s see it from 0x02000000 */
void Stv5881Reset(u32 key, const u8 *rom, u32 rom_size);

/* The registers at 0x04FFFFF8 (the address's low half), 0x04FFFFFA (its high half) and
   0x04FFFFFC (the sub-key). Each restarts the stream. */
void Stv5881SetAddrLow(u16 val);
void Stv5881SetAddrHigh(u16 val);
void Stv5881SetSubkey(u16 val);

/* The stream's next 16-bit word, as the bus reads it at 0x04FFFFFC */
u16 Stv5881Read(void);

/* The chip's state in a save state */
int Stv5881StateSize(void);
void Stv5881StateSave(u8 *out);
void Stv5881StateLoad(const u8 *in);

/* The 315-5881 key of an ST-V game, by its name in the game table; 0 when none is known */
u32 Stv5881Key(const char *name);

#endif
