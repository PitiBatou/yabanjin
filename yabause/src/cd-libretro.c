/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  src/cd-libretro.c: Iso functions for Libretro
    Copyright 2004-2008, 2013 Theo Berkau
    Copyright 2005 Joost Peters
    Copyright 2005-2006 Guillaume Duhamel
    Copyright 2019 barbudreadmon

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

#define _GNU_SOURCE
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <ctype.h>
#include <wchar.h>
#include "cdbase.h"
#include "cs2.h"
#include "error.h"
#include "debug.h"
#include "junzip.h"
#include "miniz.h"   /* libchdr's: zlib's inflate and CRC-32 */
// libchdr, upstream's (libchdr/): CHD images
#include "libchdr/chd.h"
#ifdef HAVE_THREADS
#include "threads.h"
#include "rthreads/rthreads.h"
#endif

#include "streams/file_stream.h"
#include "compat/posix_string.h"

//////////////////////////////////////////////////////////////////////////////

// Contains the Dummy and ISO CD Interfaces

static int DummyCDInit(const char *);
static void DummyCDDeInit(void);
static int DummyCDGetStatus(void);
static s32 DummyCDReadTOC(u32 *);
static int DummyCDReadSectorFAD(u32, void *);
static void DummyCDSetStatus(int status );

CDInterface DummyCD = {
   .Name          = "Dummy CD Drive",
   .Init          = DummyCDInit,
   .DeInit        = DummyCDDeInit,
   .GetStatus     = DummyCDGetStatus,
   .ReadTOC       = DummyCDReadTOC,
   .ReadSectorFAD = DummyCDReadSectorFAD,
   .SetStatus     = DummyCDSetStatus,
};

static int ISOCDInit(const char *);
static void ISOCDDeInit(void);
static int ISOCDGetStatus(void);
static s32 ISOCDReadTOC(u32 *);
static int ISOCDReadSectorFAD(u32, void *);
static void ISOCDSetStatus(int status);

CDInterface ISOCD = {
   .Name          = "ISO-File Virtual Drive",
   .Init          = ISOCDInit,
   .DeInit        = ISOCDDeInit,
   .GetStatus     = ISOCDGetStatus,
   .ReadTOC       = ISOCDReadTOC,
   .ReadSectorFAD = ISOCDReadSectorFAD,
   .SetStatus     = ISOCDSetStatus,
};

static int dmy_status = 2;
//////////////////////////////////////////////////////////////////////////////
// Dummy Interface
//////////////////////////////////////////////////////////////////////////////

static int DummyCDInit(UNUSED const char *cdrom_name)
{
	// Initialization function. cdrom_name can be whatever you want it to
	// be. Obviously with some ports(e.g. the dreamcast port) you probably
	// won't even use it.
	return 0;
}

//////////////////////////////////////////////////////////////////////////////

static void DummyCDDeInit(void)
{
	// Cleanup function. Enough said.
}

//////////////////////////////////////////////////////////////////////////////

static int DummyCDGetStatus(void)
{
	// This function is called periodically to see what the status of the
	// drive is.
	//
	// Should return one of the following values:
	// 0 - CD Present, disc spinning
	// 1 - CD Present, disc not spinning
	// 2 - CD not present
	// 3 - Tray open
	//
	// If you really don't want to bother too much with this function, just
	// return status 0. Though it is kind of nice when the bios's cd
	// player, etc. recognizes when you've ejected the tray and popped in
	// another disc.

	return dmy_status;
}

static void DummyCDSetStatus(int status){
  dmy_status = status;
  if (dmy_status != 3) {
    dmy_status = 2;
  }
	return;
}

//////////////////////////////////////////////////////////////////////////////

static s32 DummyCDReadTOC(UNUSED u32 *TOC)
{
	// The format of TOC is as follows:
	// TOC[0] - TOC[98] are meant for tracks 1-99. Each entry has the
	// following format:
	// bits 0 - 23: track FAD address
	// bits 24 - 27: track addr
	// bits 28 - 31: track ctrl
	//
	// Any Unused tracks should be set to 0xFFFFFFFF
	//
	// TOC[99] - Point A0 information
	// Uses the following format:
	// bits 0 - 7: PFRAME(should always be 0)
	// bits 7 - 15: PSEC(Program area format: 0x00 - CDDA or CDROM,
	//                   0x10 - CDI, 0x20 - CDROM-XA)
	// bits 16 - 23: PMIN(first track's number)
	// bits 24 - 27: first track's addr
	// bits 28 - 31: first track's ctrl
	//
	// TOC[100] - Point A1 information
	// Uses the following format:
	// bits 0 - 7: PFRAME(should always be 0)
	// bits 7 - 15: PSEC(should always be 0)
	// bits 16 - 23: PMIN(last track's number)
	// bits 24 - 27: last track's addr
	// bits 28 - 31: last track's ctrl
	//
	// TOC[101] - Point A2 information
	// Uses the following format:
	// bits 0 - 23: leadout FAD address
	// bits 24 - 27: leadout's addr
	// bits 28 - 31: leadout's ctrl
	//
	// Special Note: To convert from LBA/LSN to FAD, add 150.

	return 0;
}

//////////////////////////////////////////////////////////////////////////////

static int DummyCDReadSectorFAD(UNUSED u32 FAD, void * buffer)
{
	// This function is supposed to read exactly 1 -RAW- 2352-byte sector
	// at the specified FAD address to buffer. Should return true if
	// successful, false if there was an error.
	//
	// Special Note: To convert from FAD to LBA/LSN, minus 150.
	//
	// The whole process needed to be changed since I need more control
	// over sector detection, etc. Not to mention it means less work for
	// the porter since they only have to implement raw sector reading as
	// opposed to implementing mode 1, mode 2 form1/form2, -and- raw
	// sector reading.

	memset(buffer, 0, 2352);

	return 1;
}

//////////////////////////////////////////////////////////////////////////////

// ISO Interface
//////////////////////////////////////////////////////////////////////////////

typedef struct
{
   u8 ctl_addr;
   u32 fad_start;
   u32 fad_end;
   u32 file_offset;
   u32 sector_size;
   RFILE *fp;
   int file_size;
   int file_id;
   int interleaved_sub;
   u32 frames;
   u32 extraframes;
   u32 pregap;
   u32 postgap;
   u32 physframeofs;
   u32 chdframeofs;
   u32 chdfad;
   u32 logframeofs;
   int index0;       // bin/cue: file frame of INDEX 00 (-1 = none), INDEX 01, first FAD the file holds
   u32 index1;
   u32 readfad;
   int isZip;
   char* filename;
   ZipEntry* tr;
} track_info_struct;

typedef struct
{
   u32 fad_start;
   u32 fad_end;
   track_info_struct *track;
   int track_num;
} session_info_struct;

typedef struct
{
   int session_num;
   JZFile *zip;
   JZEndRecord* endRecord;
   session_info_struct *session;
} disc_info_struct;

#pragma pack(push, 1)
typedef struct
{
   u8 signature[16];
   u8 version[2];
   u16 medium_type;
   u16 session_count;
   u16 unused1[2];
   u16 bca_length;
   u32 unused2[2];
   u32 bca_offset;
   u32 unused3[6];
   u32 disk_struct_offset;
   u32 unused4[3];
   u32 sessions_blocks_offset;
   u32 dpm_blocks_offset;
   u32 enc_key_offset;
} mds_header_struct;

typedef struct
{
   s32 session_start;
   s32 session_end;
   u16 session_number;
   u8 total_blocks;
   u8 leadin_blocks;
   u16 first_track;
   u16 last_track;
   u32 unused;
   u32 track_blocks_offset;
} mds_session_struct;

typedef struct
{
   u8 mode;
   u8 subchannel_mode;
   u8 addr_ctl;
   u8 unused1;
   u8 track_num;
   u32 unused2;
   u8 m;
   u8 s;
   u8 f;
   u32 extra_offset;
   u16 sector_size;
   u8 unused3[18];
   u32 start_sector;
   u64 start_offset;
   u8 session;
   u8 unused4[3];
   u32 footer_offset;
   u8 unused5[24];
} mds_track_struct;

typedef struct
{
   u32 filename_offset;
   u32 is_widechar;
   u32 unused1;
   u32 unused2;
} mds_footer_struct;

#pragma pack(pop)

#define CCD_MAX_SECTION 20
#define CCD_MAX_NAME 30
#define CCD_MAX_VALUE 20

typedef struct
{
	char section[CCD_MAX_SECTION];
	char name[CCD_MAX_NAME];
	char value[CCD_MAX_VALUE];
} ccd_dict_struct;

typedef struct
{
	ccd_dict_struct *dict;
	int num_dict;
} ccd_struct;

static const s8 syncHdr[12] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
enum IMG_TYPE { IMG_NONE, IMG_ISO, IMG_BINCUE, IMG_MDS, IMG_CCD, IMG_CHD, IMG_NRG };
enum IMG_TYPE imgtype = IMG_ISO;
static u32 isoTOC[102];
static disc_info_struct disc;
static int iso_cd_status = 0;

static int current_file_id = 0;

