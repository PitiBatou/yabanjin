# Yabanjin: to do

One line per item; the findings and numbers behind each are in [NOTES.md](NOTES.md), under the same
section. The workspace's `saturn/RECORDS.md` and `saturn/TEST-GAMES.md` keep the longer story; the bench and the
test games are in its workspace (`workbench/saturn`, `saturn/games/`).

## Next, in order

1. **The second review** (below): item 1, the shortcuts switched off, running on 0.5.1 since
   2026-11-26.
2. **Burning Rangers' back view in the hangar** (Bap's slot 1 state, 2026-11-26; NOTES.md, Speed):
   turned to the back of the hangar the camera costs about 35 % more than the other way (18.0 against
   13.3 ms a frame at 1.104 GHz, 0.5.0 and 0.5.1 alike), half of it the handling of the code the game
   rewrites (invalidate_blocks and verify_code's compares, a quarter of the main thread); with the
   chip throttled at 70 C the frame is missed and the sound runs dry. The rewrite handling first,
   then a PGO profile that includes this state (the bench's run never reaches the hangar).
3. **Marvel vs. SF in play** (NOTES.md, Speed: in play, 2026-11-23). Marvel's
   sound runs exact on the main thread (3.5 ms a frame): it raises main CPU interrupts from the
   sound side continually, which turn the pipeline off. The fix: a pipeline that keeps the 68K
   and the timers exact on the emulation thread and moves only the sample synthesis to the thread,
   one line behind: built (branch `scsp-split`), exact, but slower in Marvel (its driver polls the
   monitor every line). Profiled since: in Marvel the 68K (about 1.0 ms a frame, polling) and the
   per-sample work for 32 slots of which 3 sound (1.5 ms after the silent-slot skip) are what is
   left; the split's stepping on both sides would gain little (NOTES.md). The 68K's poll loop is
   now skipped (0c4cb6db, 1 ms a frame), and a block the recompiler threw away every other frame is
   compiled once (0eb31326): Marvel's scene from Bap's state at 59.9 fps (NOTES.md, Speed). Left there: the per-sample work, 1.5 ms.
4. **SCU DSP recompiler, step 5** ([DSP-JIT.md](DSP-JIT.md)).
5. **ST-V:** the merge, after Bap's test (Play, open).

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
  pacing breaks it); its voices brighter than Beetle Saturn's (recheck with the per-sample model).
- **Burning Rangers:** its game speed in mission 1's hangar is near Mednafen's now (29.7 new pictures
  a second against 31.2; NOTES.md, Games). Its main thread there (11.8 ms a frame at 1.104 GHz): the
  sound queue's drains 12 % (the emulation thread waits while the sound thread runs an entry),
  recompiled code 21 %, a timed list drawn at its end on the emulation thread (Vdp1TimeFinish, 6 %
  before 94d0a1f5).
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
- **By ear with the per-sample model:** Burning Rangers' busy scenes, Dragon Force II's dialogue level.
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
- **The NTSC look's cost (RikuGame's side, diatom's `src/rikugame_ntsc.c`):** blargg's filter runs
  on the emulation thread inside the frame, about 33 instructions an output pixel: 4.7 M a 320x224
  Saturn frame, 5.6 M at 352x240; 704x480 would take 17.7 M, so the hi-res modes stay unfiltered.
  Branch `ntsc-speed` (diatom, Fable): a kernel of our own, four pixels at a time (NEON on the
  ARC-S), the tables repacked to 32-bit entries, the frame filtered straight into diatom's buffer,
  bit for bit as blargg's (`make check-ntsc`); about 2.5 times fewer instructions expected. Then:
  its timing on the device, and whether the Saturn's hi-res modes take the filter (Bap's call).
- SCU DSP recompiler, step 5 ([DSP-JIT.md](DSP-JIT.md)).
- The band workers' losses (Duke Nukem 3D, Quake +1.5-1.8 %, Radiant Silvergun +2.6 %): the
  emulation thread's waits for the sound thread with seven busy threads (NOTES.md, Speed).
