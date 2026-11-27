# Yabanjin: to do

One line per item; the findings and numbers behind each are in [NOTES.md](NOTES.md), under the same
section. The bench and the test games are in the workspace (`workbench/saturn`, `saturn/games/`,
`saturn/TEST-GAMES.md`).

## Next, in order (Bap, 2026-11-28)

1. **Burning Rangers** (NOTES.md, Speed, "from Bap's recording"): branch `br-speed` takes the
   recording's slowest stretches from 23.6 to 14.8 ms a frame at 1.104 GHz (a page whose writes
   took its protection stays without it; half the main thread went to the code the game
   rewrites). To merge after a card core on a retrained profile and Bap's play test. Left: the
   two pages' blocks still compare their source on every entry (7 %), MAC.L and MAC.W as C calls
   (4 %), the VDP1 timing model's walk (8.5 %); the x86-64 build's eight pictures that differ
   from the ARM64 build's in the recording. Over HDMI it stalls twice as often: RikuGame's side
   (workspace CLAUDE.md, a cheaper HDMI picture).
2. **SCU DSP recompiler, step 5** ([DSP-JIT.md](DSP-JIT.md), "Not done").
3. **ST-V's EEPROM kept as the game's save** (high scores and settings now reset at each start).
4. **Windows:** a MinGW-w64 `.dll` on the interpreter first, then the x86-64 recompiler with Win64's
   calling convention (PORTS.md).
5. **The prune, across the whole code base** (by a Fable agent; Bap, 2026-11-28): everything no
   build of ours compiles or calls goes, starting with the 32-bit ARM and x86 recompiler backends
   (`assem_arm.c`, `assem_x86.c` and their linkage, and their branches in `sh2_dynarec.c`); then dead
   files, functions, options and platform code throughout `yabause/src`, debug switches and `#if 0`
   blocks, and the bundled libraries' unused parts (libretro-common, libchdr's). Kept: the SH-2
   interpreter (the recompilers' reference, Windows' first core, the fallback where a recompiler
   can't run), what the bench and its tools use (handover's interfaces, `DEV=1`'s session log and
   crash log), and the ARC-S, Android and x86-64 builds. Each step: the three builds link, and the 98
   games give the same pictures and sound (`--pc` with `SATBENCH_PC_REV=1`, then QEMU).

Parked (Bap): **Marvel vs. SF in play** (NOTES.md, Speed): 59.9 fps from Bap's state; left, the
per-sample sound work on the main thread, 1.5 ms a frame (its driver raises main CPU interrupts from
the sound side, which turn the pipeline off; the split, branch `scsp-split` in `arcs-backup/yabanjin-branches-2026-11-28.bundle`, is exact but slower).

## The second review's leftovers

- **The SH-2's idle skipping:** five games change for no reason found (Virtual Hydlide's wait for
  the SMPC's status flag first; NiGHTS, Astal, Wipeout, Soviet Strike).
- **Timing sensitivity:** the 16 games the tiny slices move, each against Mednafen frame by frame
  at that scene. The interpreter's own faults (Astal and Soviet Strike black from the start) only
  if it is ever needed.
- **YabauseUT:** the SCU DSP's PC after END (a read one short); its speed against the HBlank timer
  (0.3 %); the VDP1 and VDP2 sections' pictures against Mednafen's and Ymir's; the CD block's own
  tests (they need the full disc, with its Mode 2 track and CD audio).
- **The 68000's idle skip:** a counter the skip steps (NiGHTS' 0x7864) drifts a step now and then;
  nothing in the 98 games reads it.

## Games, open

