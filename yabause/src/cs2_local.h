/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2003 Guillaume Duhamel
    Copyright 2004-2006, 2013 Theo Berkau

    This file is part of Yabause.

    Yabause is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    Yabause is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Yabause; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
*/

/*! \file cs2_local.h
    \brief What the CD block's files share: register bits, statuses and the report helpers.
*/

#ifndef CS2_LOCAL_H
#define CS2_LOCAL_H

#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "cs2.h"
#include "yabprof.h"
#include "debug.h"
#include "error.h"
#include "japmodem.h"
#include "netlink.h"
#include "scsp.h"
#include "scu.h"
#include "smpc.h"
#include "yui.h"

#define CDB_HIRQ_CMOK      0x0001
#define CDB_HIRQ_DRDY      0x0002
#define CDB_HIRQ_CSCT      0x0004
#define CDB_HIRQ_BFUL      0x0008
#define CDB_HIRQ_PEND      0x0010
#define CDB_HIRQ_DCHG      0x0020
#define CDB_HIRQ_ESEL      0x0040
#define CDB_HIRQ_EHST      0x0080
#define CDB_HIRQ_ECPY      0x0100
#define CDB_HIRQ_EFLS      0x0200
#define CDB_HIRQ_SCDQ      0x0400
#define CDB_HIRQ_MPED      0x0800
#define CDB_HIRQ_MPCM      0x1000
#define CDB_HIRQ_MPST      0x2000

#define CDB_STAT_BUSY      0x00
#define CDB_STAT_PAUSE     0x01
#define CDB_STAT_STANDBY   0x02
#define CDB_STAT_PLAY      0x03
#define CDB_STAT_SEEK      0x04
#define CDB_STAT_SCAN      0x05
#define CDB_STAT_OPEN      0x06
#define CDB_STAT_NODISC    0x07
#define CDB_STAT_RETRY     0x08
#define CDB_STAT_ERROR     0x09
#define CDB_STAT_FATAL     0x0A
#define CDB_STAT_PERI      0x20
#define CDB_STAT_TRNS      0x40
#define CDB_STAT_WAIT      0x80
#define CDB_STAT_REJECT    0xFF

#define CDB_PLAYTYPE_SECTOR     0x01
#define CDB_PLAYTYPE_FILE       0x02

enum CDB_DATATRANSTYPE
{
   CDB_DATATRANSTYPE_INVALID=-1,
   CDB_DATATRANSTYPE_GETSECTOR=0,
   CDB_DATATRANSTYPE_GETDELSECTOR=2,
   CDB_DATATRANSTYPE_PUTSECTOR=3
};

#define ToBCD(val) ((val % 10 ) + ((val / 10 ) << 4))

/* The drive's state (cs2drive.c); saved in states as is */
typedef struct
{
   s32 phase;
   s32 counter;      /* the drive's clocks to its next event */
   s32 report;       /* the drive's clocks to the next periodic report */
   u32 clkfrac;      /* the clock conversion's remainder */
   u32 sector;       /* the pickup */
   u32 start, end;   /* the play's first and last+1 FADs */
   u32 maxrep;       /* its repeats */
   u32 endirq;       /* the HIRQ bits raised at its end */
   s32 pausecount;   /* reports until a pause shows as PAUSE; -1 paused */
   u8 loaded;        /* a sector read, to hand on at the next event */
   u8 sectordone;    /* a sector handed on since the last report */
   u8 repeated;      /* the play repeated, no sector of it since */
   u8 pad;
} cs2drive_struct;

extern cs2drive_struct cs2drv;

void Cs2DriveReset(u32 fad);
void Cs2DriveSeek(u32 start, u32 end, u32 maxrep, u32 endirq, int keep_pickup);
void Cs2DriveEndPlay(void);
void Cs2DrivePause(void);
void Cs2DriveStop(void);
void Cs2DriveIdle(void);
int Cs2DriveExec(u32 usec);

/*!
 * Generate CD Status Report and store in CR registers
 * @param[in]  status CD Play status
 */
static INLINE void doCDReport(u8 status)
{
   Cs2Area->reg.CR1 = (status << 8) | ((Cs2Area->options & 0xF) << 4) | (Cs2Area->repcnt & 0xF);
   Cs2Area->reg.CR2 = (Cs2Area->ctrladdr << 8) | Cs2Area->track;
   Cs2Area->reg.CR3 = (u16)((Cs2Area->index << 8) | ((Cs2Area->FAD >> 16) & 0xFF));
   Cs2Area->reg.CR4 = (u16) Cs2Area->FAD; 
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Generate MPEG Status Report and store in CR registers
 * @param[in]  status CD Play status
 */
static INLINE void doMPEGReport(u8 status)
{
   Cs2Area->reg.CR1 = (status << 8) | Cs2Area->actionstatus;
   Cs2Area->reg.CR2 = Cs2Area->vcounter;
   Cs2Area->reg.CR3 = (Cs2Area->pictureinfo << 8) | Cs2Area->mpegaudiostatus;
   Cs2Area->reg.CR4 = Cs2Area->mpegvideostatus; 
}

#endif
