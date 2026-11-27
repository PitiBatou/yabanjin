# Yabanjin: notes behind the TODO

The findings, measurements and history behind [TODO.md](TODO.md)'s one-line items, as they were
written (2026-11-22: moved here from TODO.md, which keeps only the list). Section names follow the
TODO's.

## Games that don't work or play wrong

- **Deep Fear, the ladder room** (Bap, on the device, 2026-11-22, core 583e2d8f): the player's model is
  torn (stretched arms, smeared body polygons) and the AIR and HP labels are missing (their bars show);
  right in another emulator on the PC. The bench only reaches the first room and its menus, which draw
  right. Also: after New Game the opening FMV's sound plays but its picture never shows (the stream
  arrives; what it's drawn to doesn't show, as with the labels). Next: diatom's auto state from that
  room replayed headless with this core and the one before the sound and CD work, and New Game with
  no presses (the bench's Start/A presses skip movies), then against Mednafen; VDP1 (the model) and
  VDP2 (the labels' layer, the movie's bitmap).
  Investigated 2026-11-22 (New Game, the opening movie; boot to New Game with the same presses on
  47a00f41 and 583e2d8f: both black, so older than the CD and sound work; Mednafen plays it,
  letterboxed). Under QEMU (the ARM build; the PC interpreter doesn't get this game past the BIOS
  screen, and a PC replay of an ARM state doesn't run: findings from those don't hold) nothing is
  drawn in the movie: no VDP1 list, no write to VDP1's framebuffer, VDP2's VRAM unchanged. The CD
  traffic (MDFN_CDLOG against YAB_CDLOG, sector by sector with transfer counts) is Mednafen's
  command for command up to the movie's start, 14-16 frames earlier. There Mednafen requests the
  movie's stream (Play 0x4C45, 0x19 then 0x32 and 0x4C sectors with play mode 0xFF) before its other
  reads (0xF9D4, 0xDDD4, 0x59C4, 0x1DF0 0x9C sectors, 0xE45E), which interleave with the stream; ours
  makes those other reads first and requests the stream about 120 frames later, takes it to 0x4C79,
  then pauses and moves on (Mednafen goes on to 0x4C91, 0x4C9E, 0x4CB6). The movie's task starts
  late. Tried, no change: STATUS_DTREQ in the answers to Get (Then Delete) Sector Data with HIRQ EHST
  left to End Data Transfer (Mednafen's; the answers then match, the game's order doesn't), SH-2
  time slices of a tenth of a line, the SH-2 cache model, the 68K's idle skip off, the sound thread
  off. Next: which CPU and code issue each CD command (the issuing PC logged in both emulators), and
  what the movie's task waits on before its first Play.
- **Burning Rangers in play** (Bap, 2026-11-22, core 583e2d8f, the CD drive and per-sample sound):
  57.67 fps, 85 resyncs, 1,967 audio frames dropped over 205 s, against 58.42 fps, 61 and 137 on
  fa2f2ace (old sound model, other scenes); fast forward capped at 1.50x (the core over 8.3 ms a frame
  in game, at the play clock). Next: Bap's slot-1 state replayed headless on the device, the core
  before the sound work against this one, frame-time distribution and the sound thread's waits.
- **Burning Rangers noisy in busy scenes** (Bap, fix51): its play sessions' logs show the output at
  full scale (peak 32768) and 150-1,453 audio frames dropped in two minutes. The level isn't ours:
  Yabanjin's mix is 1.2x Mednafen's recording, but Mednafen scales the chip's output by 27/32 after
  it (sound.cpp, the analogue stage), and both clip at the chip's own limit before that. The dropped
  frames point at speed (the core falling behind in loud, busy scenes). Since then: the decoded DSP,
  the performance governor while a Saturn game runs (TortOS), PGO+LTO, the DSP's recompiler. Next:
  Bap's ears on the current card;
  if it's still noisy, the dropped frames in that session's log say whether it's speed or level. The
  BIOS's start-up chime runs through the DSP, so games off the DSP list play it at about 2x.
- **Waku Waku 7, open parts of the 2026-11-21 play report** (Bap, card fa2f2ace; the fixed parts are
  under Done):
  - ROUND 1 / FIGHT and the fighters' shadows flicker at the start of a fight, not in Beetle Saturn.
    The game's own: it draws the shadows on alternate frames (two lists, 131 and 103 commands, a
    frame change each frame), a 30 Hz see-through on a CRT; Mednafen's frames alternate the same
    (126 of 450 frames of a fight). Seen as flicker when the display repeats a refresh (the device's
    session log: 200 of 4,632 refreshes repeated, 22 long gaps), which breaks the alternation.
    Next: the device's pacing in a fight; else a frame-blend option for such games.
  - Its sound "too compressed, like Mega Drive digitised voices" against Beetle Saturn. Measured
    (Mednafen -soundrecord, the bench's script, `plastron/out/saturn/mdfn-ww7/`; ours WAVOUT under
    QEMU): no clipping, ours a little quieter, but 1.3-4x Mednafen's share of energy above 5 kHz.
    Sample interpolation (Mednafen's linear, 6 fraction bits; merged 165a391d) is only a small part
    of it; the per-sample model (branch `scsp-new`) is the candidate.
  - At the character select Mednafen stops the music on the pick, 0.7 s of silence, then "RAI!"
    alone; ours (Bap's state, A pressed) keeps the music over the voice: if that music is CD audio,
    its stop comes late (the CD timing item below). Next: what plays the select music (CDDA or SCSP),
    and the voice clip compared alone.
- **X-Men vs. SF's super on Ryu's stage:** a narrow dark strip between the canopy and the trunk at the
  top centre during the super, to compare with Mednafen on that stage.
- **Die Hard Trilogy's loading screen:** reproduced (fix48 on, PC build frames 3030-3090): the red
  DIE HARD TRILOGY (NBG1, map 0x60000, priority 7) shows the big blue LOADING's glyphs over "HARD TRI",
  flickering, then "TRI" blank: the game rewrites NBG1's tiles while the screen is up. Colour offset is
  0 there and TVMD has the display on. Mednafen (60-frame samples) shows DIE HARD TRILOGY clean, with
  the small LOADING (NBG3) under it, and black between the screens: the tile writes land while its
  display is dark. So the CD data arrives at another point against the display (CD pacing, as with
  Discworld's logos). The game plays on to LEVEL 1 GARAGE either way. Since the 2026-11-21 report it
  shows a blue LOADING with the title briefly (as Mednafen's, to confirm). Next: Mednafen's frames one
  by one across that stretch, and when its tile writes come.
- **Recompiler, LDC to SR:** the recompiler takes an interrupt one instruction early after LDC to
  SR (the SH-2 blocks interrupts for the instruction after LDC/LDS/STC/STS). No game known to need it.
- **Saturn ports 2-4 empty until claimed** (diatom 727b738, on the card since 2026-11-19): Virtual
  On passes its device select with one pad; a second pad joining mid-game still to check in play.
  Then for every system (Bap).
- **The data-play seek, now for every game:** check in play that loads feel right. On the bench
  (3,600 frames) most games get less far than without it; Rockman X3 and Marvel Super Heroes only
  looked broken: run to 6,600 frames, both reach play (Rockman X3's first stage near frame 4,200,
  Mednafen's near 5,400). MiSTer's seek table (Main_MiSTer `support/saturn/saturncdd.cpp`,
  `CalcSeekDelay`: n drive reports of 13.3 ms, 2 within 4 sectors, else distance / 2,000 clamped to
  4-13, +20 past 10,000 sectors, +27 to another track, +2 going back) is faster for short seeks
  (27-53 ms against 80 ms and more): a candidate if loads feel slow, where Mednafen's timeline is the
  one ours matches command for command.
- **CD timing left:** CD audio plays seek as data plays do (5ca11316; the stall on Rai's portrait
  this once caused went with the 1-1.5 s audio buffer); the Seek command itself has no time; reads
  aren't paced as Mednafen's. Every CD timing change shifts nearly all the bench's games: check
  against Mednafen game by game. The drive on Mednafen's model is branch `cd-drive` (in
  `test-cd-scsp`, on the card since 2026-11-22); its bench's "end still" games all play on when run
  to 6,600 frames; its other flags (a few more silent or black seconds in nine games) still to check.
- **Discworld's studio logos:** each runs shorter than Mednafen's at boot (the next logo's CD play
  comes 4-12 s later there; Ymir is like Yabanjin), so their sounds are cut sooner. The pause before
  them (Seek 0xFFFFFF) is in the CD timing work above.
- **The sound DSP** (7a6ef848) is on for Burning Rangers, Dragon Force II, Virtua Cop and SF Real
  Battle on Film only ('Auto') in the old sound model: it costs up to 4 ms a frame (Fighters Megamix
  6.2 to 9.0, VF2 8.4 to 11.8, Burning Rangers 6.1 to 8.3, Virtua Cop 4.0 to 8.3; Daytona 6.4 to 6.7,
  Radiant Silvergun +0.7, Clockwork Knight 2 +1.1, Gokujou Parodius +1.6, Panzer Dragoon Saga +1.7,
  Lunar +3.0: all under 9 ms with it, candidates for the list once heard; Burning Rangers on fix51:
  5.2-5.4 off, 7.7-8.0 on). The program is now decoded once (50035242) and recompiled on ARM64
  (`scsp_dsp_a64.c`): Burning Rangers at 1.104 GHz 7.26 ms a frame with the DSP off, 9.38 on with
  the interpreter, 8.08 with the recompiler (the sound work 2.03, 5.28, 3.66 ms). With the
  recompiler, games off the list, 'Auto' against on: Fighters Megamix 6.76 / 7.99 ms, VF2 8.90 /
  10.28, Daytona 7.90 / 8.52, Panzer Dragoon Saga 7.47 / 8.43 (the interpreter cost Megamix 2.8 ms,
  VF2 3.4): cheap enough for every game. The per-sample model always runs it. Next, for the old model:
  on everywhere; then the games it changes (20 of the bench's, and sounds back in Virtua Cop, Street
  Fighter Real Battle on Film) checked against Mednafen with `mdfn-bench.sh`'s `-soundrecord`, and
  added to the list. The BIOS chime goes through it too (its level depends on the setting). The
  dialogue of Dragon Force II still averages about 1.5x Mednafen's level: check by ear.
- **SCSP decay curve:** the old model's decay and release are linear in amplitude (a note half-way
  through its decay is at -6 dB, not -48): decays and releases ring too loud and long. Mednafen's
  curve (6 dB every 64 steps) is in `plastron/out/saturn/patches/scsp-decay-in-db.patch`, with the
  EG monitor read from the counter; it lowers Dragon Force II's dialogue 10-20 % and leaves the title
  stream alone. Not on the card: it changes every game's sound, to be judged by ear first. Moot if
  the per-sample model replaces the old one.
- **Titan's fast compositor and per-line priorities (fixed for the frame's priorities; the
  per-pixel path where lines differ):** layers take their priority per line (1ebcb09f,
  Need for Speed's cockpit), but `TitanRenderLinesSimplified` sorts whole layers by the frame's
  registers. Need for Speed takes the per-pixel path (colour calculation on); a game that changes a
  priority mid-frame with nothing else forcing that path would sort wrong: take the per-pixel path
  when any line's PRINA, PRINB or PRIR differs from the frame's (one bench run).
- **SH-2 DMA, write notice:** `dma_tick` passes `*DAR + dst_increment` as the length to
  `SH2WriteNotify`, so a stepped SH-2 DMA invalidates far more compiled code than it wrote. Only a
  cost; nothing breaks.
- **Colour RAM mode 0 mirror:** Ymir and Mednafen write both halves of colour RAM in mode 0
  (1024 colours); Yabanjin writes one (a commented-out mirror in Vdp2ColorRamWriteWord). Mirroring
  as they do broke Sega Rally's title and menu colours (pale, black text) and fixed nothing seen, so
  the order of RAMCTL writes and colour RAM writes there is to look at before trying again.
- **PC build, Resident Evil:** the interpreter stops after the SEGA logo (black, garbage on the top
  line); the recompiler reaches the title.
- **Marvel vs. SF:** colours wrong when the intro is skipped (seen once, not rechecked).
- **Waku Waku 7's cache:** Ymir forces the SH-2 cache for "flickering sprites"; none seen in a
  24-frame fight sample, and the cache model shows only two stale reads at a load. Watch in play.
- **Grandia:** the end of disc 1 hangs in Mednafen without its full cache and its VDP1 VRAM 0x5000
  fix: check when a save gets there. Baku Baku's Movie Viewer (Ymir: cache) still to check.
- **Dragon Force II:** check a 100 vs 100 battle in play (Ymir: jump to 0 without the cache; the
  slave's code page is now kept, f88e11e8).

## Sound: the per-sample model

Branch `scsp-new` (YabaSanshiro 1.20.55's model, brought to Mednafen's; in `test-cd-scsp`, on the
card since 2026-11-22, built with `-DNEW_SCSP_DEFAULT=1`).

- **Inlined (2026-11-23):** op1-op7 were external functions, 224 calls a sample; static, GCC inlines
  them. With the cell-scroll copy and `jump_vaddr`'s direct address, -1.4 % a frame at 1.104 GHz
  (two runs each, eleven games: Grandia -0.24 ms, Quake -0.19, Metal Slug -0.17, Burning Rangers
  -0.15; Sega Rally the same).
- **Its cost** on the device, at a locked 1.104 GHz, against the old model: +0.3-0.6 ms a frame in
  Waku Waku 7, Burning Rangers, Grandia and Rockman X3, +1-1.5 ms in VF2, Radiant Silvergun,
  Megamix, Deep Fear and Panzer Dragoon II, +2-2.4 ms in X-Men vs. SF and Sega Rally (Need for Speed
  +3.1 without the drive model, +1.1 with it: other scenes). Next: skip silent slots (all 32 are
  computed every sample), shorten the main thread's wait for the sound thread at each SH-2 access
  to the SCSP (why Megamix costs most), then a PGO profile recorded with it on.
- **A constant DC offset in silence** (-5/-16): likely the DSP's outputs at -1.
- **Louder than the old model** in Final Fight Revenge (1.14x) and Panzer Dragoon Saga (1.26x), the
  only two of 98: check against Mednafen.
- **Then:** the per-sample model as the default in `experimental`, and the old model removed once Bap
  has heard the new one in play (most of `scsp.c`, its 70 generated slot functions).

## Speed

- **Burning Rangers' back view in the hangar (Bap's slot 1 state, 2026-11-26):** frames late and the
  sound dry where the camera looks at the back of the hangar (the limit graph over its window), back
  to normal when R turns it, slow again with L. On the ARC-S at 1.104 GHz, the state with R at frame
  600 and L at 1,200: 13.3 ms a frame after R, 18.0 after L on 0.5.0, 13.4 and 18.6 on 0.5.1. The
  main thread's samples in both views: the code the game rewrites (invalidate_blocks, verify_code's
  compares in libc, get_addr) 3.2 ms after R and 5.4 ms after L, the recompiled code itself 1.3 ms
  more, VDP1 timing and the rest the remainder; the main thread barely waits on the render threads,
  so not the HUD's compositing. 0.5.1 against 0.5.0 over 1,200 frames of that view, three rounds:
  PGO cores 15.81 -> 16.05 ms (+1.5 %); plain aligned builds by group 17.07 -> 17.30 with the SH-2
  fixes and the A55 tuning, the other groups within the spread (+-0.15 ms). At 1.8 GHz the view takes
  12.8-14.5 ms; the chip reaches 66-71 C in minutes there and the kernel lowers the clock from 70 C
  (1.4 GHz: 15.3 ms on 0.5.0, 15.6 on 0.5.1), where the frame no longer fits. The ARC-S has no
  thermal paste or heat sink to improve (Bap).
- **The releases, 0.5.1 against 0.5.0 (2026-11-27):** the two release cores (b162a076, b7b70689) on
  the ARC-S at a locked 1.104 GHz, TortOS stopped and the screen off, alternated A B A B. The
  fourteen timing games, ms a frame: Daytona USA CE 7.17 -> 6.35 (-11.6 %), Sega Rally 6.63 -> 6.04
  (-8.9 %), Panzer Dragoon Saga 6.29 -> 5.79 (-7.9 %), Quake -7.2 %, Duke Nukem 3D -6.9 %, Panzer
  Dragoon II -6.5 %, Burning Rangers -5.2 %, Radiant Silvergun -4.4 %, Metal Slug -2.8 %, Fighters
  Megamix -1.2 %, Grandia -1.0 %, Virtua Fighter 2 -0.5 %, Marvel vs. SF 0, X-Men vs. SF +1.5 %
  (8.81 -> 8.94); the median -4.8 %. Burning Rangers' hangar from the mission state (the second
  room, frames 600-1260) 10.33 -> 9.86 ms (-4.5 %); its profile there on 0.5.1: samples past the
  stripped core's last symbol (the recompiled code) 26 %, libc 16 % (verify_code's compares),
  get_addr 5.6 %, invalidate_addr 3.9 %, invalidate_blocks 2.6 %: the code the game rewrites, as in
  the back view above.
- **Timing on the ARC-S, what moves it (2026-11-25):**
  - **Single runs drift.** Runs of one core made minutes apart differ by up to 0.15 ms a frame in
    X-Men vs. SF (two builds of the same source: 11.64 and 11.80 ms, frames 600-2700). Cores are
    compared in rounds, the order rotated each round, four rounds; one round's spread is then
    0.03-0.10 ms.
  - **Code layout alone moves a plain build by 2 %.** X-Men, plain builds: 0.5.0 11.33 ms, the
    SH-2 checks' fixes on top 11.61. A bisect put the step at drc-ds-entry-loads, which adds no
    instruction to X-Men's compiled code (its 26 entries into a delay slot already hold SR); the
    build before it with the same lines behind a flag that is always off is as slow (11.45 ->
    11.70): the hot C helpers (get_addr, verify_code, dyna_linker) had moved 0x50-0x90 bytes.
    `-falign-functions=64` takes the lottery out of plain builds, on the fast side (11.41 and 11.42),
    and changes nothing in the PGO+LTO build (the 14 timing games within +-0.9 %, the hangar 9.91
    -> 9.87 ms): not in the build. A cost under 2 % in a plain build is checked against a control of
    the same size before it is believed.
  - **The checks' fixes, PGO+LTO with a profile of their own, against 0.5.0:** Quake -7.0 %,
    Sega Rally -6.6 %, Panzer Dragoon Saga -6.4 %, Duke Nukem 3D -6.4 %, Panzer Dragoon II -5.2 %,
    the hangar -4.2 %, Metal Slug -2.9 %, Grandia -2.3 %; X-Men vs. SF and Virtua Fighter 2 +0.8 %,
    the rest within 0.5 %. The gain is the profile's: 0.5.0's no longer matched its source.
  - **The code buffer at 32 MB** (`TARGET_SIZE_2` 25): X-Men, plain, 11.53 -> 11.41 ms (it recompiles
    enough to wrap 16 MB); 16 MB more RAM in a game that fills it. Not taken (TODO.md).
  - **Save RAM between runs:** the device's bench kept each game's saves in /tmp from one run to the
    next, so the first run after a boot differed from the rest in X-Men vs. SF, Daytona USA CE and
    Radiant Silvergun, and never matched QEMU's; every run now starts blank (the workspace's
    fa07ad5). Duke Nukem 3D and Quake still differ between the device and QEMU (from frames 1500 and
    900), with both cores, the same in every run on each.
