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

/*! \file cs2.c
    \brief A-bus CS2 emulation functions. Mainly CD-Block code.
*/

#include "cs2_local.h"

Cs2 * Cs2Area = NULL;
ip_struct *cdip = NULL;

extern CDInterface *CDCoreList[];

//////////////////////////////////////////////////////////////////////////////


//////////////////////////////////////////////////////////////////////////////

/*!
 * Reads byte from CS2 memory region
 * @param[in]  sh   The current SH2 context
 * @param[in]  addr Memory Address
 * \return     Byte read from CS2 area
 */
u8 FASTCALL Cs2ReadByte(SH2_struct *sh, u32 addr)
{
   return CartridgeArea->Cs2ReadByte(sh, addr);
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Writes byte to CS2 memory region
 * @param[in]  sh   The current SH2 context
 * @param[in]  addr Memory Address
 * @param[in]  val  Data to write to CS2 area
 */
void FASTCALL Cs2WriteByte(SH2_struct *sh, u32 addr, u8 val)
{
   CartridgeArea->Cs2WriteByte(sh, addr, val);
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Reads word from CS2 memory region
 * @param[in]  sh   The current SH2 context
 * @param[in]  addr Memory Address
 * \return     Word read from CS2 area
 * \bug        Mapping isn't quite correct(as noted in source)
 */
// A periodic report that falls due while a command is in progress (CR1
// written, CR4 of the response not yet read) waits for the response to be
// read. Skipping it, as before, starved games that poll the CD block without
// a pause: with SH-2 slices of a whole line the host is always mid-command at
// the report, the status never carries PERI, and Rayman's stream library
// waits for it forever.
static int cs2_periodic_pending = 0;

/* YAB_CDLOG=1: the CD log (commands, and the drive's status and position in the periodic reports) */
static int Cs2CdLog(void)
{
   static int cdlog = -1;
   if (cdlog < 0)
      cdlog = getenv("YAB_CDLOG") && getenv("YAB_CDLOG")[0] == '1';
   return cdlog;
}

static void Cs2PeriodicReport(void) {
   if (Cs2CdLog())
   {
      /* a line when the status changes, and every 15th report */
      static u8 last = 0xFF;
      static u32 n = 0;
      extern u32 vdp2_frame_number;
      if ((Cs2Area->status & 0xF) != last || ++n % 15 == 0)
      {
         extern u32 ScspCddaBuffered(void);
         fprintf(stderr, "rep %u st %x fad %06x audio %d period %u cdda %u\n", vdp2_frame_number,
                 Cs2Area->status & 0xF, Cs2Area->FAD, Cs2Area->isaudio, Cs2Area->_periodictiming,
                 ScspCddaBuffered());
      }
      last = Cs2Area->status & 0xF;
   }
   Cs2Area->status |= CDB_STAT_PERI;
   doCDReport(Cs2Area->status);
   Cs2Area->reg.HIRQ |= CDB_HIRQ_SCDQ;
}

u16 FASTCALL Cs2ReadWord(SH2_struct *sh, u32 addr) {
  u16 val = 0;
  addr &= 0xFFFFF; // fix me(I should really have proper mapping)

  switch(addr) {
    case 0x90008:
    case 0x9000A:
                  val = Cs2Area->reg.HIRQ;

                  if (Cs2Area->isbufferfull)
                    val |= CDB_HIRQ_BFUL;
                  else
                    val &= ~CDB_HIRQ_BFUL;

                  if (Cs2Area->isdiskchanged)
                    val |= CDB_HIRQ_DCHG;
                  else
                    val &= ~CDB_HIRQ_DCHG;

                  if (Cs2Area->isonesectorstored)
                    val |= CDB_HIRQ_CSCT;
                  else
                    val &= ~CDB_HIRQ_CSCT;

                  Cs2Area->reg.HIRQ = val;

//                  CDLOG("cs2\t: Hirq read, Hirq mask = %x - ret: %x\n", Memory::getWord(0x9000C), val);
                  return val;
    case 0x9000C: 
    case 0x9000E: return Cs2Area->reg.HIRQMASK;
    case 0x90018:
    case 0x9001A: return Cs2Area->reg.CR1;
    case 0x9001C:
    case 0x9001E: return Cs2Area->reg.CR2;
    case 0x90020:
    case 0x90022: return Cs2Area->reg.CR3;
    case 0x90024:
    case 0x90026: Cs2Area->_command = 0;
                  val = Cs2Area->reg.CR4;
                  if (cs2_periodic_pending) {
                     cs2_periodic_pending = 0;
                     Cs2PeriodicReport();
                  }
                  return val;
    case 0x90028:
    case 0x9002A: return Cs2Area->reg.MPEGRGB;
    case 0x98000:
                  // transfer info
                  switch (Cs2Area->infotranstype) {
                     case 0:
                             // Get Toc Data
                             if (Cs2Area->transfercount % 4 == 0)
                                val = (u16)((Cs2Area->TOC[Cs2Area->transfercount >> 2] & 0xFFFF0000) >> 16);
                             else
                                val = (u16)Cs2Area->TOC[Cs2Area->transfercount >> 2];

                             Cs2Area->transfercount += 2;
                             Cs2Area->cdwnum += 2;

                             if (Cs2Area->transfercount > (0xCC * 2))
                             {
                                Cs2Area->transfercount = 0;
                                Cs2Area->infotranstype = -1;
                             }
                             break;
                     case 1:
                             // Get File Info(1 file info)
                             val = (Cs2Area->transfileinfo[Cs2Area->transfercount] << 8) |
                                    Cs2Area->transfileinfo[Cs2Area->transfercount + 1];
                             Cs2Area->transfercount += 2;
                             Cs2Area->cdwnum += 2;

                             if (Cs2Area->transfercount > (0x6 * 2))
                             {
                                Cs2Area->transfercount = 0;
                                Cs2Area->infotranstype = -1;
                             }

                             break;
                     case 2:
                             // Get File Info(254 file info)

                             // Do we need to retrieve the next file info?
                             if (Cs2Area->transfercount % (0x6 * 2) == 0) {
                               // yes we do
                               Cs2SetupFileInfoTransfer(2 + (Cs2Area->transfercount / (0x6 * 2)));
                             }

                             val = (Cs2Area->transfileinfo[Cs2Area->transfercount % (0x6 * 2)] << 8) |
                                    Cs2Area->transfileinfo[Cs2Area->transfercount % (0x6 * 2) + 1];

                             Cs2Area->transfercount += 2;
                             Cs2Area->cdwnum += 2;

                             if (Cs2Area->transfercount > (254 * (0x6 * 2)))
                             {
                                Cs2Area->transfercount = 0;
                                Cs2Area->infotranstype = -1;
                             }

                             break;
                     case 3:
                             // Get Subcode Q
                             val = (Cs2Area->transscodeq[Cs2Area->transfercount] << 8) |
                                    Cs2Area->transscodeq[Cs2Area->transfercount + 1];

                             Cs2Area->transfercount += 2;
                             Cs2Area->cdwnum += 2;

                             if (Cs2Area->transfercount > (5 * 2))
                             {
                                Cs2Area->transfercount = 0;
                                Cs2Area->infotranstype = -1;
                             }
                             break;
                     case 4:
                             // Get Subcode RW
                             val = (Cs2Area->transscoderw[Cs2Area->transfercount] << 8) |
                                    Cs2Area->transscoderw[Cs2Area->transfercount + 1];

                             Cs2Area->transfercount += 2;
                             Cs2Area->cdwnum += 2;

                             if (Cs2Area->transfercount > (12 * 2))
                             {
                                Cs2Area->transfercount = 0;
                                Cs2Area->infotranstype = -1;
                             }
                             break;
                     default: break;
                  }
                  break;
    default:
             LOG("cs2\t: Undocumented register read %08X\n", addr);
//             val = T3ReadWord(Cs2Area->mem, addr);
             break;
  }

  return val;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Writes word to CS2 memory region
 * @param[in]  sh   The current SH2 context
 * @param[in]  addr Memory Address
 * @param[in]  val  Data to write to CS2 area
 * \bug        Mapping isn't quite correct(as noted in source)
 */
void FASTCALL Cs2WriteWord(SH2_struct *sh, u32 addr, u16 val) {
  addr &= 0xFFFFF; // fix me(I should really have proper mapping)

  switch(addr) {
    case 0x90008:
    case 0x9000A:
                  Cs2Area->reg.HIRQ &= val;
                  return;
    case 0x9000C: 
    case 0x9000E: Cs2Area->reg.HIRQMASK = val;
                  return;
    case 0x90018: 
    case 0x9001A: Cs2Area->status &= ~CDB_STAT_PERI;
                  Cs2Area->_command = 1;
                  Cs2Area->reg.CR1 = val;
                  return;
    case 0x9001C:
    case 0x9001E: Cs2Area->reg.CR2 = val;
                  return;
    case 0x90020:
    case 0x90022: Cs2Area->reg.CR3 = val;
                  return;
    case 0x90024:
    case 0x90026: Cs2Area->reg.CR4 = val;
                  Cs2SetCommandTiming(Cs2Area->reg.CR1 >> 8);
                  return;
    case 0x90028:
    case 0x9002A: Cs2Area->reg.MPEGRGB = val;
                  return;
    default:
             LOG("cs2\t:Undocumented register write %08X\n", addr);
//                  T3WriteWord(Cs2Area->mem, addr, val);
             break;
  }
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Reads long from CS2 memory region
 * @param[in]  sh   The current SH2 context
 * @param[in]  addr Memory Address
 * \return     Long read from CS2 area
 * \bug        Mapping isn't quite correct(as noted in source)
 */
u32 FASTCALL Cs2ReadLong(SH2_struct *sh, u32 addr) {
  s32 i;
  u32 val = 0;
  addr &= 0xFFFFF; // fix me(I should really have proper mapping)

  switch(addr) {
    case 0x90008:
                  val = Cs2Area->reg.HIRQ;

                  if (Cs2Area->isbufferfull)
                    val |= CDB_HIRQ_BFUL;
                  else
                    val &= ~CDB_HIRQ_BFUL;

                  if (Cs2Area->isdiskchanged)
                    val |= CDB_HIRQ_DCHG;
                  else
                    val &= ~CDB_HIRQ_DCHG;

                  if (Cs2Area->isonesectorstored)
                    val |= CDB_HIRQ_CSCT;
                  else
                    val &= ~CDB_HIRQ_CSCT;

                  Cs2Area->reg.HIRQ = (u16)val;

                  val |= (val << 16);
                  return val;
    case 0x9000C: return ((Cs2Area->reg.HIRQMASK << 16) | Cs2Area->reg.HIRQMASK);
    case 0x90018: return ((Cs2Area->reg.CR1 << 16) | Cs2Area->reg.CR1);
    case 0x9001C: return ((Cs2Area->reg.CR2 << 16) | Cs2Area->reg.CR2);
    case 0x90020: return ((Cs2Area->reg.CR3 << 16) | Cs2Area->reg.CR3);
    case 0x90024: Cs2Area->_command = 0;
                  return ((Cs2Area->reg.CR4 << 16) | Cs2Area->reg.CR4);
    case 0x90028: return ((Cs2Area->reg.MPEGRGB << 16) | Cs2Area->reg.MPEGRGB);
    case 0x18000:
                  // transfer data
                  if (Cs2Area->datatranstype != CDB_DATATRANSTYPE_INVALID)
                  {
                     // get sector: Get Sector Data / Get Then Delete Sector
                     // Data start at the sector offset the command asked for
                     // (datatranssectpos); reading from the partition's first
                     // sector made VF2 play one sector of a voice over and over

                     // Make sure we still have sectors to transfer
                     if (Cs2Area->datanumsecttrans < Cs2Area->datasectstotrans)
                     {
                        // Transfer Data
                        const u8 *ptr = &Cs2Area->datatranspartition->block[Cs2Area->datatranssectpos + Cs2Area->datanumsecttrans]->data[Cs2Area->datatransoffset];

                        if (Cs2Area->datatranspartition->block[Cs2Area->datatranssectpos + Cs2Area->datanumsecttrans] == NULL)
                        {
                           CDLOG("cs2\t: datatranspartition->block[Cs2Area->datanumsecttrans] was NULL");
                           return 0;
                        }
#ifdef WORDS_BIGENDIAN
                        val = *((const u32 *) ptr);
#else
                        val = BSWAP32(*((const u32 *) ptr));
#endif

                        // increment datatransoffset/cdwnum
                        Cs2Area->cdwnum += 4;
                        Cs2Area->datatransoffset += 4;

                        // Make sure we're not beyond the sector size boundary
                        if (Cs2Area->datatransoffset >= Cs2Area->datatranspartition->block[Cs2Area->datatranssectpos + Cs2Area->datanumsecttrans]->size)
                        {
                           Cs2Area->datatransoffset = 0;
                           Cs2Area->datanumsecttrans++;
                        }
                     }
                     else
                     {
                        if (Cs2Area->datatranstype == CDB_DATATRANSTYPE_GETDELSECTOR)
                        {
                           // Ok, so we don't have any more sectors to
                           // transfer, might as well delete them all.

                           Cs2Area->datatranstype = CDB_DATATRANSTYPE_INVALID;

                           // free blocks
                           for (i = Cs2Area->datatranssectpos; i < (Cs2Area->datatranssectpos+Cs2Area->datasectstotrans); i++)
                           {
                              Cs2FreeBlock(Cs2Area->datatranspartition->block[i]);
                              Cs2Area->datatranspartition->block[i] = NULL;
                              Cs2Area->datatranspartition->blocknum[i] = 0xFF;
                           }

                           // sort remaining blocks
                           Cs2SortBlocks(Cs2Area->datatranspartition);

                           Cs2Area->datatranspartition->size -= Cs2Area->cdwnum;
                           Cs2Area->datatranspartition->numblocks -= Cs2Area->datasectstotrans;

                           CDLOG("cs2\t: datatranspartition->size = %x\n", Cs2Area->datatranspartition->size);
                        }
                     }
                  }
                  break;
    default:
             LOG("cs2\t: Undocumented register read %08X\n", addr);
//             val = T3ReadLong(Cs2Area->mem, addr);
             break;
  }

  return val;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Writes long to CS2 memory region
 * @param[in]  sh   The current SH2 context
 * @param[in]  addr Memory Address
 * @param[in]  val  Data to write to CS2 area
 * \bug        Mapping isn't quite correct(as noted in source)
 */
void FASTCALL Cs2WriteLong(SH2_struct *sh, u32 addr, u32 val) {
   addr &= 0xFFFFF; // fix me(I should really have proper mapping)

   switch (addr)
   {
      case 0x18000:
         // transfer data
         if (Cs2Area->datatranstype == CDB_DATATRANSTYPE_PUTSECTOR)
         {
            // put sector

            // Make sure we still have sectors to transfer
            if (Cs2Area->datanumsecttrans < Cs2Area->datasectstotrans)
            {
               // Transfer Data
               const u8 *ptr = &Cs2Area->datatranspartition->block[Cs2Area->datanumsecttrans]->data[Cs2Area->datatransoffset];

               if (Cs2Area->datatranspartition->block[Cs2Area->datanumsecttrans] == NULL)
               {
                  CDLOG("cs2\t: datatranspartition->block[Cs2Area->datanumsecttrans] was NULL");
                  return;
               }
#ifdef WORDS_BIGENDIAN
               *((u32 *) ptr) = val;
#else
               *((u32 *) ptr) = BSWAP32(val);
#endif

               // increment datatransoffset/cdwnum
               Cs2Area->cdwnum += 4;
               Cs2Area->datatransoffset += 4;

               // Make sure we're not beyond the sector size boundary
               if (Cs2Area->datatransoffset >= Cs2Area->datatranspartition->block[Cs2Area->datanumsecttrans]->size)
               {
                  Cs2Area->datatransoffset = 0;
                  Cs2Area->datanumsecttrans++;
						if (Cs2Area->datanumsecttrans >= Cs2Area->datasectstotrans)
							Cs2Area->reg.HIRQ |= CDB_HIRQ_EHST;
               }
            }
         }
         break;
      default:
		   LOG("cs2\t: Undocumented register write %08X\n", addr);
//         T3WriteLong(Cs2Area->mem, addr, val);
         break;
   }
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Bulk Data Transfer from CD Block(as though 0x25818000 had been read that many times)
 * @param[out] dest  Destination memory pointer(uses type-1 memory layout) 
 * @param[in]  count Number of long's to copy over
 */
void FASTCALL Cs2RapidCopyT1(void *dest, u32 count)
{
   u8 *dest8 = (u8 *) dest;

   if (Cs2Area->datatranstype != CDB_DATATRANSTYPE_INVALID)
   {
      // Copy as many sectors as we have left, one sector at a time

      while (count > 0 && Cs2Area->datanumsecttrans < Cs2Area->datasectstotrans)
      {
         const u8 *src = &Cs2Area->datatranspartition->block[Cs2Area->datatranssectpos + Cs2Area->datanumsecttrans]->data[Cs2Area->datatransoffset];
         const u32 size = Cs2Area->datatranspartition->block[Cs2Area->datatranssectpos + Cs2Area->datanumsecttrans]->size;
         const u32 max = size - Cs2Area->datatransoffset;
         const u32 copy = (max < count*4) ? max : count*4;
         memcpy(dest8, src, copy);
         dest8 += copy;
         count -= copy/4;
         Cs2Area->datatransoffset += copy;
         Cs2Area->cdwnum += copy;

         // Update the sector index if we reached the end of the sector
         if (Cs2Area->datatransoffset >= size)
         {
            Cs2Area->datatransoffset = 0;
            Cs2Area->datanumsecttrans++;
         }
      }

      // If we're in delete mode and we read through everything in memory,
      // delete the sectors
      if (Cs2Area->datatranstype == CDB_DATATRANSTYPE_GETDELSECTOR
       && Cs2Area->datanumsecttrans >= Cs2Area->datasectstotrans)
      {
         u32 i;

         Cs2Area->datatranstype = CDB_DATATRANSTYPE_INVALID;

         for (i = Cs2Area->datatranssectpos; i < (Cs2Area->datatranssectpos+Cs2Area->datasectstotrans); i++)
         {
            Cs2FreeBlock(Cs2Area->datatranspartition->block[i]);
            Cs2Area->datatranspartition->block[i] = NULL;
            Cs2Area->datatranspartition->blocknum[i] = 0xFF;
         }

         Cs2SortBlocks(Cs2Area->datatranspartition);

         Cs2Area->datatranspartition->size -= Cs2Area->cdwnum;
         Cs2Area->datatranspartition->numblocks -= Cs2Area->datasectstotrans;

         CDLOG("cs2\t: datatranspartition->size = %x\n", Cs2Area->datatranspartition->size);
      }
   }

   if (count > 0)    
   {
      // We tried to copy more data than was stored, so fill the rest of
      // the buffer with dummy data
      memset(dest8, 0xCD, count*4);
   }
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Bulk Data Transfer from CD Block(as though 0x25818000 had been read that many times)
 * @param[out] dest  Destination memory pointer(uses type-2 memory layout) 
 * @param[in]  count Number of long's to copy over
 */
void FASTCALL Cs2RapidCopyT2(void *dest, u32 count)
{
   u32 *dest32 = (u32 *) dest;

   if (Cs2Area->datatranstype != CDB_DATATRANSTYPE_INVALID)
   {
      // Copy as many sectors as we have left, one sector at a time; copy
      // four words at a time where possible to improve data parallelism

      while (count > 0 && Cs2Area->datanumsecttrans < Cs2Area->datasectstotrans)
      {
         const u8 *src = &Cs2Area->datatranspartition->block[Cs2Area->datatranssectpos + Cs2Area->datanumsecttrans]->data[Cs2Area->datatransoffset];
         const u32 size = Cs2Area->datatranspartition->block[Cs2Area->datatranssectpos + Cs2Area->datanumsecttrans]->size;
         const u32 max = size - Cs2Area->datatransoffset;
         const u32 copy = (max < count*4) ? max : count*4;
         u32 i = 0;
         if (copy >= 16) {
            for (; i < copy-12; i += 16, src += 16, dest32 += 4)
            {
               u32 word0, word1, word2, word3;
#ifdef WORDS_BIGENDIAN
               word0 = ((u32 *)src)[0];
               word1 = ((u32 *)src)[1];
               word2 = ((u32 *)src)[2];
               word3 = ((u32 *)src)[3];
#else
               word0 = BSWAP16(((u32 *)src)[0]);
               word1 = BSWAP16(((u32 *)src)[1]);
               word2 = BSWAP16(((u32 *)src)[2]);
               word3 = BSWAP16(((u32 *)src)[3]);
#endif
               dest32[0] = word0;
               dest32[1] = word1;
               dest32[2] = word2;
               dest32[3] = word3;
            }
         }
         for (; i < copy; i += 4, src += 4, dest32++)
         {
#ifdef WORDS_BIGENDIAN
            *dest32 = *(u32 *)src;
#else
            *dest32 = BSWAP16(*(u32 *)src);
#endif
         }
         count -= copy/4;
         Cs2Area->datatransoffset += copy;
         Cs2Area->cdwnum += copy;

         if (Cs2Area->datatransoffset >= size)
         {
            Cs2Area->datatransoffset = 0;
            Cs2Area->datanumsecttrans++;
         }
      }

      if (Cs2Area->datatranstype == CDB_DATATRANSTYPE_GETDELSECTOR
       && Cs2Area->datanumsecttrans >= Cs2Area->datasectstotrans)
      {
         u32 i;

         Cs2Area->datatranstype = CDB_DATATRANSTYPE_INVALID;

         for (i = Cs2Area->datatranssectpos; i < (Cs2Area->datatranssectpos+Cs2Area->datasectstotrans); i++)
         {
            Cs2FreeBlock(Cs2Area->datatranspartition->block[i]);
            Cs2Area->datatranspartition->block[i] = NULL;
            Cs2Area->datatranspartition->blocknum[i] = 0xFF;
         }

         Cs2SortBlocks(Cs2Area->datatranspartition);

         Cs2Area->datatranspartition->size -= Cs2Area->cdwnum;
         Cs2Area->datatranspartition->numblocks -= Cs2Area->datasectstotrans;

         CDLOG("cs2\t: datatranspartition->size = %x\n", Cs2Area->datatranspartition->size);
      }
   }

   if (count > 0)    
   {
      memset(dest32, 0xCD, count*4);
   }
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CS2 region Initialization. Sets up CD Core, Netlink, and JP Modem(if they're enabled)
 * @param[in]  carttype   Type of Cartridge connected(if any)
 * @param[in]  coreid     CD core id to use for emulating cd device
 * @param[in]  cdpath     Path to cd device
 * @param[in]  mpegpath   Path to MPEG ROM
 * @param[in]  modemip    Netlink/JP Modem IP to connect to or receive data from
 * @param[in]  modemport  Netlink/JP Modem Port to connect to or receive data from
 * \return 0 on success, < 0 on error
 */
int Cs2Init(int carttype, int coreid, const char *cdpath, const char *mpegpath, const char *modemip, const char *modemport) {
   int ret;

   if ((Cs2Area = (Cs2 *) malloc(sizeof(Cs2))) == NULL)
      return -1;
   memset(Cs2Area, 0, sizeof(*Cs2Area));

   Cs2Area->carttype = carttype;
   Cs2Area->mpegpath = mpegpath;
   Cs2Area->cdi=NULL;

   if ((ret = Cs2ChangeCDCore(coreid, cdpath)) != 0)
      return ret;

   Cs2Reset();

   // If Modem is connected, set the registers
   if(Cs2Area->carttype == CART_NETLINK)
   {
      if ((ret = NetlinkInit(modemip, modemport)) != 0)
         return ret;
   }
   else if (Cs2Area->carttype == CART_JAPMODEM)
   {
      if ((ret = JapModemInit(modemip, modemport)) != 0)
         return ret;
   }

   if ((cdip = (ip_struct *) calloc(sizeof(ip_struct), 1)) == NULL)
      return -1;

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Load new CD core and path.
 * @param[in]  coreid   CD core id to use for emulating cd device
 * @param[in]  cdpath   Path to cd device
 */
int Cs2ChangeCDCore(int coreid, const char *cdpath)
{
   int i;

   // Make sure the old core is freed
   if (Cs2Area->cdi != NULL)
      Cs2Area->cdi->DeInit();

   // So which core do we want?
   if (coreid == CDCORE_DEFAULT)
      coreid = 0; // Assume we want the first one

   // Go through core list and find the id
   for (i = 0; CDCoreList[i] != NULL; i++)
   {
      if (CDCoreList[i]->id == coreid)
      {
         // Set to current core
         Cs2Area->cdi = CDCoreList[i];
         break;
      }
   }

   if (Cs2Area->cdi == NULL)
   {
      Cs2Area->cdi = &DummyCD;
      return -1;
   }

   if (Cs2Area->cdi->Init(cdpath) != 0)
   {
      // This might be helpful.
      YabSetError(YAB_ERR_CANNOTINIT, (void *)Cs2Area->cdi->Name);

      // Since it failed, instead of it being fatal, we'll just use the dummy
      // core instead
      Cs2Area->cdi = &DummyCD;
   }

   Cs2Area->isdiskchanged = 1;
   Cs2Area->status = CDB_STAT_PAUSE;
   SmpcRecheckRegion();

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CS2 region Deinitialization.
 */
void Cs2DeInit(void) {
   if(Cs2Area != NULL) {
      if (Cs2Area->cdi != NULL) {
         Cs2Area->cdi->DeInit();
      }

      if(Cs2Area->carttype == CART_NETLINK)
         NetlinkDeInit();
      else if (Cs2Area->carttype == CART_JAPMODEM)
         JapModemDeInit();

      free(Cs2Area);
   }
   Cs2Area = NULL;

   if (cdip)
      free(cdip);
   cdip = NULL;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CS2 region reset. Puts the CD Block in a sane state, resets MPEG card, Netlink and JP Modem(if enabled)
 */
void Cs2Reset(void) {
  u32 i, i2;

  switch (Cs2Area->cdi->GetStatus())
  {
     case 0:   
     case 1:
             Cs2Area->status = CDB_STAT_PAUSE;
             Cs2Area->FAD = 150;
             Cs2Area->options = 0;
             Cs2Area->repcnt = 0;
             Cs2Area->ctrladdr = 0x41;
             Cs2Area->track = 1;
             Cs2Area->index = 1;
             break;
     case 2:
             Cs2Area->status = CDB_STAT_NODISC;

             Cs2Area->FAD = 0xFFFFFFFF;
             Cs2Area->options = 0xFF;
             Cs2Area->repcnt = 0xFF;
             Cs2Area->ctrladdr = 0xFF;
             Cs2Area->track = 0xFF;
             Cs2Area->index = 0xFF;
             break;
     case 3:
             Cs2Area->status = CDB_STAT_OPEN;

             Cs2Area->FAD = 0xFFFFFFFF;
             Cs2Area->options = 0xFF;
             Cs2Area->repcnt = 0xFF;
             Cs2Area->ctrladdr = 0xFF;
             Cs2Area->track = 0xFF;
             Cs2Area->index = 0xFF;
             break;
     default: break;
  }

  Cs2Area->infotranstype = -1;
  Cs2Area->datatranstype = CDB_DATATRANSTYPE_INVALID;
  Cs2Area->transfercount = 0;
  Cs2Area->cdwnum = 0;
  Cs2Area->getsectsize = Cs2Area->putsectsize = 2048;
  Cs2Area->isdiskchanged = 1;
  Cs2Area->isbufferfull = 0;
  Cs2Area->isonesectorstored = 0;
  Cs2Area->isaudio = 0;

  Cs2Area->reg.CR1 = ( 0 <<8) | 'C';
  Cs2Area->reg.CR2 = ('D'<<8) | 'B';
  Cs2Area->reg.CR3 = ('L'<<8) | 'O';
  Cs2Area->reg.CR4 = ('C'<<8) | 'K';
  Cs2Area->reg.HIRQ = 0xFFFF;
  Cs2Area->reg.HIRQMASK = 0xFFFF;

  Cs2Area->playFAD = 0xFFFFFFFF;
  Cs2Area->playendFAD = 0xFFFFFFFF;
  Cs2Area->playtype = 0;
  Cs2Area->maxrepeat = 0;

  // set authentication variables to 0(not authenticated)
  Cs2Area->satauth = 0;
  Cs2Area->mpgauth = 0;

  // clear filter conditions
  for (i = 0; i < MAX_SELECTORS; i++)
  {
     Cs2Area->filter[i].FAD = 0;
     Cs2Area->filter[i].range = 0xFFFFFFFF;
     Cs2Area->filter[i].mode = 0;
     Cs2Area->filter[i].chan = 0;
     Cs2Area->filter[i].smmask = 0;
     Cs2Area->filter[i].cimask = 0;
     Cs2Area->filter[i].fid = 0;
     Cs2Area->filter[i].smval = 0;
     Cs2Area->filter[i].cival = 0;
     Cs2Area->filter[i].condtrue = 0;
     Cs2Area->filter[i].condfalse = 0xFF;
  }

  // clear partitions
  for (i = 0; i < MAX_SELECTORS; i++)
  {
     Cs2Area->partition[i].size = -1;
     Cs2Area->partition[i].numblocks = 0;

     for (i2 = 0; i2 < MAX_BLOCKS; i2++)
     {
        Cs2Area->partition[i].block[i2] = NULL;
        Cs2Area->partition[i].blocknum[i2] = 0xFF;
     }
  }

  // clear blocks
  for (i = 0; i < MAX_BLOCKS; i++)
  {
     Cs2Area->block[i].size = -1;
     memset(Cs2Area->block[i].data, 0, 2352);
  }

  Cs2Area->blockfreespace = 200;

  // initialize TOC
  memset(Cs2Area->TOC, 0xFF, sizeof(Cs2Area->TOC));

  // clear filesystem stuff
  Cs2Area->curdirsect = 0;
  Cs2Area->curdirsize = 0;
  Cs2Area->curdirfidoffset = 0;
  memset(&Cs2Area->fileinfo, 0, sizeof(Cs2Area->fileinfo));
  Cs2Area->numfiles = 0;

  Cs2Area->lastbuffer = 0xFF;

  Cs2Area->_command = 0;
  cs2_periodic_pending = 0;
  Cs2Area->_statuscycles = 0;
  Cs2Area->_statustiming = 1000000;
  Cs2Area->_periodiccycles = 0;
  Cs2Area->_commandtiming = 0;
  Cs2SetTiming(0);

  // MPEG specific stuff
  Cs2Area->mpegcon[0].audcon = Cs2Area->mpegcon[0].vidcon = 0x00;
  Cs2Area->mpegcon[0].audlay = Cs2Area->mpegcon[0].vidlay = 0x00;
  Cs2Area->mpegcon[0].audbufnum = Cs2Area->mpegcon[0].vidbufnum = 0xFF;
  Cs2Area->mpegcon[1].audcon = Cs2Area->mpegcon[1].vidcon = 0x00;
  Cs2Area->mpegcon[1].audlay = Cs2Area->mpegcon[1].vidlay = 0x00;
  Cs2Area->mpegcon[1].audbufnum = Cs2Area->mpegcon[1].vidbufnum = 0xFF;

  // should verify the following
  Cs2Area->mpegstm[0].audstm = Cs2Area->mpegstm[0].vidstm = 0x00; 
  Cs2Area->mpegstm[0].audstmid = Cs2Area->mpegstm[0].vidstmid = 0x00; 
  Cs2Area->mpegstm[0].audchannum = Cs2Area->mpegstm[0].vidchannum = 0x00; 
  Cs2Area->mpegstm[1].audstm = Cs2Area->mpegstm[1].vidstm = 0x00;
  Cs2Area->mpegstm[1].audstmid = Cs2Area->mpegstm[1].vidstmid = 0x00; 
  Cs2Area->mpegstm[1].audchannum = Cs2Area->mpegstm[1].vidchannum = 0x00;
}


void Cs2ForceOpenTray() {
   if (Cs2Area && Cs2Area->cdi)
   {
      Cs2Area->cdi->SetStatus(CDCORE_OPEN);
      Cs2Reset();
   }
};

int Cs2ForceCloseTray( int coreid, const char * cdpath ) {
   int ret = 0;
   if (Cs2Area == NULL) return -1;
   if ((ret = Cs2ChangeCDCore(coreid, cdpath)) != 0)
      return ret;

   Cs2Reset();

   if (yabsys.emulatebios)
   {
      if (YabauseQuickLoadGame() != 0)
      {
         YabSetError(YAB_ERR_CANNOTINIT, _("Game"));
         return -2;
      }
   }
   Cs2Area->cdi->ReadTOC(Cs2Area->TOC);
   return 0;
};

//////////////////////////////////////////////////////////////////////////////

/*!
 * CS2 devices execution cycle. 
 * @param[in]  timing Cycles to execute in usec
 */
/* periodic reports left in a data play's seek (Cs2StartSeek) */
u32 cs2_seek_ticks;

#ifdef YAB_PROFILE
void Cs2ExecBody(u32 timing);
void Cs2Exec(u32 timing) { YAB_PROF_BEGIN(PROF_CS2); Cs2ExecBody(timing); YAB_PROF_END(PROF_CS2); }
#define Cs2Exec Cs2ExecBody
#endif
void Cs2Exec(u32 timing) {
#ifdef YAB_PROFILE
#undef Cs2Exec
#endif
   Cs2Area->_statuscycles += timing * 3;
   Cs2Area->_periodiccycles += timing * 3;

   if (Cs2Area->_commandtiming > 0)
   {
      if (Cs2Area->_commandtiming < timing)
      {
         Cs2Execute();
         Cs2Area->_commandtiming = 0;
      }
      else
         Cs2Area->_commandtiming -= timing;
   }

   if (Cs2Area->_statuscycles >= Cs2Area->_statustiming)
   {
      Cs2Area->_statuscycles -= Cs2Area->_statustiming;
      switch(Cs2Area->cdi->GetStatus())
      {
         case 0:
         case 1:
            if ((Cs2Area->status & 0xF) == CDB_STAT_NODISC ||
                (Cs2Area->status & 0xF) == CDB_STAT_OPEN)
            {
               Cs2Area->status = CDB_STAT_PAUSE;
               Cs2Area->isdiskchanged = 1;
            }
            break;
         case 2:
            // may need to change this
            if ((Cs2Area->status & 0xF) != CDB_STAT_NODISC)
               Cs2Area->status = CDB_STAT_NODISC;
            break;
         case 3:
            // may need to change this
            if ((Cs2Area->status & 0xF) != CDB_STAT_OPEN)
               Cs2Area->status = CDB_STAT_OPEN;
            break;
         default: break;
      }
   }

   if (Cs2Area->_periodiccycles >= Cs2Area->_periodictiming)
   {
      Cs2Area->_periodiccycles -= Cs2Area->_periodictiming; 

      /* a seek's last report: the drive is on the track and reads its first
         sector in the same period, as Mednafen's reports PLAY with it */
      if ((Cs2Area->status & 0xF) == CDB_STAT_SEEK && cs2_seek_ticks <= 1)
      {
         cs2_seek_ticks = 0;
         Cs2Area->status = CDB_STAT_PLAY;
      }

      // Get Drive's current status and compare with old status
      switch (Cs2Area->status & 0xF) {
         case CDB_STAT_PAUSE:
         {
//            if (FAD >= playFAD && FAD < playendFAD)
//               status = CDB_STAT_PLAY;
//            else
               break;
         }
         case CDB_STAT_PLAY:
         {
            partition_struct * playpartition;
            int ret = Cs2ReadFilteredSector(Cs2Area->FAD, &playpartition);

            switch (ret)
            {
               case 0:
                  // Sector Read OK
                  Cs2Area->FAD++;
                  Cs2Area->cdi->ReadAheadFAD(Cs2Area->FAD);

                  if (playpartition != NULL)
                  {
                     // We can use this sector
                     CDLOG("partition number = %d blocks = %d blockfreespace = %d fad = %x playpartition->size = %x isbufferfull = %x\n", (playpartition - Cs2Area->partition), playpartition->numblocks, Cs2Area->blockfreespace, Cs2Area->FAD, playpartition->size, Cs2Area->isbufferfull);

                     Cs2Area->reg.HIRQ |= CDB_HIRQ_CSCT;
                     Cs2Area->isonesectorstored = 1;

                     if (Cs2Area->FAD >= Cs2Area->playendFAD) {
                        // Make sure we don't have to do a repeat
                        if (Cs2Area->repcnt >= Cs2Area->maxrepeat) {
                           // we're done
                           Cs2Area->status = CDB_STAT_PAUSE;
                           Cs2SetTiming(0);
                           Cs2Area->reg.HIRQ |= CDB_HIRQ_PEND;

                           if (Cs2Area->playtype == CDB_PLAYTYPE_FILE)
                              Cs2Area->reg.HIRQ |= CDB_HIRQ_EFLS;

                           CDLOG("PLAY HAS ENDED\n");
                        }
                        else {

                           Cs2Area->FAD = Cs2Area->playFAD;
                           if (Cs2Area->repcnt < 0xE)
                              Cs2Area->repcnt++;
                           Cs2Area->track = Cs2FADToTrack(Cs2Area->FAD);

                           CDLOG("PLAY HAS REPEATED\n");
                        }
                     }
                     if (Cs2Area->isbufferfull) {
                        CDLOG("BUFFER IS FULL\n");
//                        status = CDB_STAT_PAUSE;
                     }
                  }
                  else
                  {
                     CDLOG("Sector filtered out\n");
                     if (Cs2Area->FAD >= Cs2Area->playendFAD) {
                        // Make sure we don't have to do a repeat
                        if (Cs2Area->repcnt >= Cs2Area->maxrepeat) {
                           // we're done
                           Cs2Area->status = CDB_STAT_PAUSE;
                           Cs2SetTiming(0);
                           Cs2Area->reg.HIRQ |= CDB_HIRQ_PEND;

                           if (Cs2Area->playtype == CDB_PLAYTYPE_FILE)
                              Cs2Area->reg.HIRQ |= CDB_HIRQ_EFLS;
 
                           CDLOG("PLAY HAS ENDED\n");
                        }
                        else {
                           Cs2Area->FAD = Cs2Area->playFAD;
                           if (Cs2Area->repcnt < 0xE)
                              Cs2Area->repcnt++;
                           Cs2Area->track = Cs2FADToTrack(Cs2Area->FAD);

                           CDLOG("PLAY HAS REPEATED\n");
                        }
                     }
                  }
                  break;
               case -1:
                  // Things weren't setup correctly
                  break;
               case -2:
                  // Do a read retry
                  break;
            }

            break;
         }
         case CDB_STAT_SEEK:
            /* Cs2StartSeek: then the play's reads start */
            if (cs2_seek_ticks == 0 || --cs2_seek_ticks == 0)
               Cs2Area->status = CDB_STAT_PLAY;
            break;
         case CDB_STAT_SCAN:
            break;
         case CDB_STAT_RETRY:
            break;
         default: break;
      }

      if (Cs2Area->_command)
      {
         cs2_periodic_pending = 1;
         return;
      }
      cs2_periodic_pending = 0;
      Cs2PeriodicReport();
   }

   if(Cs2Area->carttype == CART_NETLINK)
      NetlinkExec(timing);
   else if (Cs2Area->carttype == CART_JAPMODEM)
      JapModemExec(timing);
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Returns the number of (emulated) microseconds before the next sector will have been completely read in
 * \return microseconds
 */
int Cs2GetTimeToNextSector(void) {
   if ((Cs2Area->status & 0xF) != CDB_STAT_PLAY) {
      return 0;
   } else {
      // Round up, since the caller wants to know when it'll be safe to check
      int time = (Cs2Area->_periodictiming - Cs2Area->_periodiccycles + 2) / 3;
      return time<0 ? 0 : time;
   }
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Sets the timing for periodic response(when the cd block regularly sends cd status data)
 * @param[in]  playing Whether CD is playing
 */
void Cs2SetTiming(int playing) {
  if (playing) {
     if (Cs2Area->isaudio || Cs2Area->speed1x == 1)
        Cs2Area->_periodictiming = 40000;  // 13333.333... * 3
     else
        Cs2Area->_periodictiming = 20000;  // 6666.666... * 3
  }
  else {
     Cs2Area->_periodictiming = 50000;  // 16666.666... * 3
  }
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Sets CD Block command execution timing
 * @param[in]  cmd CD Block command
 */
void Cs2SetCommandTiming(u8 cmd) {
   switch(cmd) {
      default:
               Cs2Area->_commandtiming = 1;
               break;
   }
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Execute CD Block command
 */
void Cs2Execute(void) {
  u16 instruction = Cs2Area->reg.CR1 >> 8;

  {
    /* YAB_CDLOG=1: each command and the frame it came in (VBlank-OUTs), in Mednafen's MDFN_CDLOG
       format, for the two logs to be compared line for line */
    if (Cs2CdLog())
    {
      extern u32 vdp2_frame_number;
      if (getenv("YAB_CDLOG")[1] == 'l')   /* YAB_CDLOG=1l: with the line */
         fprintf(stderr, "line %d ", yabsys.LineCount);
      fprintf(stderr, "cd %u %04x %04x %04x %04x\n", vdp2_frame_number, Cs2Area->reg.CR1,
              Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
    }
  }

  Cs2Area->reg.HIRQ &= ~CDB_HIRQ_CMOK;

  switch (instruction) {
    case 0x00:
      CDLOG("cs2\t: Command: getStatus\n");
      Cs2GetStatus();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x01:
      CDLOG("cs2\t: Command: getHardwareInfo\n");
      Cs2GetHardwareInfo();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x02:
      CDLOG("cs2\t: Command: getToc\n");
      Cs2GetToc();
      break;
    case 0x03:
      CDLOG("cs2\t: Command: getSessionInfo\n");
      Cs2GetSessionInfo();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x04:
      CDLOG("cs2\t: Command: initializeCDSystem %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2InitializeCDSystem();
      break;
    case 0x05:
       CDLOG("cs2\t: Command: Open Tray %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
       Cs2OpenTray();
       break;
    case 0x06:
      CDLOG("cs2\t: Command: endDataTransfer %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2EndDataTransfer();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x10:
      CDLOG("cs2\t: Command: playDisc %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2PlayDisc();
      break;
    case 0x11:
      CDLOG("cs2\t: Command: seekDisc %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2SeekDisc();
      break;
    case 0x12:
      CDLOG("cs2\t: Command: Scan Disc %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2ScanDisc();
      break;
    case 0x20:
      CDLOG("cs2\t: Command: getSubcodeQRW %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetSubcodeQRW();
      break;
    case 0x30:
      CDLOG("cs2\t: Command: setCDDeviceConnection %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2SetCDDeviceConnection();
      break;
    case 0x31:
      CDLOG("cs2\t: Command: Get CD Device Connection\n");
      Cs2SetCDDeviceConnection();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x32:
      CDLOG("cs2\t: Command: getLastBufferDestination %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetLastBufferDestination();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x40:
      CDLOG("cs2\t: Command: setFilterRange %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2SetFilterRange();
      break;
    case 0x41:
      CDLOG("cs2\t: Command: Get Filter Range\n");
      Cs2GetFilterRange();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x42:
      CDLOG("cs2\t: Command: setFilterSubheaderConditions %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2SetFilterSubheaderConditions();
      break;
    case 0x43:
      CDLOG("cs2\t: Command: getFilterSubheaderConditions\n");
      Cs2GetFilterSubheaderConditions();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x44:
      CDLOG("cs2\t: Command: setFilterMode %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2SetFilterMode();
      break;
    case 0x45:
      CDLOG("cs2\t: Command: getFilterMode\n");
      Cs2GetFilterMode();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x46:
      CDLOG("cs2\t: Command: setFilterConnection %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2SetFilterConnection();
      break;
    case 0x47:
       CDLOG("cs2\t: Command: getFilterConnection %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
       Cs2GetFilterConnection();
       CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
       break;
    case 0x48:
      CDLOG("cs2\t: Command: resetSelector %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2ResetSelector();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x50:
      CDLOG("cs2\t: Command: getBufferSize\n");
      Cs2GetBufferSize();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x51:
//      CDLOG("cs2\t: Command: getSectorNumber %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetSectorNumber();
//      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x52:
      CDLOG("cs2\t: Command: calculateActualSize %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2CalculateActualSize();
      break;
    case 0x53:
      CDLOG("cs2\t: Command: getActualSize\n");
      Cs2GetActualSize();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x54:
      CDLOG("cs2\t: Command: getSectorInfo %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetSectorInfo();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x55:
      CDLOG("cs2\t: Command: Exec FAD Search %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2ExecFadSearch();
      break;
    case 0x56:
      CDLOG("cs2\t: Command: Get FAD Search Results %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetFadSearchResults();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x60:
      CDLOG("cs2\t: Command: setSectorLength %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2SetSectorLength();
      break;
    case 0x61:
      CDLOG("cs2\t: Command: getSectorData %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetSectorData();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x62:
      CDLOG("cs2\t: Command: deleteSectorData %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2DeleteSectorData();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x63:
      CDLOG("cs2\t: Command: getThenDeleteSectorData %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetThenDeleteSectorData();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x64:
      CDLOG("cs2\t: Command: putSectorData %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2PutSectorData();
      break;
    case 0x65:
      CDLOG("cs2\t: Command: copySectorData %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2CopySectorData();
      break;
    case 0x66:
      CDLOG("cs2\t: Command: moveSectorData %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2MoveSectorData();
      break;
    case 0x67:
      CDLOG("cs2\t: Command: getCopyError\n");
      Cs2GetCopyError();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x70:
      CDLOG("cs2\t: Command: changeDirectory %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2ChangeDirectory();
      break;
    case 0x71:
      CDLOG("cs2\t: Command: readDirectory %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2ReadDirectory();
      break;
    case 0x72:
      CDLOG("cs2\t: Command: getFileSystemScope\n");
      Cs2GetFileSystemScope();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x73:
      CDLOG("cs2\t: Command: getFileInfo %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetFileInfo();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x74:
      CDLOG("cs2\t: Command: readFile %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2ReadFile();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x75:
      CDLOG("cs2\t: Command: abortFile\n");
      Cs2AbortFile();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x90:
      CDLOG("cs2\t: Command: mpegGetStatus\n");
      Cs2MpegGetStatus();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x91:
      CDLOG("cs2\t: Command: mpegGetInterrupt\n");
      Cs2MpegGetInterrupt();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x92:
      CDLOG("cs2\t: Command: mpegSetInterruptMask %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2);
      Cs2MpegSetInterruptMask();
      break;
    case 0x93: 
      CDLOG("cs2\t: Command: mpegInit %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2);
      Cs2MpegInit();
      break;
    case 0x94:
      CDLOG("cs2\t: Command: mpegSetMode %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3);
      Cs2MpegSetMode();
      break;
    case 0x95:
      CDLOG("cs2\t: Command: mpegPlay %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR4);
      Cs2MpegPlay();
      break;
    case 0x96:
      CDLOG("cs2\t: Command: mpegSetDecodingMethod %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR4);
      Cs2MpegSetDecodingMethod();
      break;
    case 0x9A:
      CDLOG("cs2\t: Command: mpegSetConnection %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2MpegSetConnection();
      break;
    case 0x9B:
      CDLOG("cs2\t: Command: mpegGetConnection\n");
      Cs2MpegGetConnection();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0x9D:
      CDLOG("cs2\t: Command: mpegSetStream %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2MpegSetStream();
      break;
    case 0x9E:
      CDLOG("cs2\t: Command: mpegGetStream\n");
      Cs2MpegGetStream();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0xA0:
      CDLOG("cs2\t: Command: mpegDisplay %04x %04x %04x \n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2);
      Cs2MpegDisplay();
      break;
    case 0xA1:
      CDLOG("cs2\t: Command: mpegSetWindow %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2MpegSetWindow();
      break;
    case 0xA2:
      CDLOG("cs2\t: Command: mpegSetBorderColor %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2);
      Cs2MpegSetBorderColor();
      break;
    case 0xA3:
      CDLOG("cs2\t: Command: mpegSetFade %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2);
      Cs2MpegSetFade();
      break;
    case 0xA4:
      CDLOG("cs2\t: Command: mpegSetVideoEffects %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2MpegSetVideoEffects();
      break;
    case 0xAF:
      CDLOG("cs2\t: Command: mpegSetLSI %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2MpegSetLSI();
      break;
    case 0xE0:
      CDLOG("cs2\t: Command: authenticateDevice %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2AuthenticateDevice();
      break;
    case 0xE1:
      CDLOG("cs2\t: Command: isDeviceAuthenticated %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2IsDeviceAuthenticated();
      CDLOG("cs2\t: ret: %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      break;
    case 0xE2:
      CDLOG("cs2\t: Command: getMPEGRom %04x %04x %04x %04x %04x\n", Cs2Area->reg.HIRQ, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3, Cs2Area->reg.CR4);
      Cs2GetMPEGRom();
      break;
    default:
      CDLOG("cs2\t: Command %02x not implemented\n", instruction);
      break;
  }
  if (Cs2CdLog() && instruction != 0x00)
     fprintf(stderr, "ret %04x %04x %04x %04x\n", Cs2Area->reg.CR1, Cs2Area->reg.CR2,
             Cs2Area->reg.CR3, Cs2Area->reg.CR4);
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Get_CD_Status.280x00.29">Get CD Status</a>
 */
void Cs2GetStatus(void) {
  doCDReport(Cs2Area->status);
  Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Get_Hardware_Info.280x01.29">Get Hardware Info</a>
 */
void Cs2GetHardwareInfo(void) {
  if ((Cs2Area->status & 0xF) != CDB_STAT_OPEN && (Cs2Area->status & 0xF) != CDB_STAT_NODISC)
     Cs2Area->isdiskchanged = 0;

  Cs2Area->reg.CR1 = Cs2Area->status << 8;
  // hardware flags/CD Version
  Cs2Area->reg.CR2 = 0x0201; // mpeg card exists
  // mpeg version, it actually is required(at least by the bios)

  if (Cs2Area->mpgauth)
     Cs2Area->reg.CR3 = 0x1;
  else
     Cs2Area->reg.CR3 = 0;

  // drive info/revision
  Cs2Area->reg.CR4 = 0x0400;
  Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Get_TOC.280x02.29">Get TOC</a>
 */
void Cs2GetToc(void) {
  Cs2Area->cdi->ReadTOC(Cs2Area->TOC);

  Cs2Area->transfercount = 0;
  Cs2Area->infotranstype = 0;

  Cs2Area->reg.CR1 = Cs2Area->status << 8;
  Cs2Area->reg.CR2 = 0xCC;
  Cs2Area->reg.CR3 = 0x0;
  Cs2Area->reg.CR4 = 0x0; 
  Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK | CDB_HIRQ_DRDY;
  Cs2Area->status = CDB_STAT_PAUSE;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Get_Session_Info.280x03.29">Get Session Info</a>
 */
void Cs2GetSessionInfo(void) {

  switch (Cs2Area->reg.CR1 & 0xFF) {
    case 0:
            Cs2Area->reg.CR3 = (u16)(0x0100 | ((Cs2Area->TOC[101] & 0xFF0000) >> 16));
            Cs2Area->reg.CR4 = (u16)Cs2Area->TOC[101];
            break;
    case 1:
            Cs2Area->reg.CR3 = 0x0100; // return Session number(high byte)/and first byte of Session lba
            Cs2Area->reg.CR4 = 0; // lower word of Session lba
            break;
    default:
            Cs2Area->reg.CR3 = 0xFFFF;
            Cs2Area->reg.CR4 = 0xFFFF;
            break;
  }

  Cs2Area->status = CDB_STAT_PAUSE;
  Cs2Area->reg.CR1 = Cs2Area->status << 8;
  Cs2Area->reg.CR2 = 0;

  Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Initialize_CD_System.280x04.29">Initialize CD System</a>
 * \bug Not fully reseting CD Block. Need to verify what all is reset with LLE code
 */
// Initialize CD System with bit 0 set resets the CD block's software, as
// Mednafen's SWReset does: filters back to their own partition with no
// conditions, every partition and block emptied, the drive disconnected from
// the filters, 2048-byte sectors. X-Men vs. Street Fighter resets the CD block
// after its clock change and reads the volume descriptor: with its stream
// filter left in place the sector was dropped and the game went back to the
// BIOS.
static void Cs2SoftwareReset(void) {
  u32 i, i2;

  for (i = 0; i < MAX_SELECTORS; i++)
  {
     Cs2Area->filter[i].condtrue = (u8)i;
     Cs2Area->filter[i].condfalse = 0xFF;
     Cs2Area->filter[i].FAD = 0;
     Cs2Area->filter[i].range = 0xFFFFFFFF;
     Cs2Area->filter[i].mode = 0;
     Cs2Area->filter[i].chan = 0;
     Cs2Area->filter[i].smmask = 0;
     Cs2Area->filter[i].cimask = 0;
     Cs2Area->filter[i].fid = 0;
     Cs2Area->filter[i].smval = 0;
     Cs2Area->filter[i].cival = 0;

     Cs2Area->partition[i].size = -1;
     Cs2Area->partition[i].numblocks = 0;
     for (i2 = 0; i2 < MAX_BLOCKS; i2++)
     {
        Cs2Area->partition[i].block[i2] = NULL;
        Cs2Area->partition[i].blocknum[i2] = 0xFF;
     }
  }

  for (i = 0; i < MAX_BLOCKS; i++)
     Cs2Area->block[i].size = -1;

  Cs2Area->blockfreespace = MAX_BLOCKS;
  Cs2Area->isbufferfull = 0;
  Cs2Area->isonesectorstored = 0;
  Cs2Area->datatranstype = CDB_DATATRANSTYPE_INVALID;
  Cs2Area->outconcddev = NULL;
  Cs2Area->outconcddevnum = 0xFF;
  Cs2Area->getsectsize = Cs2Area->putsectsize = 2048;
}

void Cs2InitializeCDSystem(void) {
  u16 val = 0;
  u8 initflag = Cs2Area->reg.CR1 & 0xFF;

  if ((Cs2Area->status & 0xF) != CDB_STAT_OPEN && (Cs2Area->status & 0xF) != CDB_STAT_NODISC)
  {
     Cs2Area->status = CDB_STAT_PAUSE;
     Cs2Area->FAD = 150;
  }

  if (initflag & 0x1)
     Cs2SoftwareReset();

  if (initflag & 0x2)
  {
     // Decode RW subcode
  }

  if (initflag & 0x4)
  {
     // Don't confirm Mode 2 subheader
  }

  if (initflag & 0x8)
  {
     // Retry reading Form 2 sectors
  }

  if (initflag & 0x10)
     Cs2Area->speed1x = 1;
  else
     Cs2Area->speed1x = 0;

  val = Cs2Area->reg.HIRQ & 0xFFE5;
  Cs2Area->isbufferfull = 0;

  if (Cs2Area->isdiskchanged)
     val |= CDB_HIRQ_DCHG;
  else
     val &= ~CDB_HIRQ_DCHG;

  doCDReport(Cs2Area->status);
  Cs2Area->reg.HIRQ = val | CDB_HIRQ_CMOK | CDB_HIRQ_ESEL;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#Open_Tray.280x05.29">Open Tray</a>
 */
void Cs2OpenTray(void)
{
   u16 val = 0;

   Cs2Area->status = CDB_STAT_OPEN;
   doCDReport(Cs2Area->status);
   Cs2Area->reg.HIRQ = val | CDB_HIRQ_CMOK | CDB_HIRQ_DCHG;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * CD Block command <a href="http://wiki.yabause.org/index.php5?title=CDCommands#End_Data_Transfer.280x06.29">End Data Transfer</a>
 */
void Cs2EndDataTransfer(void) {
  s32 i;
  if (Cs2Area->cdwnum)
  {
     Cs2Area->reg.CR1 = (u16)((Cs2Area->status << 8) | ((Cs2Area->cdwnum >> 17) & 0xFF));
     Cs2Area->reg.CR2 = (u16)(Cs2Area->cdwnum >> 1);
     Cs2Area->reg.CR3 = 0;
     Cs2Area->reg.CR4 = 0;
  }
  else
  {
     Cs2Area->reg.CR1 = (Cs2Area->status << 8) | 0xFF; // FIXME
     Cs2Area->reg.CR2 = 0xFFFF;
     Cs2Area->reg.CR3 = 0;
     Cs2Area->reg.CR4 = 0;
  }

  // stop any transfers that may be going(this is still probably wrong), and
  // set/clear the appropriate flags

  switch (Cs2Area->datatranstype)
  {
     case 0:
        // Get Sector Data
        Cs2Area->reg.HIRQ |= CDB_HIRQ_EHST;
        break;
     case 2:
     {
        // Get Then Delete Sector

        // Make sure we actually have to free something
        if (Cs2Area->datatranspartition->size <= 0) break;

        Cs2Area->datatranstype = CDB_DATATRANSTYPE_INVALID;

        // free blocks
        for (i = Cs2Area->datatranssectpos; i < (Cs2Area->datatranssectpos + Cs2Area->datasectstotrans); i++)
        {
           Cs2FreeBlock(Cs2Area->datatranspartition->block[i]);
           Cs2Area->datatranspartition->block[i] = NULL;
           Cs2Area->datatranspartition->blocknum[i] = 0xFF;
        }

        // sort remaining blocks
        Cs2SortBlocks(Cs2Area->datatranspartition);

        Cs2Area->datatranspartition->size -= Cs2Area->cdwnum;
        Cs2Area->datatranspartition->numblocks -= Cs2Area->datasectstotrans;

        if (Cs2Area->blockfreespace == 200) Cs2Area->isonesectorstored = 0;

        Cs2Area->reg.HIRQ |= CDB_HIRQ_EHST;
        break;
     }
     default: break;
  }

  Cs2Area->cdwnum = 0;

  Cs2Area->reg.HIRQ |= CDB_HIRQ_CMOK;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Get IP from CD(First 16 sectors)
 * @param[in]  autoregion Whether to auto-detect region
 * \return auto-detected region or 0 if not detected
 */
u8 Cs2GetIP(int autoregion) {
   partition_struct * gripartition;
   u8 ret = 0;

   Cs2Area->outconcddev = Cs2Area->filter + 0;
   Cs2Area->outconcddevnum = 0;

   // read in lba 0/FAD 150
   if ((gripartition = Cs2ReadUnFilteredSector(150)) != NULL)
   {
      char *buf=(char*)gripartition->block[gripartition->numblocks - 1]->data;

      // Make sure we're dealing with a saturn game
      if (memcmp(buf, "SEGA SEGASATURN", 15) == 0)
      {
         memcpy(cdip->system, buf, 16);
         cdip->system[16]='\0';
         memcpy(cdip->company, buf+0x10, 16);
         cdip->company[16]='\0';
         sscanf(buf+0x20, "%s", cdip->itemnum);
         memcpy(cdip->version, buf+0x2A, 6);
         cdip->version[6]='\0';
         sprintf(cdip->date, "%c%c/%c%c/%c%c%c%c", buf[0x34], buf[0x35], buf[0x36], buf[0x37], buf[0x30], buf[0x31], buf[0x32], buf[0x33]);
         sscanf(buf+0x38, "%s", cdip->cdinfo);
         sscanf(buf+0x40, "%s", cdip->region);
         sscanf(buf+0x50, "%s", cdip->peripheral);
         memcpy(cdip->gamename, buf+0x60, 112);
         cdip->gamename[112]='\0';
#ifdef WORDS_BIGENDIAN
         memcpy(&cdip->ipsize, buf+0xE0, sizeof(u32));
         memcpy(&cdip->msh2stack, buf+0xE8, sizeof(u32));
         memcpy(&cdip->ssh2stack, buf+0xEC, sizeof(u32));
         memcpy(&cdip->firstprogaddr, buf+0xF0, sizeof(u32));
         memcpy(&cdip->firstprogsize, buf+0xF4, sizeof(u32));
#else
         cdip->ipsize = (buf[0xE0] << 24) | (buf[0xE1] << 16) |
                        (buf[0xE2] << 8) | buf[0xE3];
         cdip->msh2stack = (buf[0xE8] << 24) | (buf[0xE9] << 16) |
                           (buf[0xEA] << 8) | buf[0xEB];
         cdip->ssh2stack = (buf[0xEC] << 24) | (buf[0xED] << 16) |
                           (buf[0xEE] << 8) | buf[0xEF];
         cdip->firstprogaddr = (buf[0xF0] << 24) | (buf[0xF1] << 16) |
                               (buf[0xF2] << 8) | buf[0xF3];
         cdip->firstprogsize = (buf[0xF4] << 24) | (buf[0xF5] << 16) |
                               (buf[0xF6] << 8) | buf[0xF7];

         if (cdip->msh2stack == 0 )
         {
            cdip->msh2stack = 0x6002000;
         }

         // for Panzer Dragoon Zwei. This operation is not written in the document. 
         if (cdip->msh2stack & 0x80000000)
         {
            cdip->msh2stack = 0x06000000 + (cdip->msh2stack & 0x0000FFFF );
         }

         if (cdip->ssh2stack == 0 )
         {
            cdip->ssh2stack = 0x6001000;
         }

         if (cdip->ssh2stack & 0x80000000)
         {
            cdip->ssh2stack = 0x06000000 + (cdip->ssh2stack & 0x0000FFFF);
         }
#endif

         if (autoregion)
         {
            // The first region listed, unless it is a minor one (Asia,
            // Brazil, Korea, Latin America) and Japan, the USA or Europe
            // is listed after it: a Japanese or US BIOS rejects "TUK" as
            // Asia NTSC (Die Hard Trilogy, USA)
            char pick = cdip->region[0];
            const char *major = strpbrk(cdip->region, "JUE");
            if (major && strchr("TBKAL", pick))
               pick = *major;
            switch (pick)
            {
               case 'J':
                         ret = 1;
                         break;
               case 'T':
                         ret = 2;
                         break;
               case 'U':
                         ret = 4;
                         break;
               case 'B':
                         ret = 5;
                         break;
               case 'K':
                         ret = 6;
                         break;
               case 'A':
                         ret = 0xA;
                         break;
               case 'E':
                         ret = 0xC;
                         break;
               case 'L':
                         ret = 0xD;
                         break;
               default: break;
            }
         }
      }

      // Free Block
      gripartition->size -= gripartition->block[gripartition->numblocks - 1]->size;
      Cs2FreeBlock(gripartition->block[gripartition->numblocks - 1]);
      gripartition->blocknum[gripartition->numblocks - 1] = 0xFF;

      // Sort remaining blocks
      Cs2SortBlocks(gripartition);
      gripartition->numblocks -= 1;
   }

   return ret;
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Get Region ID
 * \return auto-detected region or 0 if not detected
 */
u8 Cs2GetRegionID(void)
{
   return Cs2GetIP(1);
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Save CS2 region cpu and memory state
 * @param[in]  fp File pointer to write to
 * \return size of data written
 */
int Cs2SaveState(void ** stream) {
   int offset, i;
   IOCheck_struct check = { 0, 0 };

   // This is mostly kludge, but it will have to do until I have time to rewrite it all

   // version 3: partition blocknum[] is kept in step with block[]
   offset = MemStateWriteHeader(stream, "CS2 ", 3);

   // Write cart type
   MemStateWrite((void *) &Cs2Area->carttype, 4, 1, stream);

   // Write cd block registers
   MemStateWrite((void *) &Cs2Area->reg, sizeof(blockregs_struct), 1, stream);

   // Write current Status variables(needs a rewrite)
   MemStateWrite((void *) &Cs2Area->FAD, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->status, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->options, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->repcnt, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->ctrladdr, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->track, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->index, 1, 1, stream);

   // Write other cd block internal variables
   MemStateWrite((void *) &Cs2Area->satauth, 2, 1, stream);
   MemStateWrite((void *) &Cs2Area->mpgauth, 2, 1, stream);
   MemStateWrite((void *) &Cs2Area->transfercount, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->cdwnum, 4, 1, stream);
   MemStateWrite((void *) Cs2Area->TOC, 4, 102, stream);
   MemStateWrite((void *) &Cs2Area->playFAD, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->playendFAD, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->getsectsize, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->putsectsize, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->calcsize, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->infotranstype, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->datatranstype, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->isonesectorstored, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->isdiskchanged, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->isbufferfull, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->speed1x, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->isaudio, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->transfileinfo, 1, 12, stream);
   MemStateWrite((void *) &Cs2Area->lastbuffer, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->_command, 1, 1, stream);
   {
      u32 temp = (Cs2Area->_periodictiming + 3) / 3;
      MemStateWrite((void *) &temp, 4, 1, stream);
   }
   MemStateWrite((void *) &Cs2Area->_commandtiming, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->outconcddevnum, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->outconmpegfbnum, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->outconmpegbufnum, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->outconmpegromnum, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->outconhostnum, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->datatranspartitionnum, 1, 1, stream);
   MemStateWrite((void *) &Cs2Area->datatransoffset, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->datanumsecttrans, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->datatranssectpos, 2, 1, stream);
   MemStateWrite((void *) &Cs2Area->datasectstotrans, 2, 1, stream);
   MemStateWrite((void *) &Cs2Area->blockfreespace, 4, 1, stream);
   MemStateWrite((void *) &Cs2Area->curdirsect, 4, 1, stream);

   // Write CD buffer
   MemStateWrite((void *)Cs2Area->block, sizeof(block_struct), MAX_BLOCKS, stream);

   // Write partition data
   for (i = 0; i < MAX_SELECTORS; i++)
   {
      MemStateWrite((void *)&Cs2Area->partition[i].size, 4, 1, stream);
      MemStateWrite((void *)Cs2Area->partition[i].blocknum, 1, MAX_BLOCKS, stream);
      MemStateWrite((void *)&Cs2Area->partition[i].numblocks, 1, 1, stream);
   }

   // Write filter data
   MemStateWrite((void *)Cs2Area->filter, sizeof(filter_struct), MAX_SELECTORS, stream);

   // Write File Info Table
   MemStateWrite((void *)Cs2Area->fileinfo, sizeof(dirrec_struct), MAX_FILES, stream);

   // Write MPEG card registers here

   // Write current MPEG card status variables
   MemStateWrite((void *)&Cs2Area->actionstatus, 1, 1, stream);
   MemStateWrite((void *)&Cs2Area->pictureinfo, 1, 1, stream);
   MemStateWrite((void *)&Cs2Area->mpegaudiostatus, 1, 1, stream);
   MemStateWrite((void *)&Cs2Area->mpegvideostatus, 2, 1, stream);
   MemStateWrite((void *)&Cs2Area->vcounter, 2, 1, stream);

   // Write other MPEG card internal variables
   MemStateWrite((void *)&Cs2Area->mpegintmask, 4, 1, stream);
   MemStateWrite((void *)Cs2Area->mpegcon, sizeof(mpegcon_struct), 2, stream);
   MemStateWrite((void *)Cs2Area->mpegstm, sizeof(mpegstm_struct), 2, stream);

   return MemStateFinishHeader(stream, offset);
}

//////////////////////////////////////////////////////////////////////////////

/*!
 * Load CS2 region cpu and memory state
 * @param[in]  fp File pointer to read from
 * \return size of data read
 */
/* States before version 3 saved partition blocknum[] as it was before any
 * delete compacted block[] (Cs2SortBlocks() didn't move it), so the
 * restored partitions pointed at the wrong blocks or at none: loading a
 * state saved mid-FMV with sectors buffered (Magic Knight Rayearth) gave a
 * buffer whose size read as 0, and the game waited forever. The order of
 * the blocks can't be recovered from blocknum[], but the blocks themselves
 * hold their FAD: when the allocated blocks all belong to one partition (a
 * stream into one buffer, the usual case), rebuild it in FAD order.
 * Otherwise keep the valid entries in their saved order. */
static void Cs2RepairPartitions(void)
{
   int i, j, users = 0, user = -1, allocated = 0, listed = 0, consistent = 1;
   u8 seen[MAX_BLOCKS];

   /* saved before any delete: blocknum[] is right, keep it */
   memset(seen, 0, sizeof(seen));
   for (i = 0; i < MAX_SELECTORS && consistent; i++)
      for (j = 0; j < MAX_BLOCKS; j++)
      {
         u8 b = Cs2Area->partition[i].blocknum[j];
         if (j < Cs2Area->partition[i].numblocks)
         {
            if (b >= MAX_BLOCKS || seen[b] || Cs2Area->block[b].size == -1)
            {
               consistent = 0;
               break;
            }
            seen[b] = 1;
            listed++;
         }
         else if (b != 0xFF)
         {
            consistent = 0;
            break;
         }
      }
   for (i = 0; i < MAX_BLOCKS; i++)
      if (Cs2Area->block[i].size != -1)
         allocated++;
   if (consistent && listed == allocated)
      return;
   allocated = 0;

   for (i = 0; i < MAX_BLOCKS; i++)
      if (Cs2Area->block[i].size != -1)
         allocated++;
   for (i = 0; i < MAX_SELECTORS; i++)
      if (Cs2Area->partition[i].numblocks)
      {
         users++;
         user = i;
      }

   if (users == 1 && allocated == Cs2Area->partition[user].numblocks)
   {
      partition_struct *part = Cs2Area->partition + user;
      int n = 0;
      for (i = 0; i < MAX_BLOCKS; i++)
         if (Cs2Area->block[i].size != -1)
         {
            /* insertion by FAD */
            for (j = n; j > 0 && Cs2Area->block[part->blocknum[j - 1]].FAD > Cs2Area->block[i].FAD; j--)
               part->blocknum[j] = part->blocknum[j - 1];
            part->blocknum[j] = (u8)i;
            n++;
         }
      for (i = n; i < MAX_BLOCKS; i++)
         part->blocknum[i] = 0xFF;
   }
   else
   {
      for (i = 0; i < MAX_SELECTORS; i++)
      {
         partition_struct *part = Cs2Area->partition + i;
         int n = 0;
         for (j = 0; j < MAX_BLOCKS; j++)
            if (part->blocknum[j] != 0xFF && part->blocknum[j] < MAX_BLOCKS &&
                Cs2Area->block[part->blocknum[j]].size != -1 && n < part->numblocks)
               part->blocknum[n++] = part->blocknum[j];
         for (j = n; j < MAX_BLOCKS; j++)
            part->blocknum[j] = 0xFF;
      }
   }

   for (i = 0; i < MAX_SELECTORS; i++)
      for (j = 0; j < MAX_BLOCKS; j++)
         Cs2Area->partition[i].block[j] = Cs2Area->partition[i].blocknum[j] == 0xFF ? NULL :
                                          Cs2Area->block + Cs2Area->partition[i].blocknum[j];
}

int Cs2LoadState(const void * stream, int version, int size) {
   int i, i2;
   IOCheck_struct check = { 0, 0 };

   // This is mostly kludge, but it will have to do until I have time to rewrite it all

   // Read cart type
   MemStateRead((void *)&Cs2Area->carttype, 4, 1, stream);

   // Read cd block registers
   MemStateRead((void *)&Cs2Area->reg, sizeof(blockregs_struct), 1, stream);

   // Read current Status variables(needs a reRead)
   MemStateRead((void *)&Cs2Area->FAD, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->status, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->options, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->repcnt, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->ctrladdr, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->track, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->index, 1, 1, stream);

   // Read other cd block internal variables
   MemStateRead((void *)&Cs2Area->satauth, 2, 1, stream);
   MemStateRead((void *)&Cs2Area->mpgauth, 2, 1, stream);
   MemStateRead((void *)&Cs2Area->transfercount, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->cdwnum, 4, 1, stream);
   MemStateRead((void *)Cs2Area->TOC, 4, 102, stream);
   MemStateRead((void *)&Cs2Area->playFAD, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->playendFAD, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->getsectsize, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->putsectsize, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->calcsize, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->infotranstype, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->datatranstype, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->isonesectorstored, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->isdiskchanged, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->isbufferfull, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->speed1x, 1, 1, stream);
   if (version > 1)
      MemStateRead((void *)&Cs2Area->isaudio, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->transfileinfo, 1, 12, stream);
   MemStateRead((void *)&Cs2Area->lastbuffer, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->_command, 1, 1, stream);
   {
      u32 temp;
      MemStateRead((void *)&temp, 4, 1, stream);
      // Derive the actual, accurate value (always a multiple of 10)
      Cs2Area->_periodictiming = ((temp * 3) / 10) * 10;
   }
   MemStateRead((void *)&Cs2Area->_commandtiming, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->outconcddevnum, 1, 1, stream);
   if (Cs2Area->outconcddevnum == 0xFF)
      Cs2Area->outconcddev = NULL;
   else
      Cs2Area->outconcddev = Cs2Area->filter + Cs2Area->outconcddevnum;

   MemStateRead((void *)&Cs2Area->outconmpegfbnum, 1, 1, stream);
   if (Cs2Area->outconmpegfbnum == 0xFF)
      Cs2Area->outconmpegfb = NULL;
   else
      Cs2Area->outconmpegfb = Cs2Area->filter + Cs2Area->outconmpegfbnum;

   MemStateRead((void *)&Cs2Area->outconmpegbufnum, 1, 1, stream);
   if (Cs2Area->outconmpegbufnum == 0xFF)
      Cs2Area->outconmpegbuf = NULL;
   else
      Cs2Area->outconmpegbuf = Cs2Area->filter + Cs2Area->outconmpegbufnum;

   MemStateRead((void *)&Cs2Area->outconmpegromnum, 1, 1, stream);
   if (Cs2Area->outconmpegromnum == 0xFF)
      Cs2Area->outconmpegrom = NULL;
   else
      Cs2Area->outconmpegrom = Cs2Area->filter + Cs2Area->outconmpegromnum;

   MemStateRead((void *)&Cs2Area->outconhostnum, 1, 1, stream);
   if (Cs2Area->outconhostnum == 0xFF)
      Cs2Area->outconhost = NULL;
   else
      Cs2Area->outconhost = Cs2Area->filter + Cs2Area->outconhostnum;

   MemStateRead((void *)&Cs2Area->datatranspartitionnum, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->datatransoffset, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->datanumsecttrans, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->datatranssectpos, 2, 1, stream);
   MemStateRead((void *)&Cs2Area->datasectstotrans, 2, 1, stream);
   MemStateRead((void *)&Cs2Area->blockfreespace, 4, 1, stream);
   MemStateRead((void *)&Cs2Area->curdirsect, 4, 1, stream);

   // Read CD buffer
   MemStateRead((void *)Cs2Area->block, sizeof(block_struct), MAX_BLOCKS, stream);

   // Read partition data
   for (i = 0; i < MAX_SELECTORS; i++)
   {
      MemStateRead((void *)&Cs2Area->partition[i].size, 4, 1, stream);
      MemStateRead((void *)Cs2Area->partition[i].blocknum, 1, MAX_BLOCKS, stream);
      MemStateRead((void *)&Cs2Area->partition[i].numblocks, 1, 1, stream);

      for (i2 = 0; i2 < MAX_BLOCKS; i2++)
      {
         if (Cs2Area->partition[i].blocknum[i2] == 0xFF)
            Cs2Area->partition[i].block[i2] = NULL;
         else
            Cs2Area->partition[i].block[i2] = Cs2Area->block + Cs2Area->partition[i].blocknum[i2];
      }
   }

   if (version < 3)
      Cs2RepairPartitions();

   // Read filter data
   MemStateRead((void *)Cs2Area->filter, sizeof(filter_struct), MAX_SELECTORS, stream);

   // Read File Info Table
   MemStateRead((void *)Cs2Area->fileinfo, sizeof(dirrec_struct), MAX_FILES, stream);

   // Read MPEG card registers here

   // Read current MPEG card status variables
   MemStateRead((void *)&Cs2Area->actionstatus, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->pictureinfo, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->mpegaudiostatus, 1, 1, stream);
   MemStateRead((void *)&Cs2Area->mpegvideostatus, 2, 1, stream);
   MemStateRead((void *)&Cs2Area->vcounter, 2, 1, stream);

   // Read other MPEG card internal variables
   MemStateRead((void *)&Cs2Area->mpegintmask, 4, 1, stream);
   MemStateRead((void *)Cs2Area->mpegcon, sizeof(mpegcon_struct), 2, stream);
   MemStateRead((void *)Cs2Area->mpegstm, sizeof(mpegstm_struct), 2, stream);

   // The transfer's partition was saved as a number only
   if (Cs2Area->datatranspartitionnum < MAX_SELECTORS)
      Cs2Area->datatranspartition = Cs2Area->partition + Cs2Area->datatranspartitionnum;
   else
   {
      Cs2Area->datatranspartition = NULL;
      Cs2Area->datatranstype = CDB_DATATRANSTYPE_INVALID;
   }

   return size;
}

/*!
 * Get Master SH2 stack address from IP data
 * \return stack address
 */
u32 Cs2GetMasterStackAdress(){ if (cdip) return cdip->msh2stack; else return 0x6002000; }

/*!
 * Get Slave SH2 stack address from IP data
 * \return stack address
 */
u32 Cs2GetSlaveStackAdress(){ if (cdip) return cdip->ssh2stack; else return 0x6001000; }

//////////////////////////////////////////////////////////////////////////////

// One line for the freeze watchdog's log (T6): CD block status, position,
// the host interface registers and the data transfer (a snapshot read from
// another thread)
int Cs2StallInfo(char *buf, int size)
{
   if (Cs2Area == NULL)
      return snprintf(buf, size, "CD block: not initialised");
   return snprintf(buf, size, "CD block: status %02X FAD %06X play %06X-%06X; HIRQ %04X mask %04X CR %04X %04X %04X %04X; "
                   "command %02X; data transfer type %d sectors %u (pos %u of %u) info transfer type %d; free blocks %u",
                   Cs2Area->status, (unsigned)Cs2Area->FAD, (unsigned)Cs2Area->playFAD, (unsigned)Cs2Area->playendFAD,
                   Cs2Area->reg.HIRQ, Cs2Area->reg.HIRQMASK, Cs2Area->reg.CR1, Cs2Area->reg.CR2, Cs2Area->reg.CR3,
                   Cs2Area->reg.CR4, (unsigned)Cs2Area->_command, (int)Cs2Area->datatranstype, (unsigned)Cs2Area->datanumsecttrans,
                   Cs2Area->datatranssectpos, Cs2Area->datasectstotrans, (int)Cs2Area->infotranstype,
                   (unsigned)Cs2Area->blockfreespace);
}

//////////////////////////////////////////////////////////////////////////////
