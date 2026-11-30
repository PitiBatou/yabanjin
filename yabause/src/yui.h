/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2004-2005 Guillaume Duhamel
    Copyright 2004-2006 Theo Berkau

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

#ifndef YUI_H
#define YUI_H

#include "cdbase.h"
#include "sh2core.h"
#include "sh2int.h"
#include "scsp.h"
#include "smpc.h"
#include "vdp1.h"
#include "yabause.h"

/* If Yabause encounters any fatal errors, it sends the error text to this function */
void YuiErrorMsg(const char *string);

/* A debug build's log line (debug.c), ending in a newline: to the frontend's
   log at its debug level, or to stderr when it gives none */
void YuiLogDebug(const char *line);

/* Tells the yui to exchange front and back video buffers. */
void YuiSwapBuffers(void);

/* The controllers. YuiInputInit starts them (non-zero fails the start) and
   runs again whenever a controller or a multitap changes; YuiInputDeInit stops
   them. */
int YuiInputInit(void);
void YuiInputDeInit(void);

/* The sound output. The SCSP hands its samples to the port through these:
   YuiAudioInit at start (non-zero fails the start), YuiAudioDeInit at the end,
   YuiAudioChangeVideoFormat when the frame rate changes (50 or 60), and, a few
   times a frame, YuiAudioSpace (how many samples the port takes now) and
   YuiAudioUpdate (that many samples, left and right). */
int YuiAudioInit(void);
void YuiAudioDeInit(void);
int YuiAudioChangeVideoFormat(int vertfreq);
u32 YuiAudioSpace(void);
void YuiAudioUpdate(u32 *leftchanbuffer, u32 *rightchanbuffer, u32 num_samples);

#endif
