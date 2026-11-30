/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2005 Guillaume Duhamel
    Copyright 2006 Theo Berkau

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

/* One log line: formatted in the caller's thread (the render and sound threads
   log too) and handed to the port. A line the same as the last one of its
   thread is counted, not sent: some lines sit on paths that run thousands of
   times a frame. The count goes out before the next different line. */

#include "debug.h"
#include "yui.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if defined(_MSC_VER)
#define DEBUG_TLS __declspec(thread)
#else
#define DEBUG_TLS __thread
#endif

static DEBUG_TLS char last_line[640];
static DEBUG_TLS unsigned long last_repeats;

void DebugPrintf(const char *chip, const char *file, u32 line, const char *format, ...)
{
   char text[512];
   char out[640];
   const char *base = strrchr(file, '/');
   size_t n;
   va_list l;

   if (!base)
      base = strrchr(file, '\\');
   base = base ? base + 1 : file;

   va_start(l, format);
   vsnprintf(text, sizeof(text), format, l);
   va_end(l);
   n = strlen(text);
   while (n && (text[n - 1] == '\n' || text[n - 1] == '\r'))
      text[--n] = '\0';

   snprintf(out, sizeof(out), "%s%s%s:%lu: %s\n", chip, *chip ? " " : "", base,
            (unsigned long)line, text);

   if (!strcmp(out, last_line))
   {
      last_repeats++;
      return;
   }
   if (last_repeats)
   {
      char note[64];
      snprintf(note, sizeof(note), "(the line above repeated %lu more times)\n", last_repeats);
      YuiLogDebug(note);
      last_repeats = 0;
   }
   snprintf(last_line, sizeof(last_line), "%s", out);
   YuiLogDebug(out);
}