- The decoder kept to reachable addresses (the review's robustness item).
- The 68K: upstream Musashi's 68000 fixes since our 3.4 (STOP and interrupts, prefetch, cycle counts
  of shifts, MUL, PEA and TRAP, address errors, reset), by hand with credit, checked by the 98
  games' sound under QEMU. Moira (MIT, C++, vAmiga's core) parked: the 68K costs 0.2 ms a frame,
  and its bus-exact timing would matter only with the 68K and the SCSP sharing sound RAM modelled.
- Panzer Dragoon Saga's rotation layer split across threads; Radiant Silvergun's HBlank capture.
- Fast forward: frameskip 'auto' in TortOS's Saturn profile.
- Heat: the RK3566 near 70 C after half an hour (a plastron decision, Bap).
- The code buffer at 32 MB: X-Men vs. SF 1 % faster in a plain build, 16 MB more RAM where a game
  fills it; to time in the PGO+LTO build and weigh against the memory (NOTES.md, Speed).
- Duke Nukem 3D and Quake: the device's pictures differ from QEMU's, the same with every core.

## Play, open

- A core kept loaded between games: memory across Saturn, PlayStation and FBNeo; the bench's `pairs`
  on the device.
- Disc swapping through an `.m3u` (Panzer Dragoon Saga, Deep Fear).
- Saves across a reboot and a core update.
- Other controllers: 3D Control Pad analog, light guns, mouse.
- Multitap: today two core options (`yabanjin_multitap_port1` and `_port2`, off by default: 2
  players; port 1's on gives players 1-6 on port 1 and 7 on port 2), no detection, and RikuGame's
  Saturn profile sets neither. Every disc lists its peripherals in its boot header (16 characters
  at 0x50; `T` is the 6Player, as Ymir's `saturn_header.cpp` reads it): an Auto value would put the
  multitap on port 1 for those discs only, no game list. Also: one multitap alone keeps the
  previous player count (`PERLIBRETROInit` sets it only for none or both).
- PAL: a few PAL-only discs in the test set.
- Fast forward: the 14 timing games paced at 60 a second as in play (handover's `REALTIME=1`) against
  unpaced runs (the bench's usual, as fast forward runs them), pictures compared; Duke Nukem 3D and
  Quake first, whose device pictures differ from QEMU's. By the code nothing in the emulation follows
  host time but the SMPC's clock (discs read synchronously, every frame emulated in full).
- ST-V, Sega's arcade Saturn (Bap, 2026-11-25; after the review's merges). Model: Mednafen 1.32.1
  (GPL-2.0-or-later, ported with credit). The sets: `~/Developer/saturn/stv`, 51 MAME-format zips
  and `stvbios.zip` (every region's BIOS). Against Mednafen's table (`ss/db.cpp`'s `STVGI`, by file
  name and size): 33 work there (Baku Baku, Columns '97, Cotton 2, Cotton Boomerang, Critter
  Crusher, Danchi de Hanafuda and de Quiz, Die Hard Arcade, Ejihon Tantei, Funky Head Boxers, Find
  Love, Golden Axe The Duel, Guardian Force, Groove on Fight, Hanagumi Taisen Columns, Intro Don Don,
  Maru-Chan de Goo, Mausuke, Othello Shiyouyo, Pebble Beach, Purikura, Puyo Puyo Sun, Radiant
  Silvergun (its own handling), Sando-R, SanJeon SuJeon, Sea Bass Fishing, Shanghai, Shienryu,
  Soukyu Gurentai, both Treasure Hunts, Winter Heat, Zen Nippon Pro-Wrestling); 4 need the 315-5881
  or 315-5838 chip (Astra SuperStars, Final Fight Revenge, Steep Slope Sliders, Decathlete); 10 are
  marked broken there (extra sound board, mahjong panels and the like); 2 are split clones without
  their parent's files (dnmtdeka, decathlto: a merged set, or the loader reading the parent's zip);
  znpwfvt is not in the table. The port, by Mednafen's pieces:
  - the table (`STVGI`: area, controls, chip, ROM layout) and its lookup from the zip's files;
  - loading a zip (junzip.c is in the tree), each file placed by the layout (byte, 16-bit LE or BE);
  - the cartridge ROM at 0x02000000-0x04FFFFFF (`cart/stv.cpp`), with Radiant Silvergun's counter
    at 0x04FFFFFC;
  - the I/O board (`stvio.cpp`): 0x00400000-0x0040007F (coins, Start, Test, Service, 3 or 6
    buttons), the 93C46 EEPROM kept as the game's save, the pads as SMPC external devices, reset
    before the SMPC's, input each frame;
  - the BIOS by area: `epr-20091.ic8` (Japan), `epr-17952a.ic8` (North America), `epr-17954a.ic8`
    (Europe), from the system folder or `stvbios.zip`;
  - the 68000's ST-V sound mapping (`sound.cpp`, `TA_STV`);
  - no CD block, and nothing in `libretro.c` assuming a disc (product codes, region, disc control).
  Mednafen runs ST-V games with its full SH-2 cache model and a VDP1 slowdown: Yabanjin has no cache
  model, so a game that leans on the cache shows it first. RikuGame's side: a shelf or a place under
  Arcade, names, coin, Test and Service buttons, the EEPROM as the save.
  Built on branch `stv` (the table as Mednafen compiles it with the head CRC for sets that share a
  first file name, the cabinet's controls, the EEPROM's lines, vertical cabinets turned): on the
  ARC-S Baku Baku, Critter Crusher, Find Love, Radiant Silvergun, Shienryu and Die Hard Arcade run.
  Before the merge: Bap's test (TortOS needs a shelf row with its own button map: without it the
  ARC-S's C and Z are Test and Service), smpc.c back to CRLF, Critter Crusher's hammer, the EEPROM
  kept as the save, Groove on Fight's static against Mednafen.
- A Windows `.dll` (MinGW-w64) for Bap to test.
- Core options (parked, Bap): SH2 Time Slice changes nothing with the recompiler (hide it where
  `SH2_DYNAREC` is, as SH2 Core); Number of Threads' 8, 16 and 32 act as one (5 priority threads,
  6 layers: offer 1, 2, 4); Render Thread Priority's text names the Miyoo Mini. Then a new Android
  build (the tablet's is `android` 88d72811, before the rename, with the Sound DSP option).
- The rest of the prune: debug switches and `#if 0` blocks in the built files; the bundled libraries'
  unused parts.
- Offer upstream what applies to elderica's branch.
- The x86-64 recompiler (branch `x64`, parked).
- Games outside the test set, from Mednafen's, Ymir's and YabaSanshiro's notes (NOTES.md, Bigger
  steps and Candidates).

## The second review: whole-system benches (Bap, 2026-11-26)

The first review checked each chip alone; these look at what lies between them. In this order:
1. **Shortcuts switched off:** the 98 games with each speed shortcut off in turn (`YAB_LNKEEP`,
   `YAB_EXACTSKIP`, `YAB_SPRREUSE`, `YAB_VDP1_LAZY`, the SH-2's and the 68000's idle skipping, the
   sound thread) against the default; any picture or sound difference is a shortcut changing what
   a game does (the scroll fractions' cost was one). About 35 minutes under QEMU a switch. Run on
   0.5.1 with quad reuse, both DSP recompilers and the video threads as well; pictures dot for dot,
   sound by handover's hash of each second (the workspace's `soundcmp.py`).
2. **Timing sensitivity:** the 98 games with the two SH-2s taking turns at every cycle check
   (`YAB_DRC_TINY`) and on the interpreter; a game whose pictures move depends on timing between
   chips, and gets compared with Mednafen frame by frame at that scene.
3. **YabauseUT:** the Yabause project's test disc (about 16,700 lines run on the Saturn: SCU DMA,
   interrupts and timers, the CD block, SCSP, SMPC, the SH-2's on-chip parts, the slave, VDP1, VDP2,
   cartridges), pruned from this tree, a copy in `saturn/out/yaba-x86/yabauseut`. Needs an SH-2
   cross-compiler and its iapetus library; its expected values are its author's, checked against
   Mednafen and Ymir before they are believed. Then the differential method on the parts it
   covers that no harness has: SCU DMA and the interrupt controller, the CD block's commands.
4. **Raster effects:** the games seen rewriting VDP2 registers inside the picture (Albert Odyssey,
   Baku Baku, Batsugun, Daytona CCE, Resident Evil, Need for Speed, Sega Rally, World Series
   Baseball) against Mednafen's pictures at those scenes, to see which show it.
5. **Where the references disagree:** a real Saturn booting a test disc made from the open
   questions (the review's list), or MiSTer's RTL under Verilator as a fourth opinion.

## Done

- **2026-11-25/26: 0.5.1, the review** (NOTES.md, Done). Six chips against Mednafen and Ymir: 56
  fixes in 14 commits by kind (the SH-2 20, VDP2 18, VDP1 7, the SCSP 9, the 68000 and the SCU DSP
  one each), with the recompiler's stress modes; the colour offset after colour calculation, VDP1's
  texture steps and the zoomed scroll fractions reworked to cost nothing (Daytona CCE -12.3 %,
  Virtua Fighter 2 -3.4 %, Fighting Vipers -3.7 %); the build tuned for the A55. The SH-2 check's
  history rewritten by kind (the design notes artifact, Part 4); the write-up of the whole review is
  its Part 5. Before it, 0.5.0 tagged and on the card with RikuGame's Saturn shelf (arcs-2026-11-25).
- **2026-11-24 (day):** Burning Rangers' hangar at the game's speed: the VDP1 timing model reads
  coordinates as the chip does (523dda8a; the hangar 17.35 -> 13.05 ms a frame at 1.104 GHz), its
  self-modifying code invalidates block by block (ad82ce92; 12.99 -> 11.78), the timing journal's
  scan stops early (94d0a1f5). The band renderer merged with three workers by default (fed264d5;
  the twelve timing games -4.3 %). Stores of unchanged values (e14598e9; Marvel vs. SF -1.7 %).
  Parked: `reprotect` (X-Men +37 %), the data-word limit at 4,096, band workers niced or idle.
- **2026-11-24 (night):** the sprite layer's reuse compares what the layer is drawn with
  (51935747): Need for Speed's and Virtua Cop's loading screens drawn, as Mednafen and the band
  workers draw them.
- **2026-11-24 (night):** Burning Rangers' fires (NOTES.md, Games): VDP1 coordinates as 13 bits
  (98aca03e), 32-bit framebuffer reads (9ccf99cc), the VBlank erase before the frame change's list
  (974a700a); the 98 games' pictures as before but Madden NFL 97, whose logo now flies in as in
  Mednafen. A streamed play leaves the disc LED off (20900cb0: Street Fighter Zero 3's fight music).
- **2026-11-24:** a jump into a delay slot assembles the slot itself (56451561, inherited from
  Yabause): Assault Suit Leynos 2's mech walks in mission 1; the 98 games' pictures as the card's
  0eb31326 (VF2 varies as always). The disc drive's activity as LED 1 (4586938a): seeks and data
  reads, CD audio leaving it off; no read-error light (Bap: dumps are expected to be good), no load
  percentage (a game never says how much it will read). The frontend's mark is RikuGame's.
- **2026-11-23 (night):** every timed VDP1 list drawn at its end, the every-frame entries and list
  gone (abf0f23b); `-ffast-math` off (b3ce73b6); the sound queue's drains yield after a spin
  (e3a31203); the per-sample model's stages inlined, the cell-scroll copy cut to the two longs read,
  `jump_vaddr` without the GOT load (together -1.4 % a frame on eleven games at 1.104 GHz); the
  renderer's maybe-uninitialised locals, the sound buffer's size; YAB_CDLOG=2 for the bench's
  comparison with Mednafen (workbench `refcheck.py`). Branch `dynarec-regs` (19 host registers,
  memory_map in x27) parked: +0.07 %, nothing. A PGO profile on this code (the 98 games under QEMU):
  -8.4 % against the plain build and -7.3 % against the card's 0bf3b162 on eleven games at 1.104 GHz;
  the core reports 0.5.0 (55b30931), on the card as 2bce905e. The VDP1 timing's race check skipped for
  lists drawn at their start (fc4caa75): all 98 games on the device at 1.104 GHz 7.27 -> 6.79 ms a
  frame against 0bf3b162 (85 faster, VF2 +0.24 ms, Fighting Vipers +0.23, Die Hard Trilogy +0.18), on
  the card as 62bdc053. Compositing during the VBlank's lines (0120e464): -0.94 % on thirteen heavy
  games against 62bdc053 (Grandia -0.22 ms), the 98 games under QEMU as before; on the card as
  8910eeb6, then opt-in (YAB_ASYNC_COMPOSITE=1) and the card back on 62bdc053: in play it tripled
  the audio Marvel vs. SF drops in a scene over its budget. Silent SCSP slots skip their stages (08448a0d), a rotation
  screen's tile values tied to their cell cache (37eb213a, found by the banded renderer's test), the
  SCSP DSP recompiler's sign extensions in one instruction (e6203a8e, Burning Rangers' DSP -35 %):
  the 68K's idle skipping learns a loop that selects a slot's monitor again (0c4cb6db, Marvel vs.
  SF's driver, 1 ms a frame): all exact (the sound byte for byte under QEMU, the 98 games' pictures),
  not yet on the card. The review's speed item 3 (master and slave sharing code) measured and dropped.
- **2026-11-23:** the review's cheap items: saves written a second after the game writes them,
  atomically, and `retro_reset` in place (621abdc4); the render threads end at unload (a8bab888); the
  crash and stall handlers in development builds only (f26d4793); `-fno-strict-aliasing` (baddca1e);
  the signed shifts and negations UBSan found, the IP header read unsigned (a1268663). TSan: no race
  in Virtua Fighter 2 or Burning Rangers on the PC.
- **2026-11-22:** Deep Fear's movie and in-game screen (SCU DMA off the buses copies nothing,
  a7138384); Assault Suit Leynos 2 in game (the CD block's software reset sets its end flags,
  e0e62f02); every VDP1 list timed, its status changed at the first HBlank and its draw end at its
  modelled end: Oshaberi Parodius and Exhumed past their logos, the SGL games that hung on the timing
  (Madden NFL 97, Radiant Silvergun) as before (985c91ba).