- **Left open by the review** (NOTES.md, Done, the review): VDP2 colour calculation left on at ratio 0
  (Steamgear Mash, The Lost World, Saturn Bomberman's sprites a step off), colour RAM mode 1 in high
  resolution, extended colour calculation, Soukyuu Gurentai +1.6 % with the colour offset after
  colour calculation (cause not established); VDP1 end codes on texels a shrink skips, a 64- or
  128-colour dot of 0 with a colour bank of 0 (written on the chip), the filling dots of slanted
  Gouraud lines, mode 5 (the references differ); SCSP KYONEX taken a line at a time (the chip: the
  next sample), key off's envelope step, slots 26-31 a sample late, SBCTL on an ended waveform,
  noise with SDIR, addresses past 512 KB, FM beside a reverse loop; the SCU DSP's differences left
  by choice (its commit lists them); the 68000's address errors.
- **Theme Park:** its intro movie cut short (Mednafen plays it; Mednafen emulates the SH-2 cache for
  it).
- **refcheck's flags to look at:** Gex (Mednafen reads two files near frame 4100, the run none) and
  Soukyuu Gurentai (near 2500); by eye against `mdfn-bench.sh`'s pictures.
- **Dark Savior's data-array stand-in** (`libretro.c`, `data_array_standin`): the last per-game
  entry; its map scan reads the SH-2 cache's data array (Mednafen emulates the cache).
- **Assault Suit Leynos 2:** later missions unchecked; Ymir's notes have a VDP2 fix for sprite data
  with the 0x8000 value.
- **Exhumed's other releases** (Powerslave, the Japanese one): unchecked.
- **Drive model's bench flags:** a few more silent or black seconds in nine games; check against
  Mednafen. Then recheck what CD timing touched: Discworld's studio logos (shorter than Mednafen's),
  Die Hard Trilogy's loading screen, Waku Waku 7's select music over the voice, loads in play.
- **Waku Waku 7:** shadows flicker at a fight's start (the game alternates frames; the device's
  pacing breaks it); its voices brighter than Beetle Saturn's (recheck).
- **Recompiler, a store over code later in the same block:** the block runs the old instruction until
  it leaves the block (4 of the 5 sh2fuzz differences left after the checks' fixes, NOTES.md). A loop
  that rewrites itself inside one block would run stale code; no test game shows it.
- **An invalid opcode or a branch in a delay slot** raises the slot illegal instruction exception on
  the chip (vector 6, the branch's target stacked: SH7604 hardware manual 4.5.3); neither core does
  (the fifth sh2fuzz difference).
- **Recompiler, smaller:** the first pass reads the previous block's length when it decides whether a
  literal lies inside the block (its effect cancelled by drc-rjump-stale-target, the root left);
  `ds_assemble_entry`'s assertion `internal_branch(ba[i]+2)` fired in debug builds before the fixes,
  not rechecked since; a conditional delayed branch followed at once by a branch is handled only when
  not taken.
- **X-Men vs. SF:** a dark strip on Ryu's stage during a super.
- **Marvel vs. SF:** colours wrong when the intro is skipped (seen once).
- **Sound against Mednafen and by ear** (NOTES.md, Sound): Burning Rangers' busy scenes, Dragon Force
  II's dialogue level; Final Fight Revenge's and Panzer Dragoon Saga's levels; a constant offset in
  silence (-5 to -16), not rechecked since the effect DSP was made Mednafen's.
- **Checks in play:** a second pad joining mid-game (ports 2-4), Waku Waku 7's cache, Grandia's end of
  disc 1, Baku Baku's Movie Viewer, a Dragon Force II 100 vs 100 battle, Clockwork Knight 2 past its
  FMVs.
- **Known, no game affected:** Titan's fast compositor sorts layers by the frame's priorities, not the
  line's; colour RAM's mode 0 mirror; the recompiler's interrupt after LDC to SR; the SH-2 DMA's write
  notice too long (a cost only); the PC build's interpreter stops in Resident Evil.

## Speed, open

- Moved rows on every NBG (`vdp2-zoom-frac-all`, cd19ba5e, on the zoom fix): the same reuse for
  unzoomed NBG0 and NBG1 and for NBG2 and NBG3. On the device -1.5 % at best (Dino Island), Marvel
  vs. SF +0.3 %: the copy runs on one thread before the band workers draw. Parked; worth another
  look if the copy moves to the workers.
- The band workers' losses (Duke Nukem 3D, Quake +1.5-1.8 %, Radiant Silvergun +2.6 %): the
  emulation thread's waits for the sound thread with seven busy threads (NOTES.md, Done, Speed:
  the banded renderer).
- The decoder kept to reachable addresses: blocks decode past unconditional branches into literal
  pools, which `keep_as_code`, the delay-slot scan and the illegal-opcode checks each patch.
- `retro_serialize_size` runs a whole save to learn the size, and `retro_serialize` saves into a
  buffer of its own and copies it: a cost with rewind or run-ahead only.
- `Vdp2HBlankOUT` copies all of VDP2's registers every line; a copy only after a write changed them.
- The 68K: upstream Musashi's 68000 fixes since our 3.4 (STOP and interrupts, prefetch, cycle counts
  of shifts, MUL, PEA and TRAP, address errors, reset), by hand with credit, checked by the 98
  games' sound under QEMU. Moira (MIT, C++, vAmiga's core) parked: the 68K costs 0.2 ms a frame,
  and its bus-exact timing would matter only with the 68K and the SCSP sharing sound RAM modelled.
