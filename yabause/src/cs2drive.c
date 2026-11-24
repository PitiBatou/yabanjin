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

/*! \file cs2drive.c
    \brief CD block: the drive: play, seek, scan, subcode, sector reads, track and FAD conversions.
*/

#include "cs2_local.h"
#include "yabause.h"

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Play_Disc.280x10.29">Play Disc</a>
 */
/* The drive, on Mednafen's (ss/cdb.cpp, Drive_Run): a state machine clocked
   at 44,100 x 256 Hz. A play or seek starts with a short delay, then seeks for
   a time from the distance, then reads a sector each period (1x for CD audio,
   2x for data unless the drive is set to 1x). A sector read in one period is
   handed on in the next: CD audio to the SCSP, data through the filters into
   the buffer. The periodic report follows each sector (every 16.6 ms when the
   drive is idle); it ends a play, repeats it, or pauses the drive when the
   buffer is full, and the drive resumes with a seek once the buffer has room.
   Waku Waku 7 times its voices from a play's start and empties its buffer
   between plays; X-Men vs. Street Fighter waits for its intro's sectors with
   no input; Rockman X3 reads its files a sector at a time, each after a seek.

   The clock follows the SCSP's second (44,100 samples per 60 frames, or 50),
   so CD audio arrives as fast as it is played. */
#define DRV_CLOCK        (44100 * 256)
#define DRV_SECT_1X      (DRV_CLOCK / 75)
#define DRV_SECT_2X      (DRV_CLOCK / 150)
#define DRV_SEEK_DELAY   256000  /* a seek's start: 500 clocks, then 255,500 more (SEEK_START1-3) */
#define DRV_REPORT_IDLE  187065
#define DRV_REPORT_SECT  17712
#define DRV_STOP_TIME    380000

enum { DRV_IDLE, DRV_STOPPING, DRV_SEEK_START, DRV_SEEK, DRV_PLAY, DRV_PAUSE };

cs2drive_struct cs2drv;

u8 Cs2DiscActivity;

/* A play the drive keeps pausing on a full buffer feeds a stream, music or a
   movie the game takes at its own pace (Street Fighter Zero 3's fight music:
   92 pauses in one play), not a load (none, or one at boot): from the second
   pause the play leaves the disc light alone. Counted per play and not saved:
   after a state load it is learnt again. */
#define CS2_STREAM_PAUSES 2
static int cs2drv_fullpauses;

static int Cs2DriveIsData(u32 fad)
{
  const u8 track = Cs2FADToTrack(fad);
  return track >= 1 && track <= 99 && ((Cs2Area->TOC[track - 1] >> 24) & 0x40);
}

static s32 Cs2DrivePeriod(u32 fad)
{
  return (Cs2DriveIsData(fad) && !Cs2Area->speed1x) ? DRV_SECT_2X : DRV_SECT_1X;
}

/* The play's end: past its last sector, or before its first */
static int Cs2DriveEndMet(void)
{
  return Cs2Area->FAD >= cs2drv.end || Cs2Area->FAD < cs2drv.start;
}

void Cs2DriveReset(u32 fad)
{
  memset(&cs2drv, 0, sizeof(cs2drv));
  cs2drv.phase = DRV_PAUSE;
  cs2drv.pausecount = -1;
  cs2drv.sector = fad;
  cs2drv.counter = DRV_SECT_1X;
  cs2drv.report = DRV_REPORT_IDLE;
}

/* A play or seek to Cs2Area->FAD, played from start to end (exclusive),
   repeated maxrep times; endirq is raised when it ends. keep_pickup: the
   drive goes on from where it is (a play already under way continues). */
void Cs2DriveSeek(u32 start, u32 end, u32 maxrep, u32 endirq, int keep_pickup)
{
  cs2drv_fullpauses = 0;
  cs2drv.start = start;
  cs2drv.end = end;
  cs2drv.maxrep = maxrep;
  cs2drv.endirq = endirq;
  cs2drv.repeated = 0;
  Cs2Area->repcnt = 0;
  if (keep_pickup && cs2drv.phase == DRV_PLAY)
     return;
  cs2drv.loaded = 0;
  Cs2Area->options = 0;
  Cs2Area->status = CDB_STAT_BUSY;
  cs2drv.phase = DRV_SEEK_START;
  cs2drv.counter = DRV_SEEK_DELAY;
  cs2drv.report = DRV_REPORT_IDLE;
}