- **2026-11-22:** hard fork, libretro only (468f16fd); the prune, about 1,370 files to 731
  (699aa16a, 29b498e8, eef1aaf8, 0ae25a00, c038ad74); platforms unix, arcs, MinGW, Android (dd39bc34);
  renamed Yabanjin, with its core info file, README and third-party notices (0bb8b017).
- **2026-11-22:** the two rewrites adopted: the CD drive on Mednafen's model (a8daf262) and the
  per-sample SCSP as the only sound model (the old one removed, `scsp.c` 6,037 -> 3,082 lines); save
  states keep the sound chip's whole state (version 5; states from earlier builds refused: a state
  belongs to the build that wrote it, Bap).
- **2026-11-22:** the SCSP DSP bit for bit as Mednafen's (adf2a625, c273aba6, 961cbd08); the
  per-sample model's levels as Mednafen's (9abfb138); Deep Fear's sound.
- **2026-11-21:** Grandia's intro and music (the sound DSP); Waku Waku 7's select voices (5ca11316)
  and move list (aa25c12e); X-Men vs. SF's super moves (Titan) and its hang with no input (a seek's
  last period).
- Marvel and X-Men vs. SF at full speed (d4430524, f726690b); the SCU DSP and SCSP DSP recompilers;
  PGO+LTO (4-11 % in heavy games).
- Grandia, Whizz, Bug! and Baku Baku play (d047df58, 6e44c88d, 06e1e04e, 023417da).
- The core kept loaded between games: its leaks and kept buffers.
- The Android build, in RetroArch on Bap's tablet (branch `android`).
- The ARC-S build tuned for the Cortex-A55 (00b5d64e): in PGO+LTO, 11 of the 14 timing games 0.3-1.3 % faster.
- Measured, nothing to do: SCSP interpolation's cost, worker priority.
- Tried and dropped: NEON for Titan's compositing.
- Not bugs: Radiant Silvergun's WARNING screen; Grandia's unskippable opening movie; the bench's
  sound columns since the CD audio buffer change (ce97cb76).
