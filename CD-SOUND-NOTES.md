# The CD and sound code: state and candidates for rework

What the CD block and the sound side are made of today, what is live and what is dead weight, where
they fall short of the chip (with the evidence found so far), and a proposed order of work. Open bugs
themselves stay in [TODO.md](TODO.md).

## The CD side

| File | Lines | Role | Live in the libretro core |
|---|---|---|---|
| `cs2.c` | 2,259 | The CD block, high level: the register interface, command dispatch and the basic commands, the periodic step, states | yes |
| `cs2drive.c` | 556 | The drive: play, seek, scan, subcode, sector reads, track and FAD conversions, CD audio handed to the SCSP | yes |
| `cs2buffer.c` | 1,027 | Buffers: device connection, filters, selectors, partitions, blocks, the sector data commands | yes |
| `cs2fs.c` | 518 | The file system commands and the ISO 9660 directory reader | yes |
| `cs2mpeg.c` | 458 | The MPEG card commands | yes |
| `cs2_local.h` | 115 | What those files share: register bits, statuses, the report helpers | yes |
| `cd-libretro.c` | 2,206 | Disc images (cue/bin, CHD, ISO) | yes |
| `cdbase.c` | 1,423 | The other frontends' CD interfaces | partly (shared types) |
| `sh7034.c`, `cd_drive.c`, `ygr.c` | 5,821 + 910 + 908 | The CD block at low level (its SH-1 CPU, the drive, the YGR gate array) | **no**: built, never enabled (`use_cd_block_lle` is never set by `libretro.c`); left out of the build (`NO_CD_LLE`), then removed (prune) |

Shortcomings, with what showed them:

- **Timing is a set of local patches, not a model.** A data play waits Mednafen's seek time (e337aaad),
  Pause keeps the pickup, but a CD audio play starts at once, the Seek command takes no time, and
  reads aren't paced as the drive paces them (Waku Waku 7, Discworld's logos, Die Hard Trilogy's
  loading screen in NOTES.md). Every change shifts nearly all the bench's games.
- **The drive's clock lives in two places.** `Cs2Exec` steps the drive by `_periodictiming`
  (40000 = 1x, 20000 = 2x, 50000 = 60 sectors a second, in units of a third of a microsecond), and
  `scsp.c` (`ScspReceiveCDDA`) changes that period from the CD audio buffer's fill: the sound side
  sets the CD drive's speed.
- **CD audio was buffered 1-1.5 s ahead** (75-112 sectors kept): plays, pauses and track changes were
  heard a second late and the drive reported a track ended while its last second was still to come.
  Fixed (3-6 sectors); see NOTES.md for Waku Waku 7.
- **Commands logged**: `YAB_CDLOG=1` prints each command with its frame, in the format of the
  workspace's Mednafen build (`MDFN_CDLOG=1`), so the two can be compared line for line.

Candidates:

1. ~~Drop the low-level CD block from the libretro build~~ done (branch `cleanup`, `NO_CD_LLE`): the
   files stay in the tree; pictures and sound identical on four games, and with `NO_NEW_SCSP`
   pictures identical on the 98-game bench (two games vary between runs of either core).