- Panzer Dragoon Saga's rotation layer split across threads; Radiant Silvergun's HBlank capture.
- Fast forward with the frames diatom hides left undrawn (NOTES.md, Speed): its speed in play at 4x
  (diatom's 4d36e6a, on the card, no longer stays at 0.50x after a stall; what stalled one hidden
  frame in Burning Rangers for 79.7 ms is not known); a woven interlaced screen is still drawn in
  full (Virtua Fighter 2, Fighting Vipers: Bob skips its hidden fields).
- Heat: the RK3566 near 70 C after half an hour; its trip points are plastron's.
- The code buffer at 32 MB: X-Men vs. SF 1 % faster in a plain build, 16 MB more RAM where a game
  fills it; to time in the PGO+LTO build and weigh against the memory (NOTES.md, Speed).

## Play, open

- A core kept loaded between games: memory across Saturn, PlayStation and FBNeo; the bench's `pairs`
  on the device.
- Saves (internal backup RAM and the cartridge's) across a reboot and a core update.
- Other controllers: 3D Control Pad analog, light guns, mouse.
- PAL: a few PAL-only discs in the test set.
- Fast forward: the 14 timing games paced at 60 a second as in play (handover's `REALTIME=1`) against
  unpaced runs (the bench's usual, as fast forward runs them), pictures compared; Duke Nukem 3D and
  Quake first, whose pictures on the device differ from QEMU's (with every core). By the code
  nothing in the emulation follows host time but the SMPC's clock (discs read synchronously, every
  frame emulated in full).
- **ST-V** (NOTES.md, Done): the EEPROM kept as the game's save (high scores and settings reset at
  each start); Critter Crusher's hammer; Groove on Fight's static, against Mednafen; the 315-5881
  and 315-5838 chips (Final Fight Revenge, Astra SuperStars, Decathlete, Steep Slope Sliders) and
  the sets Mednafen marks as not working; the two split clones (a merged set, or the parent's zip
  read).
- The x86-64 recompiler as the default build on Linux (PORTS.md).
- Android: executable memory through a dual mapping for devices that refuse RWX, the scheduler
  call's guard, the bench's games on a device (PORTS.md).
- Offer upstream what applies to elderica's branch.
- Games outside the test set, from Mednafen's, Ymir's and YabaSanshiro's notes (NOTES.md, Games
  outside the test set, and Candidates).

## Done

What each release changed is in [YABANJIN.md](YABANJIN.md), "Our changes"; the findings in NOTES.md.

- **On `experimental` since 0.5.2:** the 6Player with Auto from the disc's header (2e9ffe2c); the
  x86-64 recompiler (PORTS.md); the frames a frontend hides left undrawn (03f56d07); SLEEP's flags
  (4ebcccd9).
- **0.5.2 (f4fb31ae, 2026-11-27):** the second review: the CD block's file scope (4beaea0e), SCU
  DMA addresses and byte copies (04141142), the 68000's idle skip exact (6751d04d), the interpreter
  in tenth-line slices in recompiler builds (d4109aff); VDP1's registers start at zero (dd112817); a
  state load no longer hands the CD block time ahead (f4fb31ae); ST-V.
- **0.5.1 (dd4475c3, 2026-11-26):** the review: six chips against Mednafen and Ymir, 56 fixes; the
  ARC-S build tuned for the Cortex-A55; core options tidied.
- **0.5.0 (048a1dc1, 2026-11-25):** the first release: the hard fork (libretro only, pruned); the
  CD drive and the per-sample SCSP on Mednafen's models; the SCU and SCSP DSP recompilers; every
  VDP1 list timed; the banded renderer; PGO+LTO; saves written as they change; the `.m3u` reader;
  the Android build; the games in NOTES.md, Done.