- **SCU DSP recompiler, step 5** ([DSP-JIT.md](DSP-JIT.md), "Not done"): flags worked out only
  where read, counters in host registers; about 2 ms of Grandia's movie frames, under 0.6 ms of
  a fight's.
- **Self-modifying code, Burning Rangers (merged 2026-11-24, ad82ce92):** its 3D routines rewrite
  single instructions about 30 times a frame (neg and nop at 0x06013C8C and 0x06014764, bt and bf
  at 0x0601418E and 0x06014AAE, mission 1's hangar). Each rewrite invalidated the pages whole: about
  100 page invalidations a frame, each walking about 800 dirty entries and decoding each one's stub
  (get_bounds); the pages' other blocks then ran through their source check. A fifth of the main
  thread on the ARC-S went to invalidate_blocks and get_bounds. Now dirty and clean entries keep the
  source range of their block (0af288d0), and a changed code word takes out only the blocks holding
  it (0739c82b): the hangar at 1.104 GHz 12.99 -> 11.78 ms a frame, Fighters Megamix -1.9 %. The
  first version kept a word marked once its blocks were gone: X-Men vs. SF and Grandia write
  variables kept in blocks' constant pools, and every such write searched the clean entries
  (invalidate_addr 29 % of X-Men's main thread, +37 %); a word no clean block holds is now
  unmarked, and a page past 64 such invalidations a frame is taken whole (d827e7bb). Marvel vs. SF
  and Daytona +0.8 %. Tried and dropped: the data-word limit at 4,096 (QEMU had it faster; on the
  ARC-S the trapped stores cost more than the invalidations they save: the hangar 11.70 -> 12.78
  ms), and `reprotect` (b4d4ca41) on top, below.
- **Dirty blocks reached by indirect jumps:** a block whose page lost its protection stays entered
  through its check (the hash table holds the dirty stub) until `clean_blocks` restores it, which
  needs the page protected again. Branch `reprotect` (b4d4ca41) re-protects pages quiet for a while,
  once a frame, 64 pages in turn, comparing each dirty block's source. Timed on the ARC-S (2026-11-24,
  on top of the self-modifying code work): Fighters Megamix -2.5 %, but X-Men vs. SF +37 % and
  Grandia +30 % (their many dirty blocks compared every frame): parked.
- **Stores of unchanged values (merged 2026-11-24, e14598e9):** a store into a page holding code
  compares first and returns from its stub when the value is already there. Marvel vs. SF 12.08 ->
  11.88 ms a frame at 1.104 GHz; X-Men vs. SF, the twelve timing games and Burning Rangers' hangar
  as before (its stores change values).
- **VDP1 timing's journal scan (94d0a1f5):** a timed list's end checks each byte of each journaled
  write against the commands reading its block; the scan now stops at the first reader after the
  write (the same answers: a block's readers are in walk order). Burning Rangers' hangar under QEMU:
  the list's end 0.43 -> 0.11 ms a frame.
- **Marvel vs. SF's block compiled every other frame (2026-11-23, 0eb31326):** the device profile
  from Bap's state charged 1.7 ms a frame to SH-2 block compiles. Counted under QEMU (3,600
  frames): the block at 0x06077180 was compiled 533 times, the same code each time. Past its TRAPA
  #0x3F (the game's task switch; the code after a TRAPA is entered on RTE as a block of its own)
  the decoding ran on through a constant pool and into variables at 0x060771E8, which the game
  writes every few frames: in the block's protected words, each store (549) threw the 452-byte
  block away. A TRAPA outside a delay slot is now the block's last instruction, as a write to SR
  is: the block is 96 bytes, compiled once. Its constants past the TRAPA are loaded when it runs
  (do_consts folds only those inside the block). Exact under QEMU: the sound byte for byte from
  the state and in eight games from boot; the 98 games' pictures as before but one (VF2 varies
  between runs), no "fail:" line in any.
  Fighter's History Dynamite's scripted run pauses at a different moment (deterministic: blocks
  end where they did not, and the cycle checks with them). On the ARC-S (kernel 7.3.5, Bap's
  state, performance governor, 7,200 frames, ABBA): 58.27/58.13 -> 59.93/59.86 fps, resyncs
  35/38 -> 2/4, audio frames dropped 521/453 -> 168/0.
  - The first version (ef7c7fe1) ended the decoding as at an unconditional jump, with the
    constant pool skip after it: data words after a TRAPA, which the register allocator's passes
    expect only after a jump and its delay slot. The dead-register pass found the maps
    inconsistent ("fail:" printed, its assert off in release builds) in 19 of the 98 bench games
    (10,500 times in X-Men vs. SF), with no other sign in 17 of them; King of Fighters '95 ran its
    scripted bench at 56-69 ms a frame on the ARC-S against 8 (the printing), and under QEMU
    stopped at its character select in some runs and not others. It was on the card for an hour
    (f1da3ea2). The bench now marks such a run's status (`exit 0 fail:N`).
  - Left there, from the state under QEMU with the first version: 387 dirty checks a frame (77 KB), on
    0x0601C000-0x0601DFFF, pages that lose their protection to the 1,024-write rule 14-79 times a
    run; with no limit they take 1,700 trapped stores a frame instead, so the limit stays. And
    15,900 trapped stores a frame into 0x0603D000's page (code there), none changing a value:
    each one saved the live registers and called WriteInvalidate*, which wrote through the memory
    handlers. Branch `drc-same-store` (1f2cc91e): the stub compares and returns; exact under QEMU
    (the same checks), to time on the device.