/* The play ends at the next report; the pickup stays (Initialize CD System) */
void Cs2DriveEndPlay(void)
{
  cs2drv.loaded = 0;
  cs2drv.endirq = 0;
  cs2drv.end = 0;
  cs2drv.maxrep = 0;
}

/* Pause: as above, and a stopped drive starts on the first track */
void Cs2DrivePause(void)
{
  if (cs2drv.phase == DRV_IDLE || cs2drv.phase == DRV_STOPPING)
  {
     Cs2Area->FAD = 150;
     Cs2DriveSeek(150, 0, 0, 0, 0);
  }
  Cs2DriveEndPlay();
}

/* Stop: standby after the spin-down */
void Cs2DriveStop(void)
{
  cs2drv.loaded = 0;
  cs2drv.phase = DRV_STOPPING;
  cs2drv.counter = DRV_STOP_TIME;
  Cs2Area->status = CDB_STAT_BUSY;
}

/* The drive goes quiet (tray open, no disc) */
void Cs2DriveIdle(void)
{
  cs2drv.loaded = 0;
  cs2drv.phase = DRV_IDLE;
}

/* Hands the loaded sector on: 1 when it went, 0 when the buffer is full */
static int Cs2DriveProcess(void)
{
  partition_struct *p = NULL;
  const int data = Cs2DriveIsData(cs2drv.sector);
  if (Cs2Area->isbufferfull && data)
     return 0;
  if (data && cs2drv_fullpauses < CS2_STREAM_PAUSES)
     Cs2DiscActivity = 1;
  /* the reports' CD-ROM flag follows the sector's kind (games tell a data
     play from CD audio by it; Fighters Megamix paused a load without it) */
  if (data)
     Cs2Area->options |= 0x8;
  else
     Cs2Area->options &= ~0x8;
  if (Cs2ReadFilteredSector(cs2drv.sector, &p) == 0 && p != NULL)
  {
     Cs2Area->reg.HIRQ |= CDB_HIRQ_CSCT;
     Cs2Area->isonesectorstored = 1;
  }
  Cs2Area->cdi->ReadAheadFAD(cs2drv.sector + 1);
  return 1;
}

/* The drive's events over `clocks` of its clock; returns 1 when a periodic
   report is due */