2. **One drive model**, on Mednafen's (`cdb.cpp`, `Drive_Run`): built (branch `cd-drive`,
   `cs2drive.c`). A state machine (seek start, seek, play, pause, stopping, idle) on the drive's own
   clock (44,100 x 256 Hz, on the SCSP's 60-frame second so CD audio neither drifts nor queues); a
   seek's start (256,000 clocks) and its time from the distance; a sector read in one period and
   handed on in the next; the periodic report after each sector, which ends, repeats or pauses the
   play (and pauses it while the buffer is full, resuming with a seek). The SCSP no longer sets the
   drive's period. Seek is a play that ends at once, Pause ends the play, Stop spins down to
   standby, Read File seeks first and raises EFLS at its end, Initialize CD System ends the play
   and leaves the pickup. The reports' CD-ROM flag follows the sector's kind; CSCT is raised as
   each sector is stored and stays until the game clears it. Checked against Mednafen's command
   log with no input (`cdlag.py`: the play and seek commands matched in order, and their frame
   lag): Rockman X3 215 of 215 in order, mean lag -254 frames (split) -> +0.2; Panzer Dragoon Saga
   -20 -> -5; Discworld -30 -> -8; Die Hard Trilogy -91 -> -47; Fighters Megamix -49 -> -20;
   Waku Waku 7 -43 -> -24. Where the two still part, the game chooses another file (Waku Waku 7,
   Die Hard) or X-Men pauses where Mednafen's doesn't (as before the model).
   The 98-game bench (QEMU) runs every game to its end; against the cleanup build, more black
   or silent seconds where loads now take Mednafen's time, and screens reached at other points
   of the scripted presses (Burning Rangers stops on Data Select; with no input its 30 drive
   commands are Mednafen's, in order, where the split build parts at the 14th). Virtua Fighter 2
   hung under this timing until the 68K's bus was made Mednafen's (d40eff0f).
3. ~~Split `cs2.c` by concern~~ done (branch `cd-split`): the files above; pictures and sound identical
   on seven games (four of them CD-heavy) and X-Men's boot with no input.

## The sound side

| File | Lines | Role | Live |
|---|---|---|---|
| `scsp.c` (2026-11-22: the old model removed, the per-sample model the only one; 3,082 lines) | 7,214 | Four things: the old SCSP model (slot rendering, 70 generated slot functions), d356's "new" SCSP model, the sound CPU pipeline (the 68K and the rendering on a second thread), CD audio mixing; plus the register interface | old model, pipeline, mixing: yes; new model: no (`use_new_scsp = 0` in `libretro.c`) |
| `scspdsp.c` | 991 | The effect DSP: decoded interpreter | yes, on the games listed (or all, by option) |
| `scsp_dsp_a64.c` | 536 | The effect DSP recompiled (AArch64) | yes |
| `scsp_dsp_jit.cpp` | 762 | An x86 DSP recompiler for the new model, on the Play! library (`USE_PLAY_JIT`) | removed with Play! (prune) |
| `m68kmusashi.c`, `m68kcore.c` | 986 + 179 | The 68K (Musashi) and its interface | yes |

The old model's shortcomings, against Mednafen (the reference) and the chip:

- **Rendered once a frame.** The whole frame's samples are made at one point (the frame's last line):
  a key-on, a pitch or level change made during the frame takes effect at the frame's boundary,
  not when the 68K made it (up to 16.7 ms off; drum and voice attacks lose their timing).
- ~~No interpolation between samples~~: merged (165a391d). Waku Waku 7's fight voices stream at
  22 kHz into a 960-sample ring: clicks 2.9 a second -> 0, images above 11 kHz 2.04 % -> 0.45 %
  (Mednafen 0, 0.92 %).
- **Envelopes linear in amplitude**: a note half-way through its decay is at -6 dB, not -48: decays
  and releases ring loud and long. Branch `scsp-decay-db` (f5a155fc), to be judged by ear (Waku
  Waku 7 unchanged: its samples play at full level).
- **Streamed buffers and the frame's rendering**: the slots render a frame at once while the 68K
  writes line by line; branch `scsp-line-render` renders each line as its timer step is taken (no
  measured gain on Waku Waku 7 once interpolated; kept for other streaming games).
- **Noise and zero sources unsupported** (SSCTL: "not yet supported!": the slot only advances).
- **LFOs approximated**; FM (slot modulation) as the old Yabause had it, not checked.
- **Output stage**: no analogue scaling (Mednafen's 27/32); the mix is 1.2x Mednafen's level.
- **The effect DSP only in this model by an add-on** (7a6ef848): slots with an input level rendered
  twice (direct and to the DSP), the DSP once a sample after.

Candidates:

1. **Split `scsp.c`** into the register interface, the old model's rendering, the pipeline, CD audio,
   and the new model (if kept). No behaviour change; first, as everything else touches it.
2. ~~Decide the new model's fate~~: switched on, it plays silence in our build (the recompiler's
   frame loop never clocks it); left out of the build (`NO_NEW_SCSP`), its code in `scspnew.c` and
   `scspnew.h` (branch `scsp-split`; `scsp.c` 7,241 -> 5,984 lines, pictures and sound identical on
   seven games). YabaSanshiro 1.20.55 runs this model by default in its libretro core, brought to
   bit agreement with a port of Mednafen's SCSP ("scsp3" in its comments): the candidate for 3.
   Ported (branch `scsp-new`): `scspnew.c` is YabaSanshiro's model without its high-quality
   output, running our effect DSP; `ScspExec` makes each line's samples (on the sound thread
   with the pipeline), so the recompiler runs it too. `YAB_NEW_SCSP=1` switches it on. Measured:
   - Alone (32 slots keyed on, ARC-S): 3.2 ms a frame at 1.104 GHz, 2.2 ms at 1.8 GHz.
   - In games, frame time at 1.104 GHz (old -> per-sample): Grandia 9.84 -> 10.59 ms, Burning
     Rangers 7.45 -> 8.21, Waku Waku 7 4.54 -> 5.49, Fighters Megamix 6.53 -> 8.14 (the main
     thread waits for the sound thread at each SH-2 access to the SCSP).
   - Waku Waku 7's BIOS chime: RMS per second 2490-4802 against Mednafen's 2165-4151 (the old
     model 4758-7947).
   - Left: a constant offset in silence (-5 in Waku Waku 7, about -16 in Grandia; Mednafen 0);
     Grandia's DSP music quieter than the old model's (575-1050 against 1063-1631 RMS), not yet
     checked against Mednafen; all 32 slots computed even when silent (a saving to take).
   - With the DSP running in every game (the old model runs it in four), Fighters Megamix's
     sound never started: its clock change resets the SCSP, our reset left the DSP's program,
     and the program (RBP back at 0) wrote its ring buffer over the driver loaded next. The
     reset now clears the DSP for either model (48bbb75b); the SCSP's DMA, which only raised
     its interrupt, moves the words as Mednafen's (283a40b7).
   - The effect DSP is the same in both models: the per-sample one calls it through dsp_inf,
     the recompiler (scsp_dsp_a64.c) included; Grandia's sound identical with it on and off.
   - Volumes cached per slot from DISDL/DIPAN/EFSDL/EFPAN: all slots playing 3.86 -> 3.61 ms a
     frame at 1.104 GHz, all silent 2.05 -> 1.78.
   - The 98-game bench with the per-sample model flagged seven games; each now checked against
     Mednafen. The effect DSP took four fixes, all three paths (interpreter, fast interpreter,
     recompiler), the old model's mix too: the CD inputs (EXTS) enter 8 bits up (adf2a625; VF2's
     fight music, sent through the DSP, was 256 times too quiet); the accumulator is 26 bits,
     saturated by the shifter, where Yabause wrapped at 24 (c273aba6; Deep Fear's reverb latched
     at full scale); ADRS is a signed 12-bit offset and MIXS wraps at 20 bits (c273aba6); all 32
     MADRS registers reach it, the second 16 having been taken for a mirror, and TEMP/MEMS/MIXS/
     EFREG are the DSP's own from the CPUs (961cbd08; Deep Fear's reverb taps). The workspace's
     `scspdspmdfn.sh` runs Mednafen's step loop beside ours on random programs: no difference
     left. The per-sample output takes DAC18B (two bits up, wrapping) and Mednafen's 27/32
     output level (9abfb138; VF2 and Megamix had been 4 times too quiet).
   - Measured against Mednafen after these: VF2's fight 2,500-3,000 RMS (Mednafen 2,400-3,500),
     Virtua Cop 1,600-1,800 (1,600-1,800), Deep Fear 463 at its first effect (463), Megamix,
     VF Kids and Baku Baku in Mednafen's range. The old model is 1.6-1.7 times louder than
     Mednafen in these, so the bench's "quieter" against it is the per-sample model being right.
3. **The rewrite** (TODO.md, Next: adopt the two rewrites): the SCSP on Mednafen's (`scsp.inc`, GPL-2.0-or-later):
   per-sample slots with interpolation, exponential envelopes, exact LFOs and FM, the DSP in place,
   the 68K run against the samples it makes. Cost to be measured: Mednafen runs the chip per sample;
   on the A55 that has to fit beside the SH-2s, on the sound thread. The interim steps above
   (interpolation, the decay curve, rendering at the lines key-ons happen) can each go in alone.
4. The x86 DSP recompiler (`scsp_dsp_jit.cpp`) serves only the new model: removed with it, or ported
   to the old model's DSP state if an x86-64 build wants one (`scsp_dsp_a64.c`'s structure, with
   x86 encodings).

## Order proposed

1. CD: the drive model on Mednafen's (fixes the most open bugs: Waku Waku 7, Discworld, Die Hard
   Trilogy), with the command log as the check.
2. Sound: split `scsp.c`; then interpolation and the decay curve once heard; then key-on timing within
   the frame; the rewrite last, behind a core option until it matches.
3. Housekeeping: drop the low-level CD block and (or) the new SCSP model from the libretro build.