- **The recompiler's registers (2026-11-23):** branch `dynarec-regs` (0977fa6c, 03e0e102): memory_map
  pinned in x27 (no MMREG), then 19 host registers from 13 (x29, x4-x8 saved around the stubs'
  calls). Under QEMU the pictures and sound match. On the device at 1.104 GHz, two runs each, eleven
  games: +0.07 % (every game within 0.06 ms). SH-2 blocks are short and written back at their end,
  so few need more than 11 registers; the review's largest speed item gains nothing here. Parked.
- **The device's timings of the review's items (2026-11-23):** at 1.104 GHz, twelve games, the
  VDP1 timing for every list costs within 0.1 ms a frame on eleven of them; `-fno-fast-math` within
  0.14 ms, inside two runs' spread; the sound thread at SCHED_BATCH or not, within 0.05 ms headless.
  VF2's difference, put down to its different fight, was the timing's cost: every list's end
  checked its journaled writes against the commands that read them, also for lists drawn at their
  start, where only the statistics use the answer. Fighting Vipers (not among the twelve) went
  10.0 -> 13.3 ms a frame and VF2 9.4 -> 11.7; with the check skipped there (fc4caa75) 10.2 and
  9.5. Found with the profiler's VDP1 timing sections (`VDP1 timing: list end`, 5.6 ms in
  Fighting Vipers).