static int Cs2DriveRun(s32 clocks)
{
  cs2drv.counter -= clocks;
  cs2drv.report -= clocks;
  while (cs2drv.counter <= 0)
  {
     switch (cs2drv.phase)
     {
        case DRV_IDLE:
           /* stopped: back to standby after a command's BUSY */
           if ((Cs2Area->status & 0xF) == CDB_STAT_BUSY)
              Cs2Area->status = CDB_STAT_STANDBY;
           cs2drv.counter += DRV_REPORT_IDLE;
           break;
        case DRV_STOPPING:
           Cs2Area->status = CDB_STAT_STANDBY;
           Cs2Area->FAD = 0xFFFFFFFF;
           Cs2Area->track = 0xFF;
           Cs2Area->index = 0xFF;
           Cs2Area->ctrladdr = 0xFF;
           cs2drv.phase = DRV_IDLE;
           cs2drv.counter += DRV_REPORT_IDLE;
           break;
        case DRV_SEEK_START:
        {
           const s32 d = (s32)Cs2Area->FAD - (s32)cs2drv.sector;
           s32 t = 12 * DRV_SECT_2X + (d < 0 ? -d * 28 : d * 26);
           if (d < 0 || d >= 150)
              t += DRV_SECT_2X;
           Cs2Area->status = CDB_STAT_SEEK;
           cs2drv.phase = DRV_SEEK;
           cs2drv.counter += t;
           cs2drv.sector = Cs2Area->FAD;
           break;
        }
        case DRV_SEEK:
           cs2drv.phase = DRV_PLAY;
           cs2drv.sectordone = 0;
           cs2drv.counter += Cs2DrivePeriod(cs2drv.sector);
           break;
        case DRV_PLAY:
           if (cs2drv.loaded && Cs2DriveProcess())
           {
              cs2drv.loaded = 0;
              cs2drv.sectordone = 1;
              cs2drv.sector++;
           }
           /* fall through: the next sector is read */
        case DRV_PAUSE:
           cs2drv.report = DRV_REPORT_SECT;
           if (!cs2drv.loaded)
           {
              cs2drv.loaded = 1;
              Cs2Area->FAD = cs2drv.sector;
              Cs2Area->track = Cs2FADToTrack(cs2drv.sector);
           }
           cs2drv.counter += Cs2DrivePeriod(cs2drv.sector);
           break;
     }
  }

  if (cs2drv.report > 0)
     return 0;
  cs2drv.report = DRV_REPORT_IDLE;

  if (cs2drv.loaded && (cs2drv.phase == DRV_PLAY || cs2drv.phase == DRV_PAUSE))
  {
     const int end = Cs2DriveEndMet();
     if (cs2drv.phase == DRV_PAUSE)
     {
        cs2drv.loaded = 0;
        if (cs2drv.pausecount == 1)
        {
           Cs2Area->status = CDB_STAT_PAUSE;
           if (end && cs2drv.endirq)
           {
              /* not again after a repeat with no sector of the play since */
              if (!cs2drv.repeated)
                 Cs2Area->reg.HIRQ |= cs2drv.endirq;
              cs2drv.endirq = 0;
           }
           cs2drv.pausecount = -1;
        }
        else if (cs2drv.pausecount == -1)
        {
           Cs2Area->status = CDB_STAT_PAUSE;
           if (!end && !Cs2Area->isbufferfull)
           {
              /* the buffer has room again */
              Cs2Area->status = CDB_STAT_BUSY;
              cs2drv.phase = DRV_SEEK_START;
              cs2drv.counter = DRV_SEEK_DELAY;
           }
        }
        else
           cs2drv.pausecount++;
     }
     else if (end)
     {
        cs2drv.loaded = 0;
        if (Cs2Area->repcnt >= cs2drv.maxrep)
        {
           cs2drv.sector = Cs2Area->FAD;
           Cs2Area->status = CDB_STAT_BUSY;
           cs2drv.phase = DRV_PAUSE;
           cs2drv.pausecount = cs2drv.endirq ? 0 : 1;
        }
        else
        {
           if (Cs2Area->repcnt < 0xE)
              Cs2Area->repcnt++;
           cs2drv.repeated = 1;
           Cs2Area->options = 0;
           Cs2Area->FAD = cs2drv.start;
           Cs2Area->track = Cs2FADToTrack(cs2drv.start);
           Cs2Area->status = CDB_STAT_BUSY;
           cs2drv.phase = DRV_SEEK_START;
           cs2drv.counter = DRV_SEEK_DELAY;
        }
     }
     else if (Cs2Area->isbufferfull && Cs2DriveIsData(cs2drv.sector))
     {
        /* the buffer is full: the drive pauses on the sector */
        cs2drv_fullpauses++;
        cs2drv.loaded = 0;
        Cs2Area->status = CDB_STAT_BUSY;
        cs2drv.phase = DRV_PAUSE;
        cs2drv.pausecount = 0;
     }
     else
     {
        cs2drv.repeated = 0;
        if (cs2drv.sectordone)
        {
           Cs2Area->status = CDB_STAT_PLAY;
           cs2drv.sectordone = 0;
        }
     }
  }
  return 1;
}

/* The drive's clock over `usec` of emulated time: on the SCSP's second,
   44,100 x 256 a second of 60 frames (NTSC frames are 1/59.94 s) */
int Cs2DriveExec(u32 usec)
{
  const u64 num = yabsys.IsPal ? 112896 : 11289600;
  const u64 den = yabsys.IsPal ? 10000 : 1001000;
  u64 acc = cs2drv.clkfrac + (u64)usec * num;
  if ((cs2drv.phase == DRV_SEEK_START || cs2drv.phase == DRV_SEEK) && cs2drv_fullpauses < CS2_STREAM_PAUSES)
     Cs2DiscActivity = 1;
  cs2drv.clkfrac = (u32)(acc % den);
  return Cs2DriveRun((s32)(acc / den));
}