#define MSF_TO_FAD(m,s,f) ((m * 4500) + (s * 75) + f)

#ifdef WIN32
static char slash = '\\';
#else
static char slash = '/';
#endif

//////////////////////////////////////////////////////////////////////////////
static int shallBeEscaped(char c) {
  return ((c=='\\'));
}

static int charToEscape(char *buffer) {
  int i;
  int ret = 0;
  for (i=0; i<strlen(buffer); i++) {
    if(shallBeEscaped(buffer[i])) ret++;
  }
  return ret;
}

static RFILE* fopenInPath(char* filename, char* path){
  int l = strlen(filename)+2;
  int k;
  char* filepath = malloc((l + charToEscape(filename) + charToEscape(path)+strlen(path))*sizeof(char));
  char* tmp;
  tmp = filepath;
  for (k=0; k<strlen(path); k++) {
    if (shallBeEscaped(path[k])) *tmp++=slash;
    *tmp++ = path[k];
  }
  *tmp++ = slash;
  for (k=0; k<strlen(filename); k++) {
    if (shallBeEscaped(filename[k])) *tmp++=slash;
    *tmp++ = filename[k];
  }
  *tmp++ = '\0';
  RFILE *ret = filestream_open(filepath, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
  free(filepath);
  return ret;
}

static RFILE* OpenFile(char* buffer, const char* cue) {
   char *filename, *endofpath;
   char *path;
   int tmp;
   RFILE *ret_file = NULL;
   // Now go and open up the image file, figure out its size, etc.
   if ((ret_file = filestream_open(buffer, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE)) == NULL)
   {
      // Ok, exact path didn't work. Let's trim the path and try opening the
      // file from the same directory as the cue.

      // find the start of filename
      filename = buffer;
      for (tmp=0; tmp < strlen(buffer); tmp++)
      {
         if ((buffer[tmp] == '/') || (buffer[tmp] == '\\'))
           filename = &buffer[tmp+1];
      }

      // append directory of cue file with bin filename
      // find end of path
      endofpath = (char*)cue;
      for (tmp=0; tmp < strlen(cue); tmp++)
      {
         if ((cue[tmp] == '/') || (cue[tmp] == '\\'))
           endofpath = (char*)&cue[tmp];
      }

      if ((path = (char *)calloc((endofpath - cue +1)*sizeof(char), 1)) == NULL)
      {
         return NULL;
      }
      strncpy(path, cue, endofpath - cue);

      // Let's give it another try
      ret_file = fopenInPath(filename, path);
      free(path);
      if (ret_file == NULL)
      {
         YabSetError(YAB_ERR_FILENOTFOUND, buffer);
      }
   }
   return ret_file;
}

static int LoadCHD(const char *chd_filename, RFILE *iso_file);
static int ISOCDReadSectorFADFromCHD(u32 FAD, void *buffer);
static void CHDClose(void);

// Places the tracks of a cue sheet on the disc and returns the lead-out FAD. A file's sectors
// follow the previous file's (and its POSTGAP); inside a file the INDEX times are positions in
// that file. PREGAP and POSTGAP are gaps no file holds: they move everything after them. A track
// reads from its INDEX 00 (its pregap, if the file holds it), else its INDEX 01, up to the next
// track in the same file or the file's last whole sector.
static u32 BinCueLayout(track_info_struct *trk, int n)
{
   u32 filefad = 150;   // FAD of the current file's first sector
   u32 gap = 0;         // gaps added inside the current file so far
   int i;

   for (i = 0; i < n; i++)
   {
      track_info_struct *t = &trk[i];
      u32 first = t->index0 >= 0 ? (u32)t->index0 : t->index1;
      int same_file_next = (i + 1 < n && trk[i+1].file_id == t->file_id);
      u32 count = 0;

      if (i > 0 && t->file_id != trk[i-1].file_id)
      {
         filefad = trk[i-1].fad_end + 1 + trk[i-1].postgap;
         gap = 0;
      }
      gap += t->pregap;
      t->readfad = filefad + gap + first;
      t->fad_start = filefad + gap + t->index1;
      t->file_offset = first * t->sector_size;
      if (same_file_next)
      {
         u32 next = trk[i+1].index0 >= 0 ? (u32)trk[i+1].index0 : trk[i+1].index1;
         if (next > first)
            count = next - first;
      }
      else if (t->sector_size && (u32)t->file_size > t->file_offset)
         count = (t->file_size - t->file_offset) / t->sector_size;
      t->frames = count;
      t->fad_end = t->readfad + count - 1;
      if (same_file_next)
         gap += t->postgap;
   }
   return trk[n-1].fad_end + 1 + trk[n-1].postgap;
}

static int LoadBinCue(const char *cuefilename, RFILE *iso_file)
{
   long size;
   char* temp_buffer;
   unsigned int track_num = 0;
   unsigned int indexnum, min, sec, frame;
   track_info_struct trk[100];
   RFILE *trackfp = NULL;
   int trackfp_size = 0;
   int current_file_id = 0;

   memset(trk, 0, sizeof(trk));
   disc.session_num = 1;
   disc.session = malloc(sizeof(session_info_struct) * disc.session_num);
   if (disc.session == NULL)
   {
      YabSetError(YAB_ERR_MEMORYALLOC, NULL);
      return -1;
   }

   filestream_seek(iso_file, 0, RETRO_VFS_SEEK_POSITION_END);
   size = filestream_tell(iso_file);

   if(size <= 0)
   {
      YabSetError(YAB_ERR_FILEREAD, cuefilename);
      return -1;
   }

   filestream_seek(iso_file, 0, RETRO_VFS_SEEK_POSITION_START);

   // Allocate buffer with enough space for reading cue
   if ((temp_buffer = (char *)calloc(size + 1, 1)) == NULL)
      return -1;

   // Time to generate TOC
   for (;;)
   {
      // Retrieve a line in cue
      if (filestream_scanf(iso_file, "%s", temp_buffer) == EOF)
         break;

      if (strncmp(temp_buffer, "FILE", 4) == 0)
      {
         filestream_scanf(iso_file, " \"%[^\"]\"", temp_buffer);
         trackfp = OpenFile(temp_buffer, cuefilename);
         if (trackfp == NULL) {
           printf("Can not open file %s\n", temp_buffer);
           free(temp_buffer);
           return -1;
         }
         filestream_seek(trackfp, 0, RETRO_VFS_SEEK_POSITION_END);
         trackfp_size = filestream_tell(trackfp);
         filestream_seek(trackfp, 0, RETRO_VFS_SEEK_POSITION_START);
         current_file_id++;
         continue;
      }

      // Figure out what it is
      if (strncmp(temp_buffer, "TRACK", 5) == 0)
      {
         // Handle accordingly
         if (filestream_scanf(iso_file, "%d %[^\r\n]\r\n", &track_num, temp_buffer) == EOF)
            break;
         /* tracks are numbered 1-99: trk[] holds 100, one past the last */
         if (track_num < 1 || track_num > 99)
         {
            YabSetError(YAB_ERR_FILEREAD, cuefilename);
            free(temp_buffer);
            return -1;
         }

         trk[track_num-1].fp = trackfp;
         trk[track_num-1].file_size = trackfp_size;
         trk[track_num-1].file_id = current_file_id;
         trk[track_num-1].index0 = -1;

         if (strncmp(temp_buffer, "MODE1", 5) == 0 ||
            strncmp(temp_buffer, "MODE2", 5) == 0)
         {
            // Figure out the track sector size
            trk[track_num-1].sector_size = atoi(temp_buffer + 6);
            trk[track_num-1].ctl_addr = 0x41;
         }
         else if (strncmp(temp_buffer, "AUDIO", 5) == 0)
         {
            // Update toc entry
            trk[track_num-1].sector_size = 2352;
            trk[track_num-1].ctl_addr = 0x01;
         }
      }
      else if (strncmp(temp_buffer, "INDEX", 5) == 0)
      {
         // Handle accordingly

         if (filestream_scanf(iso_file, "%d %d:%d:%d\r\n", &indexnum, &min, &sec, &frame) == EOF)
            break;

         if (track_num > 0 && indexnum == 0)
            trk[track_num-1].index0 = MSF_TO_FAD(min, sec, frame);
         else if (track_num > 0 && indexnum == 1)
         {
            trk[track_num-1].index1 = MSF_TO_FAD(min, sec, frame);
            if (trk[track_num-1].file_id != current_file_id)
            {
               // INDEX 00 was at the end of the previous file (the gap is read as that file's
               // last sectors); the track itself starts in this file
               trk[track_num-1].fp = trackfp;
               trk[track_num-1].file_size = trackfp_size;
               trk[track_num-1].file_id = current_file_id;
               trk[track_num-1].index0 = -1;
            }
         }
      }
      else if (strncmp(temp_buffer, "PREGAP", 6) == 0)
      {
         if (filestream_scanf(iso_file, "%d:%d:%d\r\n", &min, &sec, &frame) == EOF)
            break;
         if (track_num > 0)
            trk[track_num-1].pregap += MSF_TO_FAD(min, sec, frame);
      }
      else if (strncmp(temp_buffer, "POSTGAP", 7) == 0)
      {
         if (filestream_scanf(iso_file, "%d:%d:%d\r\n", &min, &sec, &frame) == EOF)
            break;
         if (track_num > 0)
            trk[track_num-1].postgap += MSF_TO_FAD(min, sec, frame);
      }
   }

   trk[track_num].file_offset = 0;
   trk[track_num].fad_start = 0xFFFFFFFF;

   if (track_num == 0) {
     YabSetError(YAB_ERR_FILENOTFOUND, NULL);
     free(disc.session);
     disc.session = NULL;
     return -1;
   }

   disc.session[0].fad_start = 150;
   disc.session[0].fad_end = BinCueLayout(trk, track_num);
   disc.session[0].track_num = track_num;
   disc.session[0].track = malloc(sizeof(track_info_struct) * disc.session[0].track_num);
   if (disc.session[0].track == NULL)
   {
      YabSetError(YAB_ERR_MEMORYALLOC, NULL);
      free(disc.session);
      disc.session = NULL;
      return -1;
   }

   memcpy(disc.session[0].track, trk, track_num * sizeof(track_info_struct));

   // buffer is no longer needed
   free(temp_buffer);

   filestream_close(iso_file);
   return 0;
}

/* The member the central directory's header describes, whole, into
 * entry->zipBuffer (entry->size 0 if it can't be read). The central
 * directory's sizes stand, as some writers leave the local header's empty,
 * and the data must match the member's CRC-32. */
static void zipReadEntry(JZFile *zip, const JZFileHeader *central, ZipEntry *entry)
{
    JZFileHeader local;
    char name[1024];

    entry->zipBuffer = NULL;
    entry->size = 0;
    if (jzReadLocalFileHeader(zip, &local, name, sizeof(name)))
        return;
    local.compressedSize = central->compressedSize;
    local.uncompressedSize = central->uncompressedSize;
    local.compressionMethod = central->compressionMethod;
    CDLOG("uncompressed %d %f %f\n", local.uncompressedSize, local.uncompressedSize/2448.0, local.uncompressedSize/2352.0);
    /* No member is over 1 GB: a CD holds under 900 MB, and the size + 1 below can't wrap */
    if (local.uncompressedSize > 0x40000000u)
        return;
    /* one byte more, 0: a cue sheet is parsed as a string */
    if ((entry->zipBuffer = (u8*)malloc((size_t)local.uncompressedSize + 1)) == NULL)
        return;
    entry->zipBuffer[local.uncompressedSize] = 0;
    if (jzReadData(zip, &local, entry->zipBuffer) == Z_OK
        && (u32)crc32(0, entry->zipBuffer, local.uncompressedSize) == central->crc32)
        entry->size = local.uncompressedSize;
    else {
        free(entry->zipBuffer);
        entry->zipBuffer = NULL;
    }
}

int deflateFile(JZFile *zip, int idx, JZFileHeader *header, char *filename, void *user_data) {
    long offset;
    offset = zip->tell(zip); // store current position
    ZipEntry *entry = (ZipEntry*)user_data;
   if (entry == NULL) return 0; // abort
    if(zip->seek(zip, header->offset, SEEK_SET)) {
        printf("Cannot seek in zip file!\n");
        return 0; // abort
    }
    if (entry->filename == NULL){
      //look for *.cue file
       char *last = strstr(filename, ".cue");
       if (last == NULL) last = strstr(filename, ".Cue");
       if (last == NULL) last = strstr(filename, ".CUE");
       if (last != NULL) {
        zipReadEntry(zip, header, entry);
        return 0;
       }
    } else {
      char *last = strrchr(filename, '/');
      if (last == NULL) last = filename;
      else last = last+1;
      char* fileToSearch = entry->filename;
      if (strcmp(last, fileToSearch) == 0) {
        zipReadEntry(zip, header, entry);
        return 0;
      }
    }
    zip->seek(zip, offset, SEEK_SET); // return to position
    return 1; // continue
}

static ZipEntry* getZipFileLocalInfo(JZFile *zip, JZEndRecord* endRecord, char* filename) {
   ZipEntry* entry = (ZipEntry*)malloc(sizeof(ZipEntry));
   if (entry == NULL) return NULL;
   entry->filename = NULL;
   entry->zipBuffer = NULL;
   entry->size = 0;
   if (filename != NULL)
     entry->filename = strdup(filename);
   if(jzReadCentralDirectory(zip, endRecord, deflateFile, entry)) {
      printf("Couldn't read ZIP file central record.\n");
      free(entry->filename);
      free(entry);
      return NULL;
   }
  return entry;
}

static int LoadBinCueInZip(const char *filename, RFILE *fp)
{
   long size;
   char* temp_buffer;
   unsigned int track_num = 0;
   unsigned int indexnum, min, sec, frame;
   track_info_struct trk[100];
   char *trackfp = NULL;
   int trackfp_size = 0;
   int pos;

   JZEndRecord* endRecord = (JZEndRecord*)malloc(sizeof(JZEndRecord));
   u8* data;
   ZipEntry* tracktr = NULL;
   JZFile *zip;
   ZipEntry *cue;

  const libretro_vfs_implementation_file *stream = filestream_get_vfs_handle(fp);
  zip = jzfile_from_stdio_file(stream->fp);

  if(jzReadEndRecord(zip, endRecord)) {
    printf("Couldn't read ZIP file end record.\n");
    return -1;
  }

  cue = getZipFileLocalInfo(zip, endRecord, NULL);
  if (cue == NULL) return -1;

   memset(trk, 0, sizeof(trk));
   disc.session_num = 1;
   disc.zip = zip;
   disc.endRecord = endRecord;
   disc.session = malloc(sizeof(session_info_struct) * disc.session_num);
   if (disc.session == NULL)
   {
      YabSetError(YAB_ERR_MEMORYALLOC, NULL);
      return -1;
   }

   size = cue->size;

   if(size == 0)
   {
      YabSetError(YAB_ERR_FILEREAD, filename);
      return -1;
   }

   data = cue->zipBuffer;
   // Allocate buffer with enough space for reading cue
   if ((temp_buffer = (char *)calloc(size + 1, 1)) == NULL)
      return -1;
   // Time to generate TOC
   int index = 0;
   for (;;)
   {
      // Retrieve a line in cue
      if (sscanf((const char *)&data[index], "%s%n", temp_buffer, &pos) == EOF)
         break;
      index+= pos;

      if (strncmp(temp_buffer, "FILE", 4) == 0)
      {
         ZipEntry *f;
         sscanf((const char *)&data[index], " \"%[^\"]\"%n", temp_buffer, &pos);
         index+= pos;
         f = getZipFileLocalInfo(zip, endRecord, temp_buffer);
         /* a track the zip lacks, or whose data failed its CRC, fails the load
            as the cue's does: the reader would take its sectors from nothing */
         if (f == NULL || f->zipBuffer == NULL) return -1;
         trackfp_size = f->size;
         current_file_id++;
         trackfp = strdup(temp_buffer);
         tracktr = f;
         continue;
      }

      // Figure out what it is
      if (strncmp(temp_buffer, "TRACK", 5) == 0)
      {
         // Handle accordingly
         if (sscanf((const char *)&data[index], "%d %[^\r\n]\r\n%n", &track_num, temp_buffer, &pos) == EOF)
            break;
         index+= pos;
         /* tracks are numbered 1-99: trk[] holds 100, one past the last */
         if (track_num < 1 || track_num > 99)
         {
            YabSetError(YAB_ERR_FILEREAD, filename);
            free(temp_buffer);
            return -1;
         }
         /* a TRACK before any FILE has no data to read */
         if (tracktr == NULL)
         {
            YabSetError(YAB_ERR_FILEREAD, filename);
            free(temp_buffer);
            return -1;
         }
         trk[track_num-1].isZip = 1;
         trk[track_num-1].filename = trackfp;
         trk[track_num-1].file_size = trackfp_size;
         trk[track_num-1].tr = tracktr;
         trk[track_num-1].file_id = current_file_id;
         trk[track_num-1].index0 = -1;

         if (strncmp(temp_buffer, "MODE1", 5) == 0 ||
            strncmp(temp_buffer, "MODE2", 5) == 0)
         {
            // Figure out the track sector size
            trk[track_num-1].sector_size = atoi(temp_buffer + 6);
            trk[track_num-1].ctl_addr = 0x41;
         }
         else if (strncmp(temp_buffer, "AUDIO", 5) == 0)
         {
            // Update toc entry
            trk[track_num-1].sector_size = 2352;
            trk[track_num-1].ctl_addr = 0x01;
         }
      }
      else if (strncmp(temp_buffer, "INDEX", 5) == 0)
      {
         // Handle accordingly

         if (sscanf((const char *)&data[index], "%d %d:%d:%d\r\n%n", &indexnum, &min, &sec, &frame,&pos) == EOF)
            break;
         index+= pos;

         if (track_num > 0 && indexnum == 0)
            trk[track_num-1].index0 = MSF_TO_FAD(min, sec, frame);
         else if (track_num > 0 && indexnum == 1)
         {
            trk[track_num-1].index1 = MSF_TO_FAD(min, sec, frame);
            if (trk[track_num-1].file_id != current_file_id)
            {
               // INDEX 00 was at the end of the previous file (see LoadBinCue)
               trk[track_num-1].filename = trackfp;
               trk[track_num-1].file_size = trackfp_size;
               trk[track_num-1].tr = tracktr;
               trk[track_num-1].file_id = current_file_id;
               trk[track_num-1].index0 = -1;
            }
         }
      }
      else if (strncmp(temp_buffer, "PREGAP", 6) == 0)
      {
         if (sscanf((const char *)&data[index], "%d:%d:%d\r\n%n", &min, &sec, &frame, &pos) == EOF)
            break;
         index+= pos;
         if (track_num > 0)
            trk[track_num-1].pregap += MSF_TO_FAD(min, sec, frame);
      }
      else if (strncmp(temp_buffer, "POSTGAP", 7) == 0)
      {
         if (sscanf((const char *)&data[index], "%d:%d:%d\r\n%n", &min, &sec, &frame, &pos) == EOF)
            break;
         index+= pos;
         if (track_num > 0)
            trk[track_num-1].postgap += MSF_TO_FAD(min, sec, frame);
      }
   }

   trk[track_num].file_offset = 0;
   trk[track_num].fad_start = 0xFFFFFFFF;

   if (track_num == 0) {
     YabSetError(YAB_ERR_FILENOTFOUND, NULL);
     free(disc.session);
     disc.session = NULL;
     return -1;
   }

   disc.session[0].fad_start = 150;
   disc.session[0].fad_end = BinCueLayout(trk, track_num);
   disc.session[0].track_num = track_num;
   disc.session[0].track = malloc(sizeof(track_info_struct) * disc.session[0].track_num);
   if (disc.session[0].track == NULL)
   {
      YabSetError(YAB_ERR_MEMORYALLOC, NULL);
      free(disc.session);
      disc.session = NULL;
      return -1;
   }

   memcpy(disc.session[0].track, trk, track_num * sizeof(track_info_struct));

   // buffer is no longer needed
   free(temp_buffer);

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

int LoadMDSTracks(const char *mds_filename, RFILE *iso_file, mds_session_struct *mds_session, session_info_struct *session)
{
   int i;
   int track_num=0;
   u32 fad_end = 0;

   session->track = malloc(sizeof(track_info_struct) * mds_session->last_track);
   if (session->track == NULL)
   {
      YabSetError(YAB_ERR_MEMORYALLOC, NULL);
      return -1;
   }
	memset(session->track, 0, sizeof(track_info_struct) * mds_session->last_track);

   for (i = 0; i < mds_session->total_blocks; i++)
   {
      mds_track_struct track;
      RFILE *fp=NULL;
      int file_size = 0;

      filestream_seek(iso_file, mds_session->track_blocks_offset + i * sizeof(mds_track_struct), RETRO_VFS_SEEK_POSITION_START);
      if (filestream_read(iso_file, &track, sizeof(mds_track_struct)) != sizeof(mds_track_struct))
      {
         YabSetError(YAB_ERR_FILEREAD, mds_filename);
         free(session->track);
         return -1;
      }

      if (track.track_num == 0xA2)
         fad_end = MSF_TO_FAD(track.m, track.s, track.f);
      if (!track.extra_offset)
         continue;

      if (track.footer_offset)
      {
         mds_footer_struct footer;
         int found_dupe=0;
         int j;

         // Make sure we haven't already opened file already
         for (j = 0; j < track_num; j++)
         {
            if (track.footer_offset == session->track[j].file_id)
            {
               found_dupe = 1;
               break;
            }
         }

         if (found_dupe)
         {
            fp = session->track[j].fp;
            file_size = session->track[j].file_size;
         }
         else
         {
            filestream_seek(iso_file, track.footer_offset, RETRO_VFS_SEEK_POSITION_START);
            if (filestream_read(iso_file, &footer, sizeof(mds_footer_struct)) != sizeof(mds_footer_struct))
            {
               YabSetError(YAB_ERR_FILEREAD, mds_filename);
               free(session->track);
               return -1;
            }

            filestream_seek(iso_file, footer.filename_offset, RETRO_VFS_SEEK_POSITION_START);
               char filename[512];
               char img_filename[512];
               memset(img_filename, 0, 512);

               if (filestream_scanf(iso_file, "%511c", img_filename) != 1)
               {
                  YabSetError(YAB_ERR_FILEREAD, mds_filename);
                  free(session->track);
                  return -1;
               }

               if (strncmp(img_filename, "*.", 2) == 0)
               {
                  char *ext;
                  size_t mds_filename_len = strlen(mds_filename);
                  if (mds_filename_len >= 512)
                  {
                     YabSetError(YAB_ERR_FILEREAD, mds_filename);
                     free(session->track);
                     return -1;
                  }
                  strcpy(filename, mds_filename);
                  ext = strrchr(filename, '.');
                  if (ext == NULL)
                     ext = filename + mds_filename_len;
                  snprintf(ext, sizeof(filename) - (ext - filename), "%s", img_filename+1);
               }
               else
                  snprintf(filename, sizeof(filename), "%s", img_filename);

               fp = filestream_open(filename, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);

            if (fp == NULL)
            {
               YabSetError(YAB_ERR_FILEREAD, mds_filename);
               free(session->track);
               return -1;
            }

            filestream_seek(fp, 0, RETRO_VFS_SEEK_POSITION_END);
            file_size = filestream_tell(fp);
            filestream_seek(fp, 0, RETRO_VFS_SEEK_POSITION_START);
         }
      }

      session->track[track_num].ctl_addr = (((track.addr_ctl << 4) | (track.addr_ctl >> 4)) & 0xFF);
      session->track[track_num].fad_start = track.start_sector+150;
      if (track_num > 0)
         session->track[track_num-1].fad_end = session->track[track_num].fad_start;
      session->track[track_num].file_offset = track.start_offset;
      session->track[track_num].sector_size = track.sector_size;
      session->track[track_num].fp = fp;
      session->track[track_num].file_size = file_size;
      session->track[track_num].file_id = track.footer_offset;
      session->track[track_num].interleaved_sub = track.subchannel_mode != 0 ? 1 : 0;

      track_num++;
   }

   session->track[track_num-1].fad_end = fad_end;
   session->fad_start = session->track[0].fad_start;
   session->fad_end = fad_end;
   session->track_num = track_num;
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

static int LoadMDS(const char *mds_filename, RFILE *iso_file)
{
   s32 i;
   mds_header_struct header;

   filestream_seek(iso_file, 0, RETRO_VFS_SEEK_POSITION_START);

   if (filestream_read(iso_file, (void *)&header, sizeof(mds_header_struct)) != sizeof(mds_header_struct))
   {
      YabSetError(YAB_ERR_FILEREAD, mds_filename);
      return -1;
   }
   else if (memcmp(&header.signature,  "MEDIA DESCRIPTOR", sizeof(header.signature)))
   {
      YabSetError(YAB_ERR_OTHER, "Bad MDS header");
      return -1;
   }
   else if (header.version[0] > 1)
   {
      YabSetError(YAB_ERR_OTHER, "Unsupported MDS version");
      return -1;
   }

   if (header.medium_type & 0x10)
   {
      // DVD's aren't supported, not will they ever be
      YabSetError(YAB_ERR_OTHER, "DVD's aren't supported");
      return -1;
   }

   disc.session_num = header.session_count;
   disc.session = malloc(sizeof(session_info_struct) * disc.session_num);
   if (disc.session == NULL)
   {
      YabSetError(YAB_ERR_MEMORYALLOC, NULL);
      return -1;
   }

   for (i = 0; i < header.session_count; i++)
   {
      mds_session_struct session;

      filestream_seek(iso_file, header.sessions_blocks_offset + i * sizeof(mds_session_struct), RETRO_VFS_SEEK_POSITION_START);
      if (filestream_read(iso_file, &session, sizeof(mds_session_struct)) != sizeof(mds_session_struct))
      {
         free(disc.session);
         YabSetError(YAB_ERR_FILEREAD, mds_filename);
         return -1;
      }

      if (LoadMDSTracks(mds_filename, iso_file, &session, &disc.session[i]) != 0)
         return -1;
   }

   filestream_close(iso_file);

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

static int LoadISO(RFILE *iso_file)
{
   track_info_struct *track;

   disc.session_num = 1;
   disc.session = malloc(sizeof(session_info_struct) * disc.session_num);
   if (disc.session == NULL)
   {
      YabSetError(YAB_ERR_MEMORYALLOC, NULL);
      return -1;
   }

   disc.session[0].fad_start = 150;
   disc.session[0].track_num = 1;
   disc.session[0].track = malloc(sizeof(track_info_struct) * disc.session[0].track_num);
   if (disc.session[0].track == NULL)
   {
      YabSetError(YAB_ERR_MEMORYALLOC, NULL);
      free(disc.session);
      disc.session = NULL;
      return -1;
   }

	memset(disc.session[0].track, 0, sizeof(track_info_struct) * disc.session[0].track_num);

   track = disc.session[0].track;
   track->ctl_addr = 0x41;
   track->fad_start = 150;
   track->file_offset = 0;
   track->fp = iso_file;
   filestream_seek(iso_file, 0, RETRO_VFS_SEEK_POSITION_END);
   track->file_size = filestream_tell(iso_file);
   track->file_id = 0;

   if (0 == (track->file_size % 2048))
      track->sector_size = 2048;
   else if (0 == (track->file_size % 2352))
      track->sector_size = 2352;
   else
   {
      YabSetError(YAB_ERR_OTHER, "Unsupported CD image!\n");
      return -1;
   }

   disc.session[0].fad_end = track->fad_end = disc.session[0].fad_start + (track->file_size / track->sector_size);

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

char* StripPreSuffixWhitespace(char* string)
{
	char* p;
	for (;;)
	{
		if (string[0] == 0 || !isspace(string[0]))
			break;
		string++;
	}

	if (strlen(string) == 0)
		return string;

	p = string+strlen(string)-1;
	for (;;)
	{
		if (p <= string || !isspace(p[0]))
		{
			p[1] = '\0';
			break;
		}
		p--;
	}

	return string;
}

//////////////////////////////////////////////////////////////////////////////

int LoadParseCCD(RFILE *ccd_fp, ccd_struct *ccd)
{
	char text[60], section[CCD_MAX_SECTION], old_name[CCD_MAX_NAME] = "";
	char * start, *end, *name, *value;
	int lineno = 0, error = 0, max_size = 100;

	ccd->dict = (ccd_dict_struct *)malloc(sizeof(ccd_dict_struct)*max_size);
	if (ccd->dict == NULL)
		return -1;

	ccd->num_dict = 0;

	// Read CCD file
	while (filestream_gets(ccd_fp, text, sizeof(text)) != NULL)
	{
		lineno++;

		start = StripPreSuffixWhitespace(text);

		if (start[0] == '[')
		{
			// Section
			end = strchr(start+1, ']');
			if (end == NULL)
			{
				// ] missing from section
				error = lineno;
			}
			else
			{
				end[0] = '\0';
				snprintf(section, sizeof(section), "%s", start + 1);
				old_name[0] = '\0';
			}
		}
		else if (start[0])
		{
			// Name/Value pair
			end = strchr(start, '=');
			if (end)
			{
				end[0] = '\0';
				name = StripPreSuffixWhitespace(start);
				value = StripPreSuffixWhitespace(end + 1);

				snprintf(old_name, sizeof(old_name), "%s", name);
				if (ccd->num_dict+1 > max_size)
				{
					max_size *= 2;
					ccd->dict = realloc(ccd->dict, sizeof(ccd_dict_struct)*max_size);
					if (ccd->dict == NULL)
					{
						free(ccd->dict);
						return -2;
					}
				}
				/* cut to the fields' sizes: a line holds up to 59 characters */
				snprintf(ccd->dict[ccd->num_dict].section, CCD_MAX_SECTION, "%s", section);
				snprintf(ccd->dict[ccd->num_dict].name, CCD_MAX_NAME, "%s", name);
				snprintf(ccd->dict[ccd->num_dict].value, CCD_MAX_VALUE, "%s", value);
				ccd->num_dict++;
			}
			else
				error = lineno;
		}

		if (error)
			break;
	}

	if (error)
	{
		free(ccd->dict);
		ccd->num_dict = 0;
	}

	return error;
}

//////////////////////////////////////////////////////////////////////////////

static int GetIntCCD(ccd_struct *ccd, char *section, char *name)
{
	int i;
	for (i = 0; i < ccd->num_dict; i++)
	{
        if (strcasecmp(ccd->dict[i].section, section) == 0 &&
            strcasecmp(ccd->dict[i].name, name) == 0)
			return strtol(ccd->dict[i].value, NULL, 0);

	}

	return -1;
}

//////////////////////////////////////////////////////////////////////////////

static int LoadCCD(const char *ccd_filename, RFILE *iso_file)
{
	int i;
	ccd_struct ccd;
	int num_toc;
	char img_filename[512];
	char *ext;
	RFILE *fp;
   size_t ccd_filename_len = strlen(ccd_filename);

   if (ccd_filename_len >= 512 - 4)
   {
      YabSetError(YAB_ERR_FILEREAD, ccd_filename);
      return -1;
   }

	strcpy(img_filename, ccd_filename);
	ext = strrchr(img_filename, '.');
	if (ext == NULL)
		ext = img_filename + ccd_filename_len;
	strcpy(ext, ".img");
	fp = filestream_open(img_filename, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);

	if (fp == NULL)
	{
		ext = strrchr(img_filename, '.');
		strcpy(ext, ".iso");
		fp = filestream_open(img_filename, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
		if (fp == NULL){
			YabSetError(YAB_ERR_FILEREAD, img_filename);
			return -1;
		}
	}

	filestream_seek(iso_file, 0, RETRO_VFS_SEEK_POSITION_START);

	// Load CCD file as dictionary
	if (LoadParseCCD(iso_file, &ccd))
	{
		filestream_close(fp);
		YabSetError(YAB_ERR_FILEREAD, ccd_filename);
		return -1;
	}

	num_toc = GetIntCCD(&ccd, "DISC", "TocEntries");
	disc.session_num = GetIntCCD(&ccd, "DISC", "Sessions");
	if (disc.session_num != 1)
	{
		filestream_close(fp);
		YabSetError(YAB_ERR_OTHER, "Sessions more than 1 are unsupported");
		return -1;
	}

	disc.session = malloc(sizeof(session_info_struct) * disc.session_num);
	if (disc.session == NULL)
	{
		filestream_close(fp);
		free(ccd.dict);
		YabSetError(YAB_ERR_MEMORYALLOC, NULL);
		return -1;
	}

	if (GetIntCCD(&ccd, "DISC", "DataTracksScrambled"))
	{
		filestream_close(fp);
		free(ccd.dict);
		free(disc.session);
		YabSetError(YAB_ERR_OTHER, "CCD Scrambled Tracks not supported");
		return -1;
	}

	// Find track number and allocate
	for (i = 0; i < num_toc; i++)
	{
		char sect_name[64];
		int point;

		sprintf(sect_name, "Entry %d", i);


		point = GetIntCCD(&ccd, sect_name, "Point");

		if (point == 0xA1)
		{
			int ses = GetIntCCD(&ccd, sect_name, "Session");

			disc.session[ses-1].fad_start = 150;
			disc.session[ses-1].track_num=GetIntCCD(&ccd, sect_name, "PMin");;
			disc.session[ses-1].track = (track_info_struct *)malloc(disc.session[ses-1].track_num * sizeof(track_info_struct));
			if (disc.session[ses-1].track == NULL)
			{
				filestream_close(fp);
				free(ccd.dict);
				free(disc.session);
				YabSetError(YAB_ERR_MEMORYALLOC, NULL);
				return -1;
			}
			memset(disc.session[ses-1].track, 0, disc.session[ses-1].track_num * sizeof(track_info_struct));
		}
	}

	// Load TOC
	for (i = 0; i < num_toc; i++)
	{
		char sect_name[64];
		int ses, point, adr, control;
		int pmin, psec, pframe, plba;

		sprintf(sect_name, "Entry %d", i);

		ses = GetIntCCD(&ccd, sect_name, "Session");
		point = GetIntCCD(&ccd, sect_name, "Point");
		adr = GetIntCCD(&ccd, sect_name, "ADR");
		control = GetIntCCD(&ccd, sect_name, "Control");
		pmin = GetIntCCD(&ccd, sect_name, "PMin");
		psec = GetIntCCD(&ccd, sect_name, "PSec");
		pframe = GetIntCCD(&ccd, sect_name, "PFrame");
		plba = GetIntCCD(&ccd, sect_name, "PLBA");

		if(point >= 1 && point <= 99)
		{
			track_info_struct *track=&disc.session[ses-1].track[point-1];
			track->ctl_addr = (control << 4) | adr;
			track->fad_start = MSF_TO_FAD(pmin, psec, pframe);
			if (point >= 2)
			   disc.session[ses-1].track[point-2].fad_end = track->fad_start-1;
			track->file_offset = plba*2352;
			track->sector_size = 2352;
			track->fp = fp;
			track->file_size = (track->fad_end+1-track->fad_start)*2352;
			track->file_id = 0;
			track->interleaved_sub = 0;
		}
		else if (point == 0xA2)
		{
			disc.session[ses-1].fad_end = MSF_TO_FAD(pmin, psec, pframe);
			disc.session[ses-1].track[disc.session[ses-1].track_num-1].fad_end = disc.session[ses-1].fad_end;
		}
	}

	filestream_close(iso_file);

	return 0;
}

//////////////////////////////////////////////////////////////////////////////

void BuildTOC()
{
   int i;
   session_info_struct *session=&disc.session[0];

   for (i = 0; i < session->track_num; i++)
   {
      track_info_struct *track=&disc.session[0].track[i];
      isoTOC[i] = (track->ctl_addr << 24) | track->fad_start;
   }

   isoTOC[99] = (isoTOC[0] & 0xFF000000) | 0x010000;
   isoTOC[100] = (isoTOC[session->track_num - 1] & 0xFF000000) | (session->track_num << 16);
   isoTOC[101] = (isoTOC[session->track_num - 1] & 0xFF000000) | session->fad_end;
}

//////////////////////////////////////////////////////////////////////////////

static int ISOCDInit(const char * iso) {
   char header[6];
   const char *ext;
   int ret;
   RFILE *iso_file;
   memset(isoTOC, 0xFF, 0xCC * 2);
   memset(&disc, 0, sizeof(disc));
   iso_cd_status = 0;

   if (!iso)
      return -1;

   if (!(iso_file = filestream_open(iso, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE)))
   {
      YabSetError(YAB_ERR_FILENOTFOUND, (char *)iso);
      return -1;
   }

   filestream_read(iso_file, (void *)header, 6);
   ext = strrchr(iso, '.');
   if (ext == NULL)   /* a name without a dot: an image by its contents */
      ext = "";

   // Figure out what kind of image format we're dealing with
   if (strcasecmp(ext, ".CUE") == 0)
   {
      // It's a BIN/CUE
      imgtype = IMG_BINCUE;
      ret = LoadBinCue(iso, iso_file);
   }
   else if (strcasecmp(ext, ".ZIP") == 0)
   {
      // It's a BIN/CUE
      imgtype = IMG_BINCUE;
      ret = LoadBinCueInZip(iso, iso_file);
   }
   else if (strcasecmp(ext, ".MDS") == 0 && strncmp(header, "MEDIA ", sizeof(header)) == 0)
   {
      // It's a MDS
      imgtype = IMG_MDS;
      ret = LoadMDS(iso, iso_file);
   }
	else if (strcasecmp(ext, ".CCD") == 0)
	{
		// It's a CCD
		imgtype = IMG_CCD;
		ret = LoadCCD(iso, iso_file);
	}
  else if (strcasecmp(ext, ".CHD") == 0)
  {
    // It's a CHD
    imgtype = IMG_CHD;
    ret = LoadCHD(iso, iso_file);
  }
   else
   {
      // Assume it's an ISO file
      imgtype = IMG_ISO;
      ret = LoadISO(iso_file);
   }

   if (ret != 0)
   {
      imgtype = IMG_NONE;

      if (iso_file)
         filestream_close(iso_file);
      iso_file = NULL;
      return -1;
   }

   BuildTOC();
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

track_info_struct *currentTrack = NULL;

static void ISOCDDeInit(void) {
   int i, j, k;
   CHDClose();
   currentTrack = NULL;   // points into the track table freed below
   if (disc.session)
   {
      for (i = 0; i < disc.session_num; i++)
      {
         if (disc.session[i].track)
         {
            for (j = 0; j < disc.session[i].track_num; j++)
            {
               if (disc.session[i].track[j].isZip == 1)
               {
                 if(disc.session[i].track[j].tr != NULL)
                 {
                   if (disc.session[i].track[j].tr->zipBuffer != NULL)
                     free(disc.session[i].track[j].tr->zipBuffer);
                   disc.session[i].track[j].tr->zipBuffer = NULL;
                   if (disc.session[i].track[j].tr->filename != NULL)
                     free(disc.session[i].track[j].tr->filename);
                   disc.session[i].track[j].tr->filename = NULL;
                   free(disc.session[i].track[j].tr);
                 }
                 disc.session[i].track[j].tr = NULL;
               }

               if (disc.session[i].track[j].fp)
               {
                  filestream_close(disc.session[i].track[j].fp);

                  // Make sure we don't close the same file twice
                  for (k = j+1; k < disc.session[i].track_num; k++)
                  {
                     if (disc.session[i].track[j].file_id == disc.session[i].track[k].file_id)
                        disc.session[i].track[k].fp = NULL;
                  }
               }
            }
            free(disc.session[i].track);
         }
      }
      free(disc.session);
      if (disc.zip != NULL)
        disc.zip->close(disc.zip);
      disc.zip = NULL;
      if (disc.endRecord != NULL)
        disc.endRecord = NULL;
   }
}

//////////////////////////////////////////////////////////////////////////////

static int ISOCDGetStatus(void) {
	if (iso_cd_status == 0){
		return disc.session_num > 0 ? 0 : 2;
	}

	return iso_cd_status;
}

static void ISOCDSetStatus(int status){
	iso_cd_status = status;
	return;
}

//////////////////////////////////////////////////////////////////////////////

static s32 ISOCDReadTOC(u32 * TOC) {
   memcpy(TOC, isoTOC, 0xCC * 2);

   return (0xCC * 2);
}

//////////////////////////////////////////////////////////////////////////////

static int ISOCDReadSectorFAD(u32 FAD, void *buffer) {
   int i,j;
   ZipEntry *tr = NULL;
   u8* zipBuffer = NULL;
   int found = 0;
   int offset = 0;
   int hit = 0;
   // bin/cue tracks also hold their pregap (from INDEX 00); other formats start at INDEX 01
   int bincue = (imgtype == IMG_BINCUE);

   assert(disc.session);

   if (IMG_CHD == imgtype) {
     return ISOCDReadSectorFADFromCHD(FAD,buffer);
   }

   memset(buffer, 0, 2448);

   for (i = 0; i < disc.session_num; i++)
   {
      for (j = 0; j < disc.session[i].track_num; j++)
      {
         if (FAD >= (bincue ? disc.session[i].track[j].readfad : disc.session[i].track[j].fad_start) &&
             FAD <= disc.session[i].track[j].fad_end)
         {
            track_info_struct *track = &disc.session[i].track[j];
            hit = 1;
            if ((currentTrack != track) || (currentTrack == NULL)){
              currentTrack = track;
              found = 1;
              if (currentTrack->isZip == 1) {
                if (currentTrack->tr == NULL) {
                  //This should never happen, otherwise we might suffer some delay to deflation during game
                  printf("%s was not defalted!!!\n", currentTrack->filename);
                  return 0;
                }
              }
            }
            tr = currentTrack->tr;
            break;
         }
         if (found == 1) break;
      }
   }

   if (bincue && !hit)
   {
      // A gap no file holds (PREGAP/POSTGAP) or past the lead-out: silence, as the CHD reader
      return FAD >= 150;
   }

   if (currentTrack == NULL)
   {
      CDLOG("Warning: Sector not found in track list\n");
      return 0;
   }
   if ((currentTrack->isZip == 1) && (tr == NULL)) {
     CDLOG("Warning Zip file: Sector not found in track list\n");
     return 0;
   }
   offset = currentTrack->file_offset + (FAD - (bincue ? currentTrack->readfad : currentTrack->fad_start)) * currentTrack->sector_size;
   
   if (currentTrack->isZip != 1) {
      if (offset > currentTrack->file_size) offset = currentTrack->file_size;
      filestream_seek(currentTrack->fp, offset, RETRO_VFS_SEEK_POSITION_START);
   } else {
     if (offset > tr->size) offset = tr->size;
     zipBuffer = &tr->zipBuffer[offset];
   }

   if (currentTrack->sector_size == 2448)
   {
      if (!currentTrack->interleaved_sub)
      {
         if (currentTrack->isZip != 1) {
           filestream_read(currentTrack->fp, buffer, 2448);
         } else {
           int delta = ((tr->size - offset) < 2448)?(tr->size - offset):2448;
           memcpy(buffer, zipBuffer, delta);
           zipBuffer+=delta;
         }
      }
      else
      {
         const u16 deint_offsets[] = {
            0, 66, 125, 191, 100, 50, 150, 175, 8, 33, 58, 83,
            108, 133, 158, 183, 16, 41, 25, 91, 116, 141, 166, 75,
            24, 90, 149, 215, 124, 74, 174, 199, 32, 57, 82, 107,
            132, 157, 182, 207, 40, 65, 49, 115, 140, 165, 190, 99,
            48, 114, 173, 239, 148, 98, 198, 223, 56, 81, 106, 131,
            156, 181, 206, 231, 64, 89, 73, 139, 164, 189, 214, 123,
            72, 138, 197, 263, 172, 122, 222, 247, 80, 105, 130, 155,
            180, 205, 230, 255, 88, 113, 97, 163, 188, 213, 238, 147
         };
         u8 subcode_buffer[96 * 3];
         
         if (currentTrack->isZip != 1) {
            filestream_read(currentTrack->fp, buffer, 2352);

            filestream_read(currentTrack->fp, subcode_buffer, 96);
            filestream_seek(currentTrack->fp, 2352, RETRO_VFS_SEEK_POSITION_CURRENT);
            filestream_read(currentTrack->fp, subcode_buffer + 96, 96);
            filestream_seek(currentTrack->fp, 2352, RETRO_VFS_SEEK_POSITION_CURRENT);
            filestream_read(currentTrack->fp, subcode_buffer + 192, 96);
         } else {
            int delta = ((tr->size - offset) < 2352)?(tr->size - offset):2352;
            memcpy(buffer, zipBuffer, delta);
            zipBuffer+=delta;
            memcpy(&subcode_buffer[0], zipBuffer, 96);
            memcpy(&subcode_buffer[96], zipBuffer, 96);
            memcpy(&subcode_buffer[192], zipBuffer, 96);
            zipBuffer+=96;
         }
         for (i = 0; i < 96; i++)
            ((u8 *)buffer)[2352+i] = subcode_buffer[deint_offsets[i]];
      }
   }
   else if (currentTrack->sector_size == 2352)
   {
      if (currentTrack->isZip != 1) {
        // Generate subcodes here
        filestream_read(currentTrack->fp, buffer, 2352);
      } else {
        int delta = ((tr->size - offset) < 2352)?(tr->size - offset):2352;
        memcpy(buffer, zipBuffer, delta);
        zipBuffer+=delta;
      }
   }
   else if (currentTrack->sector_size == 2048)
   {
      memcpy(buffer, syncHdr, 12);
      if (currentTrack->isZip != 1) {
        filestream_read(currentTrack->fp, (char *)buffer + 0x10, 2048);
      } else {
        int delta = ((tr->size - offset) < 2048)?(tr->size - offset):2048;
        memcpy((char *)buffer + 0x10, zipBuffer, delta);
        zipBuffer+=delta;
      }
   }
	return 1;
}

//////////////////////////////////////////////////////////////////////////////

#define CD_MAX_SECTOR_DATA      (2352)
#define CD_MAX_SUBCODE_DATA     (96)
#define CD_FRAME_SIZE           (CD_MAX_SECTOR_DATA + CD_MAX_SUBCODE_DATA)
#define CD_MAX_TRACKS           (99)    /* AFAIK the theoretical limit */
#define CD_TRACK_PADDING 4

typedef struct ChdInfo_ {
  chd_file *chd;
  core_file * image_file;
  const chd_header * header;
  char * hunk_buffer;
  int current_hunk_id;
} ChdInfo;

ChdInfo * pChdInfo = NULL;

#ifdef HAVE_THREADS
/* Read-ahead: after the emulation thread takes hunk h, a worker decompresses the next
 * AHEAD_HUNKS hunks into slots with a handle of its own, so a stream usually finds its next
 * hunk ready. Only the host's work moves: the bytes are chd_read's, and the CD block's timing
 * doesn't depend on when they arrive. YAB_CHD_AHEAD=0 turns it off. */
#define AHEAD_HUNKS 3
enum { SLOT_FREE, SLOT_BUSY, SLOT_READY };
static struct {
  int on;
  chd_file *chd;
  slock_t *lock;      // guards the slots and want
  scond_t *done;      // a busy slot became ready or free
  struct { char *buf; int hunk; int state; } slot[AHEAD_HUNKS];
  int want;           // the first hunk wanted next; -1 before the first read
  int total;
} ahead;

/* The worker's next job: a wanted hunk no slot holds, and a slot to put it in (a free one,
 * or a ready one outside the window). Called with the lock held. */
static int CHDAheadPick(int *hunk)
{
  int i, j, s;
  if (ahead.want < 0)
    return -1;
  for (i = 0; i < AHEAD_HUNKS; i++) {
    const int k = ahead.want + i;
    if (k >= ahead.total)
      return -1;
    for (j = 0; j < AHEAD_HUNKS && !(ahead.slot[j].state != SLOT_FREE && ahead.slot[j].hunk == k); j++) ;
    if (j < AHEAD_HUNKS)
      continue;
    for (s = 0; s < AHEAD_HUNKS; s++) {
      const int h = ahead.slot[s].hunk;
      if (ahead.slot[s].state == SLOT_FREE ||
          (ahead.slot[s].state == SLOT_READY && (h < ahead.want || h >= ahead.want + AHEAD_HUNKS))) {
        *hunk = k;
        return s;
      }
    }
    return -1;
  }
  return -1;
}

static void CHDAheadThread(void *arg)
{
  (void)arg;
  slock_lock(ahead.lock);
  while (!YabThreadQuitting()) {
    int k, s = CHDAheadPick(&k);
    chd_error err;
    if (s < 0) {
      slock_unlock(ahead.lock);
      YabThreadSleep();
      slock_lock(ahead.lock);
      continue;
    }
    ahead.slot[s].hunk = k;
    ahead.slot[s].state = SLOT_BUSY;
    slock_unlock(ahead.lock);
    err = chd_read(ahead.chd, k, ahead.slot[s].buf);
    slock_lock(ahead.lock);
    ahead.slot[s].state = err == CHDERR_NONE ? SLOT_READY : SLOT_FREE;
    if (err != CHDERR_NONE)
      ahead.slot[s].hunk = -1;
    scond_broadcast(ahead.done);
  }
  slock_unlock(ahead.lock);
}

static void CHDAheadStop(void)
{
  int i;
  if (!ahead.on)
    return;
  YabThreadStop(YAB_THREAD_CD_AHEAD);
  chd_close(ahead.chd);
  for (i = 0; i < AHEAD_HUNKS; i++)
    free(ahead.slot[i].buf);
  scond_free(ahead.done);
  slock_free(ahead.lock);
  memset(&ahead, 0, sizeof(ahead));
}

/* A second handle on the image and the worker; on any failure the reader goes on without */
static void CHDAheadStart(const char *chd_filename)
{
  const char *env = getenv("YAB_CHD_AHEAD");
  int i;
  memset(&ahead, 0, sizeof(ahead));
  if (env && !atoi(env))
    return;
  if (chd_open(chd_filename, CHD_OPEN_READ, NULL, &ahead.chd) != CHDERR_NONE)
    return;
  ahead.lock = slock_new();
  ahead.done = scond_new();
  for (i = 0; i < AHEAD_HUNKS; i++) {
    ahead.slot[i].buf = malloc(pChdInfo->header->hunkbytes);
    ahead.slot[i].hunk = -1;
  }
  ahead.want = -1;
  ahead.total = (int)pChdInfo->header->totalhunks;
  ahead.on = 1;
  for (i = 0; i < AHEAD_HUNKS && ahead.slot[i].buf; i++) ;
  if (!ahead.lock || !ahead.done || i < AHEAD_HUNKS ||
      YabThreadStart(YAB_THREAD_CD_AHEAD, CHDAheadThread, NULL) != 0) {
    chd_close(ahead.chd);
    for (i = 0; i < AHEAD_HUNKS; i++)
      free(ahead.slot[i].buf);
    if (ahead.done)
      scond_free(ahead.done);
    if (ahead.lock)
      slock_free(ahead.lock);
    memset(&ahead, 0, sizeof(ahead));
  }
}

/* The emulation thread: hunk h from a slot into hunk_buffer (the buffers are swapped), after
 * the worker's read of it if one is under way. 0: no slot holds it. */
static int CHDAheadTake(int h)
{
  int i;
  if (!ahead.on)
    return 0;
  slock_lock(ahead.lock);
  for (i = 0; i < AHEAD_HUNKS; i++) {
    if (ahead.slot[i].hunk != h || ahead.slot[i].state == SLOT_FREE)
      continue;
    while (ahead.slot[i].state == SLOT_BUSY)
      scond_wait(ahead.done, ahead.lock);
    if (ahead.slot[i].state == SLOT_READY && ahead.slot[i].hunk == h) {
      char *b = pChdInfo->hunk_buffer;
      pChdInfo->hunk_buffer = ahead.slot[i].buf;
      ahead.slot[i].buf = b;
      ahead.slot[i].state = SLOT_FREE;
      ahead.slot[i].hunk = -1;
      slock_unlock(ahead.lock);
      return 1;
    }
    break;
  }
  slock_unlock(ahead.lock);
  return 0;
}

/* The emulation thread: the hunks from next on are wanted; the slots behind them, or past
 * the window after a seek, are left for reuse */
static void CHDAheadWant(int next)
{
  if (!ahead.on)
    return;
  slock_lock(ahead.lock);
  ahead.want = next;
  slock_unlock(ahead.lock);
  YabThreadWake(YAB_THREAD_CD_AHEAD);
}
#else
static void CHDAheadStop(void) { }
static void CHDAheadStart(const char *chd_filename) { (void)chd_filename; }
static int CHDAheadTake(int h) { (void)h; return 0; }
static void CHDAheadWant(int next) { (void)next; }
#endif

static void CHDClose(void)
{
  if (pChdInfo == NULL)
    return;
  CHDAheadStop();
  if (pChdInfo->chd != NULL)
    chd_close(pChdInfo->chd);
  free(pChdInfo->hunk_buffer);
  free(pChdInfo);
  pChdInfo = NULL;
}

static int LoadCHD(const char *chd_filename, RFILE *iso_file)
{
  int trak_number;
  char track_type[64];
  char track_subtype[64];
  int frame = 0;
  int pregap = 0;
  char pg_type[64];
  char pg_sub_type[64];
  int postgap = 0;

  int meta_outlen = 512 * 1024;
  u8 * buf = malloc(meta_outlen);
  u32 resultlen;
  u32 resulttag;
  u8 resultflags;

  CHDClose();

  pChdInfo = malloc(sizeof(ChdInfo));
  if (buf == NULL || pChdInfo == NULL) {
    free(buf);
    free(pChdInfo);
    pChdInfo = NULL;
    YabSetError(YAB_ERR_MEMORYALLOC, NULL);
    return -1;
  }
  memset(pChdInfo, 0, sizeof(ChdInfo));

  track_info_struct trk[100];
  memset(trk, 0, sizeof(trk));

  int num_tracks = 0;

  chd_error error = chd_open(chd_filename, CHD_OPEN_READ, NULL, &pChdInfo->chd);
  if (error != CHDERR_NONE) {
    pChdInfo->chd = NULL;
    CHDClose();
    free(buf);
    return -1;
  }

  pChdInfo->header = chd_get_header(pChdInfo->chd);
  /* A hunk holds whole frames: the reader takes a frame from one hunk. libchdr
   * checks this only for its CD codecs, so a CHD of plain zlib hunks with CD
   * metadata would otherwise read past the hunk buffer. */
  if (pChdInfo->header->hunkbytes == 0 || pChdInfo->header->hunkbytes % CD_FRAME_SIZE != 0) {
    CHDClose();
    free(buf);
    return -1;
  }

  u32 pos = 150;    // next free FAD on the disc
  u32 chdofs = 0;   // CHD frame where the next track's stored frames begin

  while ( chd_get_metadata(pChdInfo->chd, 0, num_tracks, buf, meta_outlen, &resultlen, &resulttag, &resultflags) == CHDERR_NONE )  {

    int fields;

    /* The metadata is the file's own text: it ends where the file says, each
     * field fits its buffer, the fields up to FRAMES are there, and a disc has
     * at most 99 tracks */
    buf[resultlen < (u32)meta_outlen ? resultlen : (u32)meta_outlen - 1] = 0;
    LOG("track info %s", buf);
    pregap = 0;
    postgap = 0;
    sprintf(pg_type, "NONE");
    switch (resulttag) {
    case CDROM_TRACK_METADATA_TAG:
      fields = sscanf((const char *)buf, "TRACK:%d TYPE:%63s SUBTYPE:%63s FRAMES:%d", &trak_number, track_type, track_subtype, &frame);
      break;
    case CDROM_TRACK_METADATA2_TAG:
      fields = sscanf((const char *)buf, "TRACK:%d TYPE:%63s SUBTYPE:%63s FRAMES:%d PREGAP:%d PGTYPE:%63s PGSUB:%63s POSTGAP:%d",
                      &trak_number, track_type, track_subtype, &frame, &pregap, pg_type, pg_sub_type, &postgap);
      break;
    default:
      fields = 0;
      break;
    }
    if (fields < 4 || num_tracks >= CD_MAX_TRACKS || frame <= 0 || pregap < 0 || postgap < 0) {
      CHDClose();
      free(buf);
      return -1;
    }

    trk[num_tracks].pregap = pregap;
    trk[num_tracks].postgap = postgap;

    trk[num_tracks].frames = frame;
    int padded = (frame + CD_TRACK_PADDING - 1) / CD_TRACK_PADDING;
    trk[num_tracks].extraframes = padded * CD_TRACK_PADDING - frame;

    if (!strcmp(track_type, "MODE1"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2048;
    }
    else if (!strcmp(track_type, "MODE1/2048"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2048;
    }
    else if (!strcmp(track_type, "MODE1_RAW"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2352;
    }
    else if (!strcmp(track_type, "MODE1/2352"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2352;
    }
    else if (!strcmp(track_type, "MODE2"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2336;
    }
    else if (!strcmp(track_type, "MODE2/2336"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2336;
    }
    else if (!strcmp(track_type, "MODE2_FORM1"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2048;
    }
    else if (!strcmp(track_type, "MODE2/2048"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2048;
    }
    else if (!strcmp(track_type, "MODE2_FORM2"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2324;
    }
    else if (!strcmp(track_type, "MODE2/2324"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2324;
    }
    else if (!strcmp(track_type, "MODE2_FORM_MIX"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2336;
    }
    else if (!strcmp(track_type, "MODE2/2336"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2336;
    }
    else if (!strcmp(track_type, "MODE2_RAW"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2352;
    }
    else if (!strcmp(track_type, "MODE2/2352"))
    {
      trk[num_tracks].ctl_addr = 0x41;
      trk[num_tracks].sector_size = 2352;
    }
    else if (!strcmp(track_type, "AUDIO"))
    {
      trk[num_tracks].ctl_addr = 0x01;
      trk[num_tracks].sector_size = 2352;
    }
   
    // The pregap (INDEX 00 to INDEX 01) is stored in the CHD as the track's first frames when
    // PGTYPE starts with 'V' (chdman does this for a cue whose INDEX 00 is in the file); FRAMES
    // then includes it. Otherwise (cue PREGAP command) it is a gap the CHD doesn't hold.
    int pregap_stored = (pg_type[0] == 'V');
    trk[num_tracks].chdfad = pregap_stored ? pos : pos + pregap;  // first FAD held in the CHD
    trk[num_tracks].chdframeofs = chdofs;
    trk[num_tracks].fad_start = pos + pregap;                       // INDEX 01
    trk[num_tracks].fad_end = trk[num_tracks].chdfad + frame - 1;
    pos = trk[num_tracks].chdfad + frame + postgap;
    chdofs += frame + trk[num_tracks].extraframes;  // CHD pads every track to 4 frames
    num_tracks++;
  }
  free(buf);

  if (num_tracks == 0) {
    CHDClose();
    return -1;
  }

  disc.session_num = 1;
  disc.session = malloc(sizeof(session_info_struct) * disc.session_num);
  if (disc.session == NULL)
  {
    YabSetError(YAB_ERR_MEMORYALLOC, NULL);
    CHDClose();
    return -1;
  }
  disc.session[0].fad_start = 150;
  // Lead-out = the first FAD after the last track, as LoadBinCue reports it
  disc.session[0].fad_end = pos;
  disc.session[0].track_num = num_tracks;
  disc.session[0].track = malloc(sizeof(track_info_struct) * disc.session[0].track_num);
  if (disc.session[0].track == NULL)
  {
    YabSetError(YAB_ERR_MEMORYALLOC, NULL);
    free(disc.session);
    disc.session = NULL;
    CHDClose();
    return -1;
  }

  memcpy(disc.session[0].track, trk, num_tracks * sizeof(track_info_struct));

  pChdInfo->hunk_buffer = malloc(pChdInfo->header->hunkbytes);
  if (pChdInfo->hunk_buffer == NULL)
  {
    YabSetError(YAB_ERR_MEMORYALLOC, NULL);
    free(disc.session[0].track);
    free(disc.session);
    disc.session = NULL;
    CHDClose();
    return -1;
  }
  pChdInfo->current_hunk_id = -1;
  CHDAheadStart(chd_filename);

  // libchdr reads the file itself; the stream ISOCDInit opened is not needed (LoadBinCue closes it too)
  filestream_close(iso_file);
  return 0;
}

static int ISOCDReadSectorFADFromCHD(u32 FAD, void *buffer) {
  int i, j;
  track_info_struct *track = NULL;
  u32 chdlba;

  // As the bin/cue path: sectors the image doesn't hold read as zeros, and no subcode
  memset(buffer, 0, 2448);

  for (i = 0; i < disc.session_num && track == NULL; i++)
  {
    for (j = 0; j < disc.session[i].track_num; j++)
    {
      track_info_struct *t = &disc.session[i].track[j];
      if (FAD >= t->chdfad && FAD - t->chdfad < t->frames) {
        track = t;
        break;
      }
    }
  }

  if (track == NULL)
  {
    // A gap the CHD doesn't store (pregap/postgap) or past the lead-out: silence
    return FAD >= 150;
  }

  chdlba = track->chdframeofs + (FAD - track->chdfad);

  int hunkid = (chdlba*CD_FRAME_SIZE) / pChdInfo->header->hunkbytes ;
  int hunk_offset =  (chdlba*CD_FRAME_SIZE) % pChdInfo->header->hunkbytes;

  if (pChdInfo->current_hunk_id != hunkid) {
    if (!CHDAheadTake(hunkid) && chd_read(pChdInfo->chd, hunkid, pChdInfo->hunk_buffer) != CHDERR_NONE) {
      pChdInfo->current_hunk_id = -1;
      CDLOG("Warning: CHD hunk %d unreadable", hunkid);
      return 0;
    }
    pChdInfo->current_hunk_id = hunkid;
    CHDAheadWant(hunkid + 1);
  }

  if (track->ctl_addr == 0x01) {
    for (int i = 0; i < track->sector_size; i += 2) {
      ((char*)buffer)[i] = pChdInfo->hunk_buffer[hunk_offset + i + 1];
      ((char*)buffer)[i+1] = pChdInfo->hunk_buffer[hunk_offset + i];
    }
  }
  else if (track->sector_size == 2048) {
    // Cooked sectors: build the raw layout the CD block expects (data at 0x10), as the bin/cue path does
    memcpy(buffer, syncHdr, 12);
    memcpy((char *)buffer + 0x10, pChdInfo->hunk_buffer + hunk_offset, 2048);
  }
  else {
    memcpy(buffer, pChdInfo->hunk_buffer + hunk_offset, track->sector_size);
  }

  return 1;
}