- **The sound split, measured (2026-11-23):** per frame under QEMU (a counting build), monitor reads
  (CA/SGC/EG of MSLC's slot), 68K register writes, 68K sound RAM writes, main CPU interrupts from the
  sound side in 3,600 frames: Marvel vs. SF 684, 698, 1,919, 172; X-Men vs. SF 382, 390, 1,285, 224;
  Grandia 3, 47, 1,220, 0; Burning Rangers, Waku Waku 7, Fighters Megamix, Daytona, Radiant
  Silvergun, VF2, Panzer Dragoon Saga 0.1-0.4, 35-415, 1,070-2,220, 0. The interrupts are bit 5 (the
  68K's own request through MCIPD), not the timers: the Capcom driver calls the SH-2 every ~20
  frames, and polls the monitor hundreds of times a frame. So the synthesis can't run far behind
  the 68K: a monitor read in line L needs the samples up to line L-1. The design: the 68K and the
  timers exact on the emulation thread; the thread synthesises one line behind (about 13 us of a
  63 us line in Marvel), the line's register writes journaled to it in order; a monitor read waits
  for the line before; SH-2 access to sound RAM or the SCSP, states and the frame's output drain all.
  The one inexact case: the 68K overwriting sample data in the line it is played (an underrun).
  Checked against exact mode bit for bit under QEMU. 68K speed: 0.19 ms a frame in Marvel's profile.
- **The sound's costs in Marvel vs. SF and Burning Rangers (2026-11-23, from Bap's states on the ARC-S,
  performance governor, the sound thread off):** Marvel's sound step 3.1-3.7 ms a frame: the 68K's
  owed time paid at the line's start about 1.0 ms (its driver polls the monitor), the rendering
  about 1.7-1.9 ms, the rest 0.4 ms; 3 slots of 32 sounding, no FM. Burning Rangers' rendering
  4.3 ms, its effect DSP 2.0 ms of it (103 steps after the empty ones, 85 with a coefficient Y, all
  saturating, 23 float reads, 10 float writes); 19 slots sounding, no FM.
  - Silent slots' stages skipped (08448a0d): the rendering 0.2-0.3 ms less in both.
  - The DSP recompiler (e6203a8e): one SBFX per sign extension on the registers' widths, a
    five-instruction saturation, int_to_float by CLZ, TEMP's address once, SHIFTED only when
    written: Burning Rangers' DSP 2.03/2.05 -> 1.29/1.36 ms a frame. The recompiler already ran
    (YAB_SCSP_DSP_JIT=0: 3.5-3.7 ms); it spent about 22 ns a step.
  - The 68K's idle skipping learned nothing in Marvel's scene (YAB_68K_IDLE_LOG=1: "changes-memory",
    then "writes-limit"): its driver's pass writes MSLC with the same slot and reads CA, and an
    SCSP register write never counted as a value stored again, nor could the pass replay one, and
    the CA read, at the address just written, was taken as the pass's own. With MSLC's same-slot
    write allowed and the monitor read an input (0c4cb6db): one loop (0x226-0x282, 136 cycles a
    pass), 99.8 % of the 68K's cycles skipped, its owed time 1.3-1.5 -> 0.24 ms a frame; plain
    builds 57.77/57.09 -> 58.36/58.27 fps. Exact: the sound byte for byte under QEMU from Bap's
    state and in eight games from boot.
- **The sound split, built and timed (branch `scsp-split`, 0c391454, YAB_SCSP_SPLIT=1):** exact, the
  sound under QEMU byte for byte as the exact mode's (Marvel vs. SF, X-Men vs. SF, Burning Rangers,
  Grandia, WAVOUT). A first version hung on the recompiler only: queueing a line paid the 68K's owed
  time inline, and a monitor read in it waited for the line about to be queued. On the ARC-S from
  Bap's states (standalone diatom, performance governor, a plain build, two runs each): Marvel 57.95
  and 57.17 fps without, 55.52 and 55.02 with (resyncs 47/66 against 118/133, audio dropped
  1,257/1,577 against 632/278); Burning Rangers 60.00 either way. Marvel's driver reads the monitor
  about 2.6 times a line from the line's start, each read needing the line before: the emulation
  thread waits for the thread nearly every line, and the hand-overs cost more than the rendering
  saves. Parked. What could work: the slots' addressing and envelopes stepped on the emulation
  thread too (the monitor answered there), only the sample fetch, interpolation, mixing and DSP on
  the thread; worth it only if those are most of the 3.5 ms (a profile of generate_sample first).
