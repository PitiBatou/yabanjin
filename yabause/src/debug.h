/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2005-2006 Guillaume Duhamel
    Copyright 2005 Theo Berkau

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

/* Yabause's log lines, in a debug build only. Each reaches the frontend's log
   at its debug level, through the port (YuiLogDebug), as
   "CHIP file.c:line: text". LOG is on with DEBUG (make DEBUG=1). A chip's own
   lines also need that chip's switch (make DEBUG_LOG="cd scsp vdp1 vdp2 smpc").
   A release build has none of them. */

#ifndef DEBUG_H
#define DEBUG_H

#include "core.h"

#if defined(__GNUC__)
#define DEBUG_PRINTF_FORMAT __attribute__((format(printf, 4, 5)))
#else
#define DEBUG_PRINTF_FORMAT
#endif

void DebugPrintf(const char *chip, const char *file, u32 line, const char *format, ...) DEBUG_PRINTF_FORMAT;

#ifdef DEBUG
#define LOG(...) DebugPrintf("", __FILE__, __LINE__, __VA_ARGS__)
#else
#define LOG(...)
#endif

#ifdef CDDEBUG
#define CDLOG(...) DebugPrintf("CD", __FILE__, __LINE__, __VA_ARGS__)
#else
#define CDLOG(...)
#endif

#ifdef SCSP_DEBUG
#define SCSPLOG(...) DebugPrintf("SCSP", __FILE__, __LINE__, __VA_ARGS__)
#else
#define SCSPLOG(...)
#endif

#ifdef VDP1_DEBUG
#define VDP1LOG(...) DebugPrintf("VDP1", __FILE__, __LINE__, __VA_ARGS__)
#else
#define VDP1LOG(...)
#endif

#ifdef VDP2_DEBUG
#define VDP2LOG(...) DebugPrintf("VDP2", __FILE__, __LINE__, __VA_ARGS__)
#else
#define VDP2LOG(...)
#endif

#ifdef SMPC_DEBUG
#define SMPCLOG(...) DebugPrintf("SMPC", __FILE__, __LINE__, __VA_ARGS__)
#else
#define SMPCLOG(...)
#endif

#endif