void Cs2PlayDisc(void) {
  u32 pdspos;
  u32 pdepos;
  u32 pdpmode;

  // Get all the arguments
  pdspos = ((Cs2Area->reg.CR1 & 0xFF) << 16) | Cs2Area->reg.CR2;
  pdepos = ((Cs2Area->reg.CR3 & 0xFF) << 16) | Cs2Area->reg.CR4;
  pdpmode = Cs2Area->reg.CR3 >> 8;

  // Convert Start Position to playFAD
  if (pdspos == 0xFFFFFF || pdpmode == 0xFF) // This still isn't right
  {
     // No Change
  }
  else if (pdspos & 0x800000)
  {
     // FAD Mode
     Cs2Area->playFAD = (pdspos & 0xFFFFF);

     Cs2SetupDefaultPlayStats(Cs2FADToTrack(Cs2Area->playFAD), 0);

     if (!(pdpmode & 0x80))
        // Move pickup to start position
        Cs2Area->FAD = Cs2Area->playFAD;
  }
  else 
  {
     // Track Mode

     // If track == 0, set it to the first available track, or something like that
     if (pdspos == 0)
        pdspos = 0x0100;

     if (!(pdpmode & 0x80))
     {
        Cs2SetupDefaultPlayStats((u8)(pdspos >> 8), 1);
        Cs2Area->playFAD = Cs2Area->FAD;
        Cs2Area->track = (u8)(pdspos >> 8);
        Cs2Area->index = (u8)pdspos;
     }
     else
     {
        // Preserve Pickup Position
        Cs2SetupDefaultPlayStats((u8)(pdspos >> 8), 0);
     }
  }

  pdpmode &= 0x7F;

  // Only update max repeat if bits 0-6 aren't all set
  if (pdpmode != 0x7F)
     Cs2Area->maxrepeat = pdpmode;

  // Convert End Position to playendFAD
  if (pdepos == 0xFFFFFF)
  {
     // No Change
  }
  else if (pdepos & 0x800000)
  {
     // FAD Mode
     Cs2Area->playendFAD = Cs2Area->playFAD+(pdepos & 0xFFFFF);
  }
  else if (pdepos != 0)
  {
     // Track Mode

     // Normally if Sub-track index is out of range it should use 99. 
     // Unfortunately we're not handling sub-track indexes.
     //if ((pdepos & 0xFF) == 0) 
        Cs2Area->playendFAD = Cs2TrackToFAD((u16)(pdepos | 0x0063));
     //else
     //   Cs2Area->playendFAD = Cs2TrackToFAD((u16)pdepos);
  }
  else
  {
     // Default Mode
     Cs2Area->playendFAD = Cs2TrackToFAD(0xFFFF);
  }

  // setup play mode here
#ifdef CDDEBUG
  if (pdpmode != 0)
     CDLOG("cs2\t: playDisc: Unsupported play mode = %02X\n", pdpmode);
#endif

  Cs2Area->playtype = CDB_PLAYTYPE_SECTOR;
  Cs2DriveSeek(Cs2Area->playFAD, Cs2Area->playendFAD, Cs2Area->maxrepeat, CDB_HIRQ_PEND,
               (Cs2Area->reg.CR3 >> 8) & 0x80);
  Cs2Area->cdi->ReadAheadFAD(Cs2Area->FAD);

  doCDReport(Cs2Area->status);
  Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Seek_Disc.280x11.29">Seek Disc</a>
 */
void Cs2SeekDisc(void) {
  const u32 sdpos = ((Cs2Area->reg.CR1 & 0xFF) << 16) | Cs2Area->reg.CR2;

  /* The drive is busy until the seek ends; it then pauses on its target, as
     Mednafen's: a seek is a play that ends at once */
  Cs2Area->status = CDB_STAT_BUSY;

  if (sdpos == 0xFFFFFF)
  {
     /* Pause: the pickup stays where it is */
     Cs2DrivePause();
  }
  else if (sdpos == 0)
  {
     /* Stop: standby after the spin-down */
     Cs2Area->options = 0xFF;
     Cs2Area->repcnt = 0xFF;
     Cs2Area->ctrladdr = 0xFF;
     Cs2Area->track = 0xFF;
     Cs2Area->index = 0xFF;
     Cs2Area->FAD = 0xFFFFFFFF;
     Cs2DriveStop();
  }
  else if (Cs2Area->reg.CR1 & 0x80)
  {
     // Seek by FAD
     u32 sdFAD;
     int i;

     sdFAD = ((Cs2Area->reg.CR1 & 0x0F) << 16) | Cs2Area->reg.CR2;
     for (i = 0; i < 16; i++){
        u32 tfad = Cs2Area->TOC[i] & 0x00FFFFFF;
        if (tfad >= sdFAD){
           Cs2SetupDefaultPlayStats(i, 1);
           Cs2Area->FAD = sdFAD;
           break;
        }
     }
     Cs2DriveSeek(Cs2Area->FAD, 0, 0, 0, 0);
  }
  else
  {
     // Seek by track and index
     Cs2SetupDefaultPlayStats((Cs2Area->reg.CR2 >> 8), 1);
     Cs2Area->index = Cs2Area->reg.CR2 & 0xFF;
     Cs2DriveSeek(Cs2Area->FAD, 0, 0, 0, 0);
  }

  doCDReport(Cs2Area->status);
  Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Scan_Disc.280x12.29">Scan Disc</a>
 * \bug Needs implementation
 */
void Cs2ScanDisc(void) {
   Cs2Area->status = CDB_STAT_SCAN;

   // finish me
   Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Get_Subcode_Q.2FRW.280x20.29">Get Subcode Q/RW</a>
 */
void Cs2GetSubcodeQRW(void) {
   u32 rel_fad;
   u8 rel_m, rel_s, rel_f, m, s, f;

  // According to Tyranid's doc, the subcode type is stored in the low byte
  // of CR2. However, Sega's CDC library writes the type to the low byte
  // of CR1. Somehow I'd sooner believe Sega is right.
  switch(Cs2Area->reg.CR1 & 0xFF) {
     case 0:
             // Get Q Channel
             Cs2Area->reg.CR1 = (Cs2Area->status << 8) | 0;
             Cs2Area->reg.CR2 = 5;
             Cs2Area->reg.CR3 = 0;
             Cs2Area->reg.CR4 = 0;

             rel_fad = Cs2Area->FAD-(Cs2Area->TOC[Cs2Area->track-1] & 0xFFFFFF);
             Cs2FADToMSF(rel_fad, &rel_m, &rel_s, &rel_f);
             Cs2FADToMSF(Cs2Area->FAD, &m, &s, &f);
             
             Cs2Area->transscodeq[0] = Cs2Area->ctrladdr; // ctl/adr
             Cs2Area->transscodeq[1] = ToBCD(Cs2Area->track); // track number
             Cs2Area->transscodeq[2] = ToBCD(Cs2Area->index); // index
             Cs2Area->transscodeq[3] = ToBCD(rel_m); // relative M
             Cs2Area->transscodeq[4] = ToBCD(rel_s); // relative S
             Cs2Area->transscodeq[5] = ToBCD(rel_f); // relative F
             Cs2Area->transscodeq[6] = 0; 
             Cs2Area->transscodeq[7] = ToBCD(m); // M
             Cs2Area->transscodeq[8] = ToBCD(s); // S
             Cs2Area->transscodeq[9] = ToBCD(f); // F

             Cs2Area->transfercount = 0;
             Cs2Area->infotranstype = 3;
             break;
     case 1:
     {
             // Get RW Channel
             static int lastfad=0;
             static u16 group=0;
             int i;

             Cs2Area->reg.CR1 = (Cs2Area->status << 8) | 0;
             Cs2Area->reg.CR2 = 12;
             Cs2Area->reg.CR3 = 0;
             if (Cs2Area->FAD != lastfad)
             {
                lastfad = Cs2Area->FAD;
                group = 0;
             }
             else
                group++;
             Cs2Area->reg.CR4 = group; // Subcode flag

             for (i = 0; i < 24; i++)
                Cs2Area->transscoderw[i] = Cs2Area->workblock.data[2352+i+(24*group)] & 0x3F;

             Cs2Area->transfercount = 0;
             Cs2Area->infotranstype = 4;
             break;
     }
     default: break;
  }

  Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK | CDB_HIRQ_DRDY;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Determine track number from Frame Address
 * @param[in]  val FAD value
 * \return track index, 0 on failure if FAD not found, or 0xFF if TOC is invalid
 */
u8 Cs2FADToTrack(u32 val) {
  int i;
  for (i = 0; i < 99; i++)
  {
     if (Cs2Area->TOC[i] == 0xFFFFFFFF) return 0xFF;

     if (val >= (Cs2Area->TOC[i] & 0xFFFFFF) && val < (Cs2Area->TOC[i + 1] & 0xFFFFFF))
        return (i + 1);
  }

  return 0;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Determine Frame Address from track number and index
 * @param[in]  trackandindex Track and Index
 * \return frame address or 0 if not found
 */
u32 Cs2TrackToFAD(u16 trackandindex) {
  if (trackandindex == 0xFFFF)
     // leadout position
     return (Cs2Area->TOC[101] & 0x00FFFFFF); 
  if (trackandindex != 0x0000)
  {
     // regular track
     // (really, we should be fetching subcode q's here)
     if ((trackandindex & 0xFF) == 0x01)
        // Return Start of Track
        return (Cs2Area->TOC[(trackandindex >> 8) - 1] & 0x00FFFFFF);
     else if ((trackandindex & 0xFF) == 0x63)
        // Return End of Track
        return ((Cs2Area->TOC[(trackandindex >> 8)] & 0x00FFFFFF) - 1);
  }

  // assume it's leadin
  return 0;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Determine MSF from Frame Address
 * @param[in]  val FAD value
 * @param[out] m minute
 * @param[out] s second
 * @param[out] f frame
 */
void Cs2FADToMSF(u32 val, u8 *m, u8 *s, u8 *f)
{
   u32 temp;
   m[0] = val / 4500;
   temp = val % 4500;
   s[0] = temp / 75;
   f[0] = temp % 75;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Set Play Status to basic defaults
 * @param[in]  track_number Track Number
 * @param[in]  writeFAD     Updates FAD value if set to 1
 */
void Cs2SetupDefaultPlayStats(u8 track_number, int writeFAD) {
  if (track_number != 0xFF)
  {
     Cs2Area->options = 0;
     Cs2Area->repcnt = 0;
     Cs2Area->ctrladdr = (u8)(Cs2Area->TOC[track_number - 1] >> 24);
     Cs2Area->index = 1;
     Cs2Area->track = track_number;
     if (writeFAD)
        Cs2Area->FAD = Cs2Area->TOC[track_number - 1] & 0x00FFFFFF;
  }
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Read Sector Data without Filtering
 * @param[in]  rufsFAD Frame Address to read
 * \return partition_struct * where data was read to
 */
partition_struct * Cs2ReadUnFilteredSector(u32 rufsFAD) {
  partition_struct * rufspartition;
  char syncheader[12] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                          0xFF, 0xFF, 0xFF, 0x00};

  if ((rufspartition = Cs2GetPartition(Cs2Area->outconcddev)) != NULL && !Cs2Area->isbufferfull)
  {
     // Allocate Block
     rufspartition->block[rufspartition->numblocks] = Cs2AllocateBlock(&rufspartition->blocknum[rufspartition->numblocks], Cs2Area->getsectsize);

     if (rufspartition->block[rufspartition->numblocks] == NULL)
        return NULL;

     // read a sector using cd interface function
     if (!Cs2Area->cdi->ReadSectorFAD(rufsFAD, Cs2Area->workblock.data))
        return NULL;

     // convert raw sector to type specified in getsectsize
     switch(Cs2Area->getsectsize)
     {
        case 2048: // user data only
                   if (Cs2Area->workblock.data[0xF] == 0x02)
                   {
                      // is it form1/form2 data?
                      if (!(Cs2Area->workblock.data[0x12] & 0x20))
                      {
                         // form 1
                         memcpy(rufspartition->block[rufspartition->numblocks]->data,
                                Cs2Area->workblock.data + 24, 2048);
                         Cs2Area->workblock.size = Cs2Area->getsectsize;
                      }
                      else
                      {
                         // form 2
                         memcpy(rufspartition->block[rufspartition->numblocks]->data,
                                Cs2Area->workblock.data + 24, 2324);
                         Cs2Area->workblock.size = 2324;
                      }
                   }
                   else
                   {
                      memcpy(rufspartition->block[rufspartition->numblocks]->data,
                             Cs2Area->workblock.data + 16, 2048);
                      Cs2Area->workblock.size = Cs2Area->getsectsize;
                   }
                   break;
        case 2336: // skip sync+header data
                   memcpy(rufspartition->block[rufspartition->numblocks]->data,
                   Cs2Area->workblock.data + 16, 2336);
                   Cs2Area->workblock.size = Cs2Area->getsectsize;
                   break;
        case 2340: // skip sync data
                   memcpy(rufspartition->block[rufspartition->numblocks]->data,
                   Cs2Area->workblock.data + 12, 2340);
                   Cs2Area->workblock.size = Cs2Area->getsectsize;
                   break;
        case 2352: // no conversion needed
                   Cs2Area->workblock.size = Cs2Area->getsectsize;
                   break;
        default: break;
     }

     // if mode 2 track, setup the subheader values
     if (memcmp(syncheader, Cs2Area->workblock.data, 12) == 0 &&
         Cs2Area->workblock.data[0xF] == 0x02)
     {
        rufspartition->block[rufspartition->numblocks]->fn = Cs2Area->workblock.data[0x10];
        rufspartition->block[rufspartition->numblocks]->cn = Cs2Area->workblock.data[0x11];
        rufspartition->block[rufspartition->numblocks]->sm = Cs2Area->workblock.data[0x12];
        rufspartition->block[rufspartition->numblocks]->ci = Cs2Area->workblock.data[0x13];
     }

     Cs2Area->workblock.FAD = rufsFAD;

     // Modify Partition values
     if (rufspartition->size == -1) rufspartition->size = 0;
     rufspartition->size += rufspartition->block[rufspartition->numblocks]->size;
     rufspartition->numblocks++;

     return rufspartition;
  }

  return NULL;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Read Sector Data with Filtering
 * @param[in]  rfsFAD    Frame Address to read
 * @param[out] partition partition where data was read to
 * \return 0 on success, < 0 on failure
 */
int Cs2ReadFilteredSector(u32 rfsFAD, partition_struct **partition) {
  char syncheader[12] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                          0xFF, 0xFF, 0xFF, 0x00};
  int isaudio = 0;

  if (Cs2Area->outconcddev == NULL || Cs2Area->isbufferfull)
  {
     /* CD audio goes to the SCSP, not through the filters and the buffer:
      * games disconnect the CD device or leave the buffer full while music
      * plays (Virtua Fighter 2's fights were silent: the pickup never moved
      * on from the first sector of the track) */
     const u8 track = Cs2FADToTrack(rfsFAD);
     if (track >= 1 && track <= 99 && !((Cs2Area->TOC[track - 1] >> 24) & 0x40) &&
         Cs2Area->cdi->ReadSectorFAD(rfsFAD, Cs2Area->workblock.data))
     {
        Cs2Area->isaudio = 1;
        Cs2SetTiming(1);
        ScspReceiveCDDA(Cs2Area->workblock.data);
        *partition = NULL;
        return 0;
     }
  }
  else
  {     
     // read a sector using cd interface function to workblock.data
     if (!Cs2Area->cdi->ReadSectorFAD(rfsFAD, Cs2Area->workblock.data))
     {
        *partition = NULL;
        return -2;
     }

     Cs2Area->workblock.size = Cs2Area->getsectsize;
     Cs2Area->workblock.FAD = rfsFAD;

     if (memcmp(syncheader, Cs2Area->workblock.data, 12) != 0) isaudio = 1;

     // force 1x speed if reading from an audio track
     Cs2Area->isaudio = isaudio;
     Cs2SetTiming(1);

     // if mode 2 track, setup the subheader values
     if (isaudio)
     {
        ScspReceiveCDDA(Cs2Area->workblock.data);
        *partition = NULL;
        return 0;
     }
     else if (Cs2Area->workblock.data[0xF] == 0x02)
     {
        // if it's form 2 data the sector size should be 2324
        if (Cs2Area->workblock.data[0x12] & 0x20) Cs2Area->workblock.size = 2324;

        Cs2Area->workblock.fn = Cs2Area->workblock.data[0x10];
        Cs2Area->workblock.cn = Cs2Area->workblock.data[0x11];
        Cs2Area->workblock.sm = Cs2Area->workblock.data[0x12];
        Cs2Area->workblock.ci = Cs2Area->workblock.data[0x13];
     }


     // pass workblock to filter function(after it identifies partition,
     // it should allocate the partition block, setup/change the partition
     // values, and copy workblock to the allocated block)        
     *partition = Cs2FilterData(Cs2Area->outconcddev, isaudio);
     return 0;
  }

  *partition = NULL;
  return -1;
}