- **Speed: in play, 2026-11-23** (8910eeb6 on the card; standalone diatom on the ARC-S, performance
  governor, TortOS stopped, 7,200 frames a run, from Bap's auto states of his session):
  - Bap's session: Fighting Vipers and VF2 fine (no audio dropped); Burning Rangers 58.85 fps, 57
    resyncs, 2,564 audio frames dropped in 254 s (1,960 in its last 78 s), fast forward capped at 1.5x
    (57.67, 85 and 1,967 on 583e2d8f); Marvel vs. SF 58.07 fps, 955 dropped in 94 s.
  - Burning Rangers from the exit state: 60.00 fps, nothing dropped, with or without async
    compositing, with or without the NTSC look (blargg's filter, 0.1 ms of draw time more). Its
    pipeline stays on there (no main CPU interrupt from the sound side).
  - Marvel from its state: 58.5-58.9 fps either way, 2,800-3,100 audio frames dropped in two minutes
    with async compositing, 900-1,300 without (diatom drops samples when its queue is full, after
    slow stretches: burstier frames, more of them). Profiled: SCSP 3.5 ms a frame on the main thread,
    the sound thread unused: the pipeline turns off at the first main CPU interrupt from the sound
    side (frame 1) and Marvel raises them continually. A retry with backoff (exact for 10 s, then
    the pipeline again, the wait doubling) was tried: Marvel raised the next one 3-6 frames after
    each retry, 58.05 fps; not kept. SH-2 compiles: 2.5 blocks a frame, 1.7 ms, in that scene.
  - From boot (attract), 62bdc053 and 8910eeb6 alike: Marvel 59.9 fps, Burning Rangers 60.
- **Compositing during the VBlank's lines (2026-11-23, 6aa846d7, 0120e464):** VBlank-IN starts Titan on
  the priority threads and returns; VBlank-OUT waits and hands the picture over. On the device at
  1.104 GHz, thirteen heavy games, two runs each: -1.2 % against the same code compositing at
  VBlank-IN (plain builds; Grandia -0.27 ms, Fighting Vipers -0.18), -0.94 % with PGO against
  62bdc053. The wait for the layer threads and the layers' 3.4 MB through RAM stay: what the banded
  renderer would remove. A first try split 448 interlaced lines between three threads at odd lines
  and drew the second band from the wrong field's rows: each job's lines are now even.
- **The banded renderer (merged 2026-11-24, fed264d5; three workers by default on four or more
  CPUs):** each band worker draws every layer of a run of lines and composites it while the
  emulation goes on, in place of the layer threads' whole layers and the compositing at VBlank-IN;
  line reuse in the workers. The 98 games' pictures under QEMU as the renderer without bands. On the
  ARC-S at 1.104 GHz, two runs each, ms a frame without workers / with three: Panzer Dragoon Saga
  8.49/6.61, Metal Slug 6.26/5.59, Fighters Megamix 7.46/6.84, Virtua Fighter 2 9.76/9.29, Grandia
  9.70/9.31, Burning Rangers 7.33/7.08, Sega Rally 6.94/6.81, Daytona 7.96/7.93, Panzer Dragoon II
  7.13/7.16, Duke Nukem 3D 6.59/6.69, Quake 6.58/6.70, Radiant Silvergun 8.35/8.55 (the twelve -4.3
  %). Where it loses, the emulation thread waits longer for the sound thread with seven busy threads
  on four cores (Duke's drains 2.2 -> 2.7 ms a frame, profile build). Tried and dropped: the workers
  at nice 19 (as at nice 10), as SCHED_IDLE (-3.8 %: Duke and Quake -4 %, Radiant Silvergun +5.6 %),
  two workers (no gain). The first device runs lost 7-12 % in Duke, Quake and Grandia: with the
  sprite window on in SPCTL, the emulation thread drew the whole sprite layer first, which only a
  layer whose window uses it needs (3cd42738).
- **Master and slave sharing compiled code (the review's speed item 3), measured 2026-11-23:** a
  core counting each block compiled per CPU (under QEMU, the bench's runs): the slave compiles 15-178
  blocks, the master 950-1,340; blocks compiled for both, 4-8 in Fighters Megamix, Burning Rangers,
  Panzer Dragoon Saga and Radiant Silvergun, 79 in Daytona and 91 in Virtua Fighter 2. Compiling
  costs 0.03-0.2 ms a frame. A context register would share a handful of blocks: not built.
- **`-fno-fast-math` changes pictures, not play (2026-11-23):** under QEMU, which repeats a run
  exactly, b3ce73b6 changes pictures in ten of the 98 games (0.010-0.043 of the pixels: Lunar's
  tree, an Area 51 enemy, Bug!, Virtua Cop, VF2, Fighting Vipers, Cyberbots and others); the commit
  before it draws lat3's. Fast math turned off in the renderer's files alone (vidsoft.c,
  vidsoftquad.c, vidshared.c, vidsoftkeep.c) draws the new pictures too, and in vdp1time.c alone the
  old: the renderer's float steps round otherwise (Lunar's tree keeps its outline and picks other
  texels), and the game plays the same. IEEE rounding is the one a build repeats, so it stays.
- **Candidates from the profiles** (below, under Done: Profiled): the rotation layer split across
  threads by lines (Panzer Dragoon Saga's wait for it, 3.1 ms on one thread); Radiant Silvergun's
  HBlank capture (1.2 ms); a deeper SCU DSP interpreter rewrite, each instruction decoded once into
  handlers (to decide from the `prof27`/`prof28` cores on the device).
- **Fast forward** drew every frame: the card's TortOS sets the Saturn's frameskip to disabled, so
  diatom's frames not shown were drawn too. In play (fa2f2ace, 4x): Virtua Racing 3.45x, Burning
  Rangers 1.45-2.87x, Virtual On 2.05-2.53x, Die Hard Trilogy 2.59x, Clockwork Knight 2 2.33x,
  Daytona 2.10x.
  **The frontend's hidden frames (2026-11-27, branch `ff-video-enable`):** diatom says which frames
  it shows as each call begins (`GET_AUDIO_VIDEO_ENABLE`, bit 0), one call after the picture's
  screens were started (at the VBlank-OUT that ended the call before). While frames are being
  hidden that start now waits for the word (`vdp2.c`, `Vdp2PictureShown`): a hidden frame's VDP2
  screens and sprite layer aren't drawn or composited and the frontend is sent no picture, a shown
  frame's are drawn from the same state as ever (nothing is emulated between the two moments).
  VDP1's lists are drawn as before, on their threads: games read them back, and a list kept back
  for a frame that turned out shown made that frame wait for the whole draw (first try, the lazy
  path the core's own frameskip uses, one frame in eight shown: Sega Rally's shown frames 6.0 ->
  9.1 ms, Panzer Dragoon II's 6.7 -> 9.9, and Panzer Dragoon II slower over all). Not held back: a
  field of a woven interlaced screen (the next picture holds its lines, so it is drawn; with Bob
  it is skipped like any frame) and a frame whose list changes VDP1's framebuffer mode. A picture
  whose start waits when a state is loaded starts before the load, from the state it is of. With
  the core's own frameskip on, that decides and the word is not read.
  Checked with handover's `SKIP=tN` (turns of 1 to N frames, the last shown, as diatom's, and the
  frames whose picture the bench takes): the 98 games under QEMU with turns of up to 8 (276,727 of
  356,400 frames hidden) against 0.5.2's run with none hidden, pictures and sound the same in all
  98; the same with Bob and turns of up to 5 against Bob with none hidden (237,574 hidden; Bob
  changes 15 of the 98 games' pictures). On the PC: save states after frames 1501 and 2503 the
  same to the byte with none hidden, one in four shown and turns, in six games (malloc's memory
  filled alike, `MALLOC_PERTURB_`: the state holds VDP1 register fields nothing ever sets, LOPR
  among them; four bytes in Batsugun and Panzer Dragoon II differ between two plain runs too);
  with a state taken every frame, as rewind does, with one saved and loaded on a fresh core, and
  with one loaded back in place every 17 frames (handover's `RELOAD`), pictures and sound as with
  none hidden in four and five games. (A load sends the frontend a picture of its own, the buffer
  as it stands: two plain runs differ in a picture taken on a reload's frame, so 17 never falls on
  one.)
  On the ARC-S (1.104 GHz, one frame in four shown, ms a frame before -> after, each twice):
  Batsugun 6.17 -> 4.62 (1.34x), Duke Nukem 3D 6.50 -> 5.04 and Quake 6.49 -> 5.03 (1.29x),
  Guardian Heroes 6.47 -> 5.02 (1.29x), Radiant Silvergun 8.35 -> 6.80 (1.23x), Fighters Megamix
  6.59 -> 5.90 and Metal Slug 5.29 -> 4.74 (1.12x), Panzer Dragoon Saga 6.34 -> 5.80 (1.09x),
  Marvel Super Heroes vs. SF 9.65 -> 9.04 (1.07x), Sega Rally 6.58 -> 6.20 and Panzer Dragoon II
  6.90 -> 6.50 (1.06x), Daytona CE 6.99 -> 6.75 (1.04x), Grandia 9.20 -> 9.14, Burning Rangers
  6.70 -> 6.66, Virtua Fighter 2 (woven, drawn in full) 9.09 -> 9.09. The screens are drawn on
  other cores, so what the emulation thread saves is their set-up, its own share of the drawing,
  the compositing and the copy out; the rest of a frame is the SH-2s and the sound. In play, no
  frame hidden: the 12 timing games within 0.04 ms of the build before (0.02 ms more on
  average, 0.3 %: the size of a build's layout).
  One shown picture is not the one a run with no frame hidden gives: the first field of an
  interlaced screen that follows a hidden frame repeats its own lines where the frame before's
  would be (as after a frame the core's frameskip left out; by the code, no pictured frame of the
  bench falls on one).
- **Heat:** after half an hour of play the RK3566 sits near 70 C and runs at 1.1-1.4 GHz. Raising the
  first trip point is a plastron decision (Bap); the core should leave headroom anyway.

## The second review (2026-11-26/27)

Whole-system benches (TODO.md, "The second review"); the 98 games under QEMU unless said.

- **1. Shortcuts switched off.** Six are exact (no picture or sound changes). The SH-2's idle
  skipping off changes 14 games' pictures and 37 sounds, the 68000's 6 and 10.
  - **The 68000's idle skipping** (Fable's analysis) parted from a run in full four ways: the
    resume put back values the loop pass writes over an SH-2 write since (Virtua Fighter 2 clears
    the sound driver's stack under it: unskipped the 68K halts until the driver's reset 78 frames
    later, skipped it played on); a 68K resumed for an interrupt its mask held back skipped again
    from where it stood, the loop creeping forward; the cycles-ahead count survived a 68K reset;
    an SH-2 write into a loop's code dropped the loop mid-skip (NiGHTS). Fixed on
    `m68k-idle-exact` (6751d04d, `m68kmusashi.c` only): the 98 games' pictures and sound as with
    the skip off, every one (2026-11-27). Left: a counter the skip steps (NiGHTS' 0x7864) drifts
    a step now and then; nothing in the 98 reads it. Not yet timed on the device.
  - **The SH-2's idle skipping** changes timing, nothing found wrong: 22 games resume up to one
    loop pass early (the cycle remainder dropped); 11 see the 68000's answer up to half a line
    sooner, because an unskipped polling loop pays the SCSP's 24 wait cycles a read over several
    slices and a skipped slice reads once (Sega Rally among them); Dragon Force II the early resume
    in a forward-branch loop; 5 unexplained (Virtual Hydlide, narrowed to its wait for the SMPC's
    status flag at 0600ea88; NiGHTS, Astal, Wipeout, Soviet Strike).
- **2. Timing sensitivity.** The two SH-2s taking turns at every cycle check (`YAB_DRC_TINY=1`):
  16 games' pictures and 22 sounds change (Burning Rangers, Dragon Ball Z Idainaru, Gex, Guardian
  Heroes, Magic Carpet, Manx TT, NiGHTS, Panzer Dragoon II, Sonic R, Soviet Strike, Virtua Fighter
  2, Kids and Remix, Virtua Racing, Virtual Hydlide, X-Men vs. SF). Three of them crashed once each
  in that run (Dragon Ball Z near frame 4680, Guardian Heroes near 2600, X-Men near 3240, no
  report: QEMU died with them) and not in ten reruns, alone or under the same load: a race in a
  stress mode, or QEMU's. On the interpreter (`YAB_SH2_INTERP=1`) the recompiler build ran whole-line
  slices since the options were tidied, in which 68 games stay black; tenth-line slices since
  d4109aff. Then 96 games reach the same scenes as on the recompiler, 90 with other pictures and
  all 98 with other sound (a different timing model moves every game); Astal and Soviet Strike stay
  black from the start, the interpreter's alone (Resident Evil stays on its title, Rockman X3 and
  Lunar end a few frames apart: the presses land elsewhere).
- **3. YabauseUT** (the workspace's `workbench/saturn/yabauseut`): its eleven automated sections,
  a disc each, on Yabanjin (the PC build; the device build, recompiler and interpreter, the same
  results), Mednafen and Ymir. Where both references pass and Yabanjin failed: the misaligned and
  indirect DMA tests (fixed, 04141142). Booting its one-file discs found the CD block's file count
  one short (fixed, 4beaea0e). Left, each minor:
  - the SCU DSP's PC after END reads one less than on Mednafen and Ymir (1 for an END at 0, they
    read 2; the DSP Execution and MVI tests fail on it): the hardware has the next instruction fetched; a restart without a PC load runs it on
    both, so only the read differs;
  - the DSP's speed against the HBlank timer 0.3 % short (0xB387 against 0xB40F; Ymir fails too);
  - the pad interrupt (Mednafen passes, Ymir fails too; the test's author doubted it) and the
    slave SH-2's interrupts (the references disagree with the test and each other).
  The VDP1 and VDP2 sections send pictures, not results: not compared yet.
  - **The CD block's answers against Mednafen:** 46 discs booted 3,000 frames with no input, the
    commands whose answers depend on the disc alone (TOC, session, file system, authentication)
    compared: the file scope differed in 10 games past 254 files (fixed, 4beaea0e); Read File's
    drive flag differs by timing.
  - **The SCU DMA's odd transfers** in the 98 games (a log on the PC build): CD reads of a size off
    a 32-bit unit (Astra Superstars, Theme Park, Dark Savior, Gex, Magic Carpet, Street Fighter
    Zero 3, Ultraman, Spot Goes to Hollywood), which wrote up to three bytes past their end;
    Creature Shock's table address 0x5F05E2EF. None changed a picture or a sound (fixed anyway).
- **4. Raster effects.** The VDP2 registers that change inside the picture, by game (a log on the
  PC build): Albert Odyssey colour offset B (a fade), Sega Rally colour offset A, Need for Speed
  RBG0's priority (from line 112: the cockpit), Daytona CCE all six colour offsets and NBG0's
  horizontal scroll; Baku Baku, Batsugun, Resident Evil and World Series Baseball the display mode,
  the layers or the VRAM cycles at scene changes. Drawing every line with line 0's registers
  (`YAB_RASTER_OFF`, a test build) changes Albert Odyssey's, Sega Rally's and Need for Speed's
  pictures: Yabanjin draws those. Daytona's land on odd frames during fades to near black (offset
  A -239, -231 on the lines below 193), where no pixel changes. Need for Speed's split matches Ymir;
  the others don't line up with Ymir frame for frame.

## Play, beyond the bench

- **A core kept loaded between games** (diatom never unloads one). Fixed: the leaks and the pages of
  buffers kept for the next game (under Done). Left:
  - Measure on the device in one diatom session: Saturn, then PlayStation, then FBNeo, with
    `MemAvailable` and diatom's resident memory after each game ends.
  - Run the bench's `pairs` on the device (the cache effects and the VDP1 every-frame list only
    run on the recompiler, so the PC run doesn't cover them).
  - For diatom, not Yabanjin: a `malloc_trim(0)` after each unload would return what glibc keeps
    of freed memory, for every core (7 MB after Marvel vs. SF on the PC).
- **Resume across core builds:** diatom refuses a state written by another build, so every core
  update loses every Saturn resume point. Decide whether Yabanjin states may cross builds (same
  format, version check relaxed) or are migrated.
- **Disc swapping:** Panzer Dragoon Saga's four discs (and Deep Fear's two) through an `.m3u`, in
  diatom.
- **Saves:** internal backup RAM and the cartridge's backup memory across a reboot and a core update.
- **Other controllers:** the 3D Control Pad's analog mode (NiGHTS), light guns (Virtua Cop, House
  of the Dead), the mouse. None is offered.
- **PAL:** only Rayman and Exhumed run at 50 Hz in the test set; add a few PAL-only discs.

## The fork

- **The rename on the card:** Yabanjin, TortOS (5eb45c6) and diatom (945bb83) say `yabanjin`; the
  card's `systems.cfg` row and its three stored settings (`coreopt.SAT.yabadabadoo_frameskip`
  disabled, `coreopt.SAT.yabadabadoo_deinterlace` bob, `map.SAT.yabadabadoo`) still use the old name:
  rename them with the next core on the card, or frameskip turns on ('auto', the core's default) and
  Deinterlacing goes back to Weave.
- **A version of its own:** the core still reports Yabadabadoo's "0.4 (Yabause 0.9.15)" (Bap's call).
- **Windows:** a MinGW-w64 `.dll` for Bap to test in RetroArch (`mingw-w64-gcc` to install first);
  the SH-2 interpreter only: the x86-64 recompiler (branch `x64`) calls C by Linux's convention
  (PORTS.md).
- **Prune, what is left:** dead code inside the files built (debug and profiling switches such as
  `SH2_TRACE`, `#if 0` blocks such as the removed core options), and the unused parts of the bundled
  libraries (kept whole for now, to be replaced as one piece).
- **Offer upstream** what applies to elderica's branch (the disc list emptied on unload first, the
  SH-2 fixes), said to be produced with AI assistance and verified on hardware.

## Candidates, not committed

- **From YabaSanshiro's notes**, only if a game shows the symptom: CD "Play" with every field "no
  change" should not restart reading (Tenchi o Kurau II); VDP1 draw-end timing for Astal, Die Hard
  Trilogy, Sonic Jam; Lunar's text box if it jumps in play. The SH-2's stores to sound RAM must stay
  ordered with the threaded sound CPU's (Techno Motor's mailbox). Area 51 and Cyberia's notes are
  about its replacement BIOS: not ours.

## Bigger steps

- **Rewrites,** once the fixes settle, one part at a time behind the bench, Mednafen's
  (GPL-2.0-or-later) as the reference: the CD block's timing (branch `cd-drive`, on trial), SMPC
  command timing, the old sound model (the per-sample model, on trial).
- **The shelf for real:** a plastron package that builds the core from this repo, the Saturn row in
  TortOS's `systems.cfg` (today it is on the card only; `CFG_MAX_SYSTEMS` is full at 20), credits in
  the three repos' third-party files.
- **x86-64 recompiler** (branch `x64`, 2026-11-27): runs. `make DYNAREC=2` on Linux x86-64 builds
  the core with it, position independent. `assem_x64.c` and `linkage_x64.s` are the ARM64 backend
  with x86-64 instructions (the same register numbers, allocator, stubs and frame loop), in place
  of Ari64's own x86-64 backend, which the shared code had left behind and which could not live in
  a shared object. The 98 games on the PC (`sat-bench.py --pc`, `SATBENCH_PC_REV=1`) give the
  pictures and the sound of the ARM64 build under QEMU, game for game, in minutes instead of
  hours; `sh2fuzz` runs on the PC too. PORTS.md has the account, the speed and what is left
  (Windows' calling convention, the default build).
- **From the references, for games not in the test set** (discs needed). Mednafen's "fixes game
  hang" entries are games it runs with full SH-2 cache emulation, so the stale-read check
  (`YAB_SH2CACHE=1 YAB_STALE=1` on the PC build) is the first test for each:
  - Mednafen, full cache: Virtua Cop 2 (Europe), Rampage World Tour, Revolution X, WipEout (hang
    leaving a race), Albert Odyssey (battle text cut short), World Series Baseball, Real Sound,
    Yuukyuu Gensoukyoku, Gal Jan. (Area 51, Clockwork Knight 2, Magic Carpet and Virtua Cop are now
    bench group 8: all play on the PC to frame 4800 without the cache model; Area 51 and Magic Carpet
    show stale reads with no symptom yet; Clockwork Knight 2's hang comes after some FMVs, deeper
    than the bench goes: check in play.)
  - Ymir, forced cache: Baku Baku Animal (Europe; FMVs from Options freeze), Dragon Ball Z Idainaru
    Dragon Ball Densetsu (black after a new game), Hissatsu! and Olympos (crash), Steamgear Mash
    (flickering sprites).
  - Ymir, slow VDP1: Jikkyou Oshaberi Parodius (no boot), 3D Baseball, Fishing Koushien II, Funky
    Fantasy; Sekai no Shasou kara (invalid VDP1 commands).
  - Christmas NiGHTS (CD filters), Snatcher (VDP2 windows).
  - Light-gun games (Virtua Cop, House of the Dead, Death Crimson) wait on controller support.

## Done

### 2026-11-22

- **The fork:** Yabanjin is a hard fork, libretro only (468f16fd). The prune: files no build reads
  (699aa16a), the Play! JIT, c68k/q68, OpenGL, scsp2, Tsunami and the griffin build (29b498e8), the
  low-level CD block (eef1aaf8), console platforms (0ae25a00), the SH-1, the SSF player's checks and
  dead fields (c038ad74); the build's platforms: unix (with the recompiler on ARM64 hosts), arcs,
  MinGW, Android (dd39bc34). About 1,370 files down to 731. The rename to Yabanjin, its core info
  file, its README, the third-party notices back (0bb8b017).
- **The SCSP DSP as Mednafen's,** bit for bit on random programs in the interpreter and the ARM64
  recompiler (`workbench/saturn/scspdspmdfn.sh`): the CD inputs (EXTS) 8 bits up, a 26-bit
  accumulator, signed ADRS, MIXS wrapping at 20 bits, the registers as Mednafen maps them
  (adf2a625, c273aba6, 961cbd08). In the old model only Burning Rangers changed (louder,
  1,061 -> 1,332 on the bench).
- **The per-sample model's levels:** DAC18B and the output stage as Mednafen's (9abfb138); its seven
  games flagged quieter than the old model are at Mednafen's level (the old model is 1.6-1.7x too
  loud); Deep Fear's sound back (it was near silent).

### Games

- **Burning Rangers' fires** (Bap, 2026-11-23: not drawn; fixed 2026-11-24). Every third frame the
  game draws its fires at half size into a fresh VDP1 frame (a list of its own, system clip
  176x112), copies the 176x112 picture out of the framebuffer with 32-bit reads (an SCU DMA at
  VBlank-IN) into VDP2 VRAM 0x60000, and shows it on NBG1: a 16-bit bitmap zoomed 2x (ZMXN1 0.5),
  priority 6, added to the scene (CCCTL's CCMD); then draws the room, its first command blacking
  out that corner. Three faults on the way, each found against Mednafen's dumps from the same
  place (the card's save, profile 1, mission 1's hangar): the fire sprites' Y had junk in bits
  13-15 (0x7FE7 for -25), which VDP1 ignores and we read as 16 bits (98aca03e); 32-bit
  framebuffer reads returned 0, a Yabause stopgap "until Burning Rangers is fixed" (9ccf99cc);
  and the frame's VBlank erase came after the fire list and its copy (974a700a): the game writes
  VBE inside the VBlank, the frame change there starts the fire list at once, and the erase was
  decided after it, so the fires were added over the frame before last (a doubled HUD). Deciding
  the erase inside the frame start instead lost World Series Baseball's (it clears VBE in its
  VBlank-OUT interrupt, before its deferred frame start): the 98-game bench caught it.
- **Burning Rangers slow in mission 1's second room** (Bap, 2026-11-23; 523dda8a, 2026-11-24). The
  game itself ran slow there, not the device. From the same moment (the game's timer at 6.75 s; the
  card's save, profile 1), up held for 600 frames: our core showed 22.3 new pictures a second and
  the timer gained 7.8 s; Mednafen 31.2 and 9.7 s. With the VDP1 timing model off, 29.7. The model
  read a command's coordinates as 16 bits: the fire sprites' junk Y bits (98aca03e) made each a quad
  thousands of lines high, and the game waited for lists the chip ends far sooner. Read as the chip
  does (13-bit corners and clips, 11-bit local origin): 29.7 pictures a second, the timer at 11.70 s
  after 300 frames (Mednafen 11.45). On the ARC-S at 1.104 GHz the hangar takes 13.05 ms a frame
  against 17.35 (the model's walk 11 % of the main thread -> 0.7 %), with more of the game's frames
  drawn. A first comparison from boot started apart: the fixed-frame script reached the data select
  two seconds earlier in our core and its later presses went back to the title; no sign of slower
  loading.
- **The SH-2 checked against Mednafen and Ymir (2026-11-25, merged 84be667f):** `workbench/saturn/sh2fuzz`
  runs random and hand-made SH-2 programs through Mednafen's and Ymir's SH-2 on the PC and through
  Yabanjin's interpreter and recompiler under QEMU; where the two references agree Yabanjin must
  match, and a difference is shrunk to its shortest program. Ymir's divider and MAC test vectors run
  the same way. The recompiler's stress modes (`YAB_DRC_JUNK`, junk in host registers wherever they
  are undefined; `YAB_DRC_STUBS`, every cycle check takes its stub; `YAB_DRC_TINY`, the two CPUs
  alternate at every check; off unless set) find register faults in the games. Twenty faults fixed,
  each on its own branch with its evidence (the manuals' pages, the references): seventeen in the
  recompiler, most in delay slots (RTE popping PC and SR before its slot, as the chip does: Marvel
  vs. SF's seven RTEs with `rotl r14` in the slot; PC-relative loads in slots; a MAC's sum written
  back from any slot; a register jump after a slice ended there; PR and SR in slots; a constant
  `mov Rn,@-Rn` and `mov @Rm+,Rm`; a block's last instruction compiled with another block's
  liveness), three shared with the interpreter (an invalid opcode stacks its own address; the
  divider's exact -2^31, settled by Ymir and MiSTer's divider against Mednafen; the slave's divider
  interrupt level). Random programs: about one in five wrong in the recompiler before, 5 of 193,822
  after (TODO.md, the two classes left). Under QEMU the 98 games as before but Virtua Fighter 2 and
  Fighting Vipers, whose MAC sums are now written back; with junk and every stub taken, the 98 as
  without. Where Mednafen and Ymir disagree, the manuals or MiSTer's RTL decide; three groups, none
  used by a known game. Tiny slices change 7 games' pictures (CPU interleaving), with no register
  fault behind it.
- **ST-V (2026-11-25/26, merged after 0.5.1):** the port by Mednafen 1.32.1's pieces (its table, the
  cartridge space, the I/O board, the EEPROM's lines, the 68000's ST-V sound map): a zip is looked up
  by its files' names and sizes, and where several sets share a first file's name by the CRC-32 of
  its first 0x80 bytes (the table generated from Mednafen's compiled entries, 477 ROM lines); the
  cabinet's switches on the Saturn pad's buttons, the coin on Select, Test and Service on L3 and R3;
  vertical cabinets turned a quarter left (SET_ROTATION 1), as Mednafen shows them. Bap's test on
  the ARC-S and in RetroArch found two faults, fixed: with a Saturn BIOS in the system folder the
  BIOS chosen by region replaced the cabinet's, and no game started; and in RetroArch, which gives
  button masks, the ST-V path never reset the cached mask, so no button was ever seen. On the
  ARC-S: Baku Baku 6.7 ms a frame, Critter Crusher 7.0, Find Love 6.5, Radiant Silvergun 5.8,
  Shienryu 7.6, Guardian Force 6.6 (the clock free); Die Hard Arcade 13 ms at 1.104 GHz (its
  high-resolution rotation layer).
- **The review, VDP2, VDP1, the SCSP's voices, the 68000 and the SCU DSP (2026-11-25/26, 0.5.1):**
  each chip against Mednafen 1.32.1 and Ymir through a harness of its own in `workbench/saturn`
  (vdp2fuzz: whole fields, 1,090 states captured from the bench's games and generated classes;
  vdp1fuzz: command lists, 582 captured from 35 games; scspmdfn: the 32 slots sample by sample;
  scudspmdfn and scudspfuzz; m68ktest: the SingleStepTests 680x0 set), where the two agree Yabanjin
  matching them, where they differ the manuals and MiSTer's RTL deciding. Each fix on its own branch
  with its evidence, the 98 games under QEMU changing only where it said, x86 instruction counts,
  then the ARC-S's timing; merged as nine commits by kind. VDP2, 18 fixes: NTSC's 224 and 240 lines
  (Die Hard Trilogy no longer 256), RAMCTL read back, NBG2 and NBG3 a cell late by a rule (Fighters
  Megamix's menus), the back screen at a new size, line scroll by entry (Astra Superstars), rotation
  in ten bits of fraction and its screen-over modes (Sonic R's far sea), scroll fractions in 1/256
  dot (Ultraman's title), shadows that halve, 2,048-colour transparency, the second screen's ratios,
  blends in 32nds, the colour offset after colour calculation (Panzer Dragoon II's title), and the
  fractions on zoomed NBG0 and NBG1 with moved rows copied from the last field (Virtua Fighter 2
  -3.4 %, Fighting Vipers -3.7 %); captured states differing from both references 269 -> 125 of
  1,090. VDP1, 7: the list's links and wrap, zoom points axis by axis, 64- and 128-colour dots by
  the byte, Gouraud modes 6 and 7, lines and quad sides stepped where their middle passes, Gouraud
  in whole steps, texture steps as the chip's; captured lists drawn exactly 285 -> 448 of 548. The
  SCSP, 9: loops by the chip's two steps, the noise generator stepping for every slot, LPSLNK, noise
  without loop, the slot monitor, the sound stack five slots on, the key-on sample, silence at 0x3C0,
  FM's second sample by the next slot's fraction. The 68000: Musashi's BCD, division flags and Bcc
  0xFF (single-step failures 14,840 -> 3,739, 3,736 of them the test set's own ASR cases). The SCU
  DSP: NZS, the ALU's high word, MVI to PL, counter widths. On the ARC-S the release against the
  candidate before the three reworked fixes +0.33 %; the colour offset Daytona CCE -12.3 %, Burning
  Rangers -3.7 %, Soukyuu Gurentai +1.6 % (not explained); texture steps within 0.5 %. Bap's play
  (2026-11-26, HDMI): pictures right (Panzer Dragoon II's title, Die Hard's height, the 3D models),
  Burning Rangers slower in one view of the hangar (Speed). The write-up: the design notes artifact,
  Part 5.
- **Virtua Fighter 2 and Fighting Vipers different from one launch to the next** (fixed
  2026-11-24, 0966078e). Under QEMU every run of either game gave other pictures from about frame
  1,900 on: a few hundred pixels of the fighters' polygons (VF2) or of the arena's fence posts
  (Fighting Vipers), the same fight; the 98-game bench flagged them in every comparison. Not the
  threads: with QEMU's guest addresses fixed (`SATBENCH_QEMUARGS="-R 0x100000000"`) every run was
  identical, sound thread, band workers and VDP1 thread on. The runs parted in frame 1,918, in high
  work RAM only, with both CPUs' cycle counts equal tenth of a line by tenth of a line: the same
  instructions computed other values. The slave's MAC.L calls got a host address as MACL. Its
  matrix code clears MAC and then branches with BF/S, MAC.L in the delay slot (0x0602860C); the
  delayed branch runs the slot with MACL in the register the branch's map gives it, and nothing
  loaded it there (MAC.L reads MACL and MACH without naming them as sources). On the fall-through
  the register still held CLRMAC's zero; when the CPU's slice ended at that branch, the cycle
  stub came back through the branch's entry with what the C code had left. The products' carry
  into MACH moved vertices by one unit here and there, differently at each launch, on the ARC-S
  too. Now loaded before the branch: six runs of each game identical, with and without the sound
  thread, and the other 96 games unchanged. On the way, the slave's SR read 0xFFFFFFF0 (LDC from
  -16, M and Q set): LDC, LDC.L and RTE now keep SR's defined bits, as the interpreter does
  (9cd361a0).
- **Assault Suit Leynos 2's mech that never walked** (Bap, Android and ARC-S; fixed 2026-11-24,
  56451561). The pad reached the game; from a mission state the interpreter walked and the
  recompiler didn't, whichever core had made the state, so the recompiler ran something wrong. The
  master's pushes of return addresses (its stack is in the cache's data array; YAB_DA_SLOW sends
  those writes through C) parted at 0x0602DF38: a `bt` on the T bit of 0x06004588, the "may the mech
  move" test, which returns its answer in T through branches into other branches' delay slots. With
  r14 = r0 = 0 it ends at `bt 0x060045A4`, a `clrt` that is the delay slot of the `bt/s` before it.
  `ds_assemble_entry` compiles such a jump, and its EXT, FLAGS and COMPLEX cases were given the
  jumping branch's index: the `clrt` was never run, T stayed 1, the answer was always no. Yabause's
  recompiler has had it from the start (Yabadabadoo 0.4, YabaSanshiro 1.20.55, pirry's build). On the
  way: the game's stale cache lines in the data array (Mednafen's ways 0-1 at the two-way switch,
  loaded into ours: no change); splitting blocks into one instruction each moves interrupts and the
  CPUs' interleave, so it isn't neutral and couldn't bisect this.
- **Radiant Silvergun's WARNING screen before Aka-O:** not a bug (Bap: Beetle Saturn shows the same).
- **X-Men vs. Street Fighter's hang on the Capcom logo with no input:** fixed (a seek's last period
  reads the play's first sector, as Mednafen's drive). Found on Android; the bench's Start at frame
  900 had hidden it since e337aaad.
- **From the 2026-11-21 play report** (Bap, card fa2f2ace):
  - Grandia's intro silent and its music too quiet: it goes through the sound DSP (the bench's 80 s
    under QEMU: silent from 25 s on without it), now on its list. Its opening movie (after New Game)
    can't be skipped: the game's (Mednafen plays it through the same Start presses); the movie
    before the title skips with Start, under QEMU and on the device in real time.
  - Waku Waku 7's select voices ("RAI!", CD track 43) cut short: the game pauses the drive a set
    time after a play reaches its track, and CD audio played at once (no seek); fixed (5ca11316):
    the voice plays to its end bit for bit (Mednafen likewise). Its crackling, low character voices
    are not the DSP (the same sound with it on and off); the fight voices are SCSP samples (the
    fight music is CD track 13).
  - Waku Waku 7's move list at the character select cut off on the right, steady, in full the
    moment a character is picked: fixed (aa25c12e, the VDP1 list read on past an end the CPU
    rewrote; reproduced from Bap's slot-1 state under QEMU; Mednafen draws it whole at its frame
    2,700).
  - X-Men vs. SF's super moves: fixed (Titan, layers sorted by the drawn lines' priorities; the
    flash frames white as Mednafen's).
- **Grandia** plays into its opening on the recompiler (d047df58, 6e44c88d); Whizz, Bug! and Baku Baku
  Animal play too (06e1e04e, 023417da).
- **SCU interrupts latching in IST** (YabaSanshiro's note): done, 023417da (Bug! and Baku Baku).
- **Bench sound columns since the CD audio buffer change** (ce97cb76), explained: lower levels and
  more silent seconds in many games than before it (Fighters Megamix 2 -> 12 s, Saturn Bomberman 6 ->
  16): the old 1-1.5 s buffer played on after a game stopped the drive itself (Megamix stops it 133
  frames after each play). Compare sound against runs after ce97cb76 only. Virtua Racing's bench ends
  paused by its script's Start presses since the X-Men seek fix; a later Start resumes the race.

### Speed

- **Marvel vs. SF and X-Men vs. SF at full speed (2026-11-21, `experimental` d4430524, f726690b):**
  their fights at 1.8 GHz now take 12-13.6 ms and 9.3-11.4 ms of main thread a frame (fix60:
  15.9-21.7 and 11.6-12.7); RikuGame's TEST-GAMES.md has the profile and the runs. What is left in
  Marvel's fights (sampled, `samples.py`): recompiled SH-2 code 26 %, the SCU DSP 14 % (4 % since
  the DSP recompiler), Titan and VDP2 layers 13 %, the 68000 5 %.
- **SCSP interpolation's cost on the ARC-S** (merged 165a391d): main-thread frame time at 1.104 GHz,
  frames 601-1800, with and without: Waku Waku 7 4.00/4.00 ms, Grandia 6.49/6.49, Burning Rangers
  6.33/6.30, Daytona 7.75/7.67 (+1 %). Nothing to do.
- **PGO and LTO (2026-11-20):** at a locked 1.104 GHz, two rounds in rotated order, against the plain
  build: PGO+LTO Burning Rangers -7 %, Fighting Vipers -5 %, Panzer Dragoon Saga -11 %, VF2 -4 %;
  PGO alone -2 to -9 %; LTO alone 0 to +5 %. The bench's pictures and sound unchanged. The profile
  is the bench's groups 1, 5 and 7 (boot, menus, the first minute of play): a longer, deeper
  profile once the scene-driven pad exists (TEST-GAMES.md). Procedure in YABANJIN.md.
- **Build flags, measured (2026-11-20):** the core is already `-O3`; `-mcpu=cortex-a55` against the
  `arcs` target's (then `h700`) `-mcpu=cortex-a53`, on the device in A53/A55/A55/A53 order, seven
  heavy games: within 1.6 % either way on every game (Batsugun, Radiant Silvergun, Daytona, Panzer
  Dragoon II, Fighters Megamix, VF2, Fighting Vipers), less than the clock's own swing. At 70-73 C
  the RK3566 ran at 1.1-1.6 GHz throughout. In PGO+LTO builds at a locked 1.104 GHz (2026-11-25),
  the A55 build was 0.3-1.3 % faster in 11 of the 14 timing games and 0.2-0.5 % slower in Marvel vs.
  SF, VF2 and X-Men vs. SF (the games code layout moves most): the build is tuned for the A55 since.
- **Worker priority (2026-11-20):** `yabanjin_worker_priority` (then `yabadabadoo_`) low against
  normal, five heavy games at a locked 1.104 GHz, ABBA: within 0.6 % on every game (noise). Panzer
  Dragoon Saga's wait for its rotation layer (3.1 ms on one thread) isn't scheduling: it needs the
  layer split across threads by lines. fix55 PGO+LTO timed the same as fix54's (the two functions
  without a profile cost nothing).
- **NEON for Titan's compositing, tried (2026-11-21), dropped:** four pixels at a time in both loops
  (the simplified one, and the per-pixel one with its opaque top pixels; a group with a blend,
  shadow or line colour fell back to the scalar code), exact against the scalar code on random
  scenes. On the device, compositing threads' time a frame, scalar against NEON: Burning Rangers
  2.52 / 2.69 ms, Fighting Vipers 2.95 / 4.3-5.3, VF2 3.03 / 4.5, Radiant Silvergun 2.72 / 3.43,
  Panzer Dragoon Saga 1.33 / 1.39, Daytona 2.70 / 2.56. The in-order A55 waits on each load, compare
  and lane test, where the scalar loop stops at the first opaque row.
- **Profiled** (core built with `-DYAB_PROFILE`, run with `YAB_PROF_FRAMELOG`, last 1,800 frames):
  - Marvel vs. SF: 14.8 ms, 10 % of frames over 16.7. The SCU DSP costs 2.4 ms doing real work
    (pixel data through MC0-MC3, about 43,000 instructions a frame); part of that figure is the
    profiler's own clock reads (2,630 calls a frame). The interpreter lost some writes and branches
    (f3e19dbb, 7 % on the PC). VDP1 thread 3.2 ms; the rest is the SH-2s.
  - Fighting Vipers 8.9 ms (6 % over), Virtua Fighter 2 10.2 ms (4 % over): VDP2 layer drawing on
    the worker threads (about 6 ms) and priority compositing (3 ms). Spikes, not the mean.
  - Dragon Force II 11.0 ms, never over: one large NBG1 layer (4.4 ms).
- **Profiled again (2026-11-20, fix54 with -DYAB_PROFILE, 1.104 GHz locked, bench runs):** the main
  thread 6.1-9.6 ms a frame. Its parts: the SH-2s' recompiled code and the rest 2.0-4.6 ms (Virtua
  Racing 4.6, VF2 4.0, Fighting Vipers 3.5); Titan's compositing on the main thread 0.6-2.2 ms (and
  0.8-3.0 ms on its threads); waiting for the layer threads 0.1-2.7 ms (Panzer Dragoon Saga 2.7: its
  layers take 4.0 ms of thread time, the rotation layer); draining the sound queue 0.1-0.6 ms, but
  1.9 ms in Burning Rangers (its sound work 5.4 ms of thread time with the DSP); HBlank's per-line
  capture 0.2-1.2 ms (Radiant Silvergun 1.2). Burning Rangers' drains are 1.0 ms since the sound
  DSP's recompiler (the DSP's work halved; they wait for the frame's sample rendering, which an SH-2
  access to sound RAM needs done). Per-game logs: `plastron/out/saturn/bench/prof54/`.

### Play and builds

- **A core kept loaded between games:** the leaks (the SH-1 buffers, since removed with the SH-1;
  OSD messages) and the pages of buffers kept for the next game (Titan, the recompiler's code buffer
  and memory map).
- **Android build:** the NDK build with the ARM64 recompiler (branch `android`, 1e70c972) runs in
  RetroArch on Bap's crDroid tablet (RECORDS.md).
