# Yabanjin: open findings

What is known about each open problem: games that misbehave, differences from the references, speed
and sound left on the table, candidates, and games outside the test set. The one-line list is in
[README.md](README.md), under Plans and Known issues; what the code does is in
[DEVELOPMENT.md](DEVELOPMENT.md). The bench is the 98 test games run headless, a picture every 300 frames
and a hash of every second of sound; it runs on the ARC-S, under QEMU (the ARC-S build's
instructions, a run repeating exactly) and on a PC.

## Games that don't work or play wrong

- **Waku Waku 7:**
  - ROUND 1 / FIGHT and the fighters' shadows flicker at the start of a fight. The game draws the
    shadows on alternate frames (two lists, 131 and 103 commands, a frame change each frame), a
    30 Hz see-through on a CRT; Mednafen's frames alternate the same (126 of 450 frames of a
    fight). It shows as flicker when the display repeats a refresh (an ARC-S session log: 200 of
    4,632 refreshes repeated, 22 long gaps), which breaks the alternation. To look at: the
    device's pacing in a fight; else a frame-blend option for such games.
  - Its voices sound brighter than Mednafen's. Against Mednafen's sound recording of the same
    scene, with the block sound model that d356's per-sample one replaces: no clipping, a little
    quieter, but 1.3-4x Mednafen's share of energy above 5 kHz; sample interpolation (Mednafen's
    linear, 6 fraction bits; 165a391d) is a small part of it. The per-sample model is unmeasured.
  - At the character select Mednafen stops the music on the pick, 0.7 s of silence, then "RAI!"
    alone; Yabanjin keeps the music over the voice. If that music is CD audio, its stop comes
    late (CD timing, below). To look at: what plays the select music (CD audio or the SCSP), and
    the voice clip compared alone.
  - Ymir forces the SH-2 cache for "flickering sprites"; none shows in a 24-frame fight sample,
    and Yabause's cache model shows only two stale reads at a load.
- **X-Men vs. Street Fighter, a super on Ryu's stage:** a narrow dark strip between the canopy and
  the trunk at the top centre during the super; uncompared with Mednafen on that stage.
- **Die Hard Trilogy's loading screen:** the red DIE HARD TRILOGY (NBG1, map 0x60000, priority 7)
  shows the big blue LOADING's glyphs over "HARD TRI", flickering, then "TRI" blank (PC build,
  frames 3030-3090): the game rewrites NBG1's tiles while the screen is up. Colour offset is 0
  there and TVMD has the display on. Mednafen (60-frame samples) shows the title clean, with the
  small LOADING (NBG3) under it, and black between the screens: the tile writes land while its
  display is dark. So the CD data arrives at another point against the display, as with
  Discworld's logos. The game plays on to LEVEL 1 GARAGE either way. To look at: Mednafen's frames
  one by one across that stretch, and when its tile writes come.
- **Discworld's studio logos:** each runs shorter than Mednafen's at boot (the next logo's CD play
  comes 4-12 s later there; Ymir is like Yabanjin), so their sounds are cut sooner.
- **Theme Park:** its intro movie is cut short. Mednafen plays it, with the SH-2 cache emulated
  for that game.
- **Marvel Super Heroes vs. Street Fighter:** wrong colours when the intro is skipped, seen once.
- **Assault Suit Leynos 2:** missions past the first are unchecked; Ymir's notes have a VDP2 fix
  for sprite data with the 0x8000 value.
- **Exhumed's other releases** (Powerslave, the Japanese one) and Clockwork Knight 2 past its
  movies: unchecked.
- **Grandia:** the end of disc 1 hangs in Mednafen without its full cache and its VDP1 VRAM 0x5000
  fix; no save reaches that point here. Baku Baku Animal's Movie Viewer (Ymir: cache) is unchecked
  as well.
- **Dragon Force II:** a 100 against 100 battle is unchecked in play (Ymir: a jump to 0 without
  the cache; the slave's code page is kept, f88e11e8).
- **Dark Savior's data-array stand-in** (`libretro.c`, `data_array_standin`): the one per-game
  entry of its kind; the game's map scan reads the SH-2 cache's data array, which Mednafen
  emulates.
- **Bench pictures to compare by eye with Mednafen's:** Gex (Mednafen reads two files near frame
  4100, Yabanjin none) and Soukyuu Gurentai (near frame 2500).

## CD timing

Every CD timing change shifts nearly all the bench's games, so each is checked against Mednafen
game by game.

- **The data-play seek:** on the bench (3,600 frames) most games get less far with it than without.
  Rockman X3 and Marvel Super Heroes reach play when run to 6,600 frames (Rockman X3's first stage
  near frame 4,200, Mednafen's near 5,400). Whether loads feel right in play is unchecked.
  MiSTer's seek table (Main_MiSTer `support/saturn/saturncdd.cpp`, `CalcSeekDelay`: n drive
  reports of 13.3 ms, 2 within 4 sectors, else distance / 2,000 clamped to 4-13, +20 past 10,000
  sectors, +27 to another track, +2 going back) is faster for short seeks (27-53 ms against 80 ms
  and more): a candidate if loads feel slow, where Mednafen's timeline is the one Yabanjin matches
  command for command.
- **The drive model's bench flags:** a few more silent or black seconds in nine games than with
  the model before it, unchecked against Mednafen. The games it flags as "end still" all play on
  when run to 6,600 frames.
- **The pause before Discworld's logos** (Seek 0xFFFFFF) and the three games above (Discworld, Die
  Hard Trilogy, Waku Waku 7's select music) are the cases to recheck after any change here.

## Differences from the chips, no game known to need them

- **Recompiler, LDC to SR:** an interrupt is taken one instruction early after LDC to SR (the SH-2
  blocks interrupts for the instruction after LDC, LDS, STC and STS).
- **Recompiler, a store over code later in the same block:** the block runs the old instruction
  until it is left (4 of the 5 differences `sh2fuzz` finds against Mednafen and Ymir). A loop that
  rewrites itself inside one block runs stale code.
- **An invalid opcode or a branch in a delay slot** raises the slot illegal instruction exception
  on the chip (vector 6, the branch's target stacked: SH7604 hardware manual 4.5.3); neither SH-2
  core does (the fifth `sh2fuzz` difference).
- **Recompiler, smaller:** the first pass reads the previous block's length when it decides whether
  a literal lies inside the block (the effect is cancelled where register jumps are resolved, the
  root left); `ds_assemble_entry`'s assertion `internal_branch(ba[i]+2)` is unchecked in debug
  builds; a conditional delayed branch followed at once by a branch is handled only when not taken.
- **Titan's fast compositor and per-line priorities:** layers take their priority per line
  (1ebcb09f, Need for Speed's cockpit), but `TitanRenderLinesSimplified` sorts whole layers by the
  frame's registers. Need for Speed takes the per-pixel path (colour calculation on); a game that
  changes a priority mid-frame with nothing else forcing that path sorts wrong. The fix: the
  per-pixel path when any line's PRINA, PRINB or PRIR differs from the frame's.
- **SH-2 DMA, write notice:** `dma_tick` passes `*DAR + dst_increment` as the length to
  `SH2WriteNotify`, so a stepped SH-2 DMA invalidates far more compiled code than it wrote. A cost
  only.
- **Colour RAM mode 0 mirror:** Ymir and Mednafen write both halves of colour RAM in mode 0 (1,024
  colours); Yabanjin writes one (a commented-out mirror in `Vdp2ColorRamWriteWord`). Mirroring as
  they do breaks Sega Rally's title and menu colours (pale, black text) and fixes nothing seen, so
  the order of RAMCTL writes and colour RAM writes there comes first.
- **VDP2:** colour calculation left on at ratio 0 (Steamgear Mash, The Lost World, Saturn
  Bomberman's sprites a step off), colour RAM mode 1 in high resolution, extended colour
  calculation; Soukyuu Gurentai is 1.6 % slower with the colour offset after colour calculation,
  cause not established.
- **VDP1:** end codes on texels a shrink skips, a 64- or 128-colour dot of 0 with a colour bank of
  0 (written on the chip), the filling dots of slanted Gouraud lines, mode 5 (the references
  differ).
- **SCSP:** KYONEX is taken a line at a time (the chip: the next sample); key off's envelope step;
  slots 26-31 a sample late; SBCTL on an ended waveform; noise with SDIR; addresses past 512 KB;
  FM beside a reverse loop.
- **SCU DSP:** the PC after END reads one less than on Mednafen and Ymir (1 for an END at 0, they
  read 2; YabauseUT's DSP Execution and MVI tests fail on it). The hardware has the next
  instruction fetched; a restart without a PC load runs it on both, so only the read differs. Its
  speed against the HBlank timer is 0.3 % short (0xB387 against 0xB40F; Ymir fails that test too).
  The other differences left by choice are listed in the commit that brought Mednafen's conditions.
- **68000:** address errors are not raised. A counter the idle skip steps (NiGHTS' 0x7864) drifts a
  step now and then; nothing in the 98 games reads it.
- **YabauseUT, the rest:** the pad interrupt (Mednafen passes, Ymir fails) and the slave SH-2's
  interrupts (the references disagree with the test and each other); the VDP1 and VDP2 sections
  send pictures, uncompared with Mednafen's and Ymir's; the CD block's own tests need the full
  disc, with its Mode 2 track and CD audio.

## Shortcuts and timing sensitivity

- **The SH-2's idle skipping** changes 14 games' pictures and 37 sounds on the bench against a run
  without it; nothing found wrong. 22 games resume up to one loop pass early (the cycle remainder
  dropped); 11 see the 68000's answer up to half a line sooner, because an unskipped polling loop
  pays the SCSP's 24 wait cycles a read over several slices and a skipped slice reads once (Sega
  Rally among them); Dragon Force II has the early resume in a forward-branch loop. Five are
  unexplained: Virtual Hydlide (narrowed to its wait for the SMPC's status flag at 0600ea88),
  NiGHTS, Astal, Wipeout and Soviet Strike.
- **The two SH-2s taking turns at every cycle check** (`YAB_DRC_TINY=1`) changes 16 games' pictures
  and 22 sounds: Burning Rangers, Dragon Ball Z Idainaru, Gex, Guardian Heroes, Magic Carpet, Manx
  TT, NiGHTS, Panzer Dragoon II, Sonic R, Soviet Strike, Virtua Fighter 2, Kids and Remix, Virtua
  Racing, Virtual Hydlide, X-Men vs. SF. Each is a scene to compare with Mednafen frame by frame.
  Three crashed once each in that mode under QEMU (Dragon Ball Z near frame 4680, Guardian Heroes
  near 2600, X-Men near 3240) and not in ten reruns: a race in a stress mode, or QEMU's.
- **The interpreter** (`YAB_SH2_INTERP=1`, tenth-line slices): 96 games reach the same scenes as on
  the recompiler, 90 with other pictures and all 98 with other sound (another timing model moves
  every game). Astal and Soviet Strike stay black from the start; in the PC build Resident Evil
  stops after the SEGA logo (black, garbage on the top line) where the recompiler reaches the
  title.
- **Duke Nukem 3D and Quake** give other pictures on the ARC-S than under QEMU (from frames 1500
  and 900), the same in every run on each. Nothing in the emulation follows host time but the
  SMPC's clock (discs are read synchronously, every frame emulated in full). The check: the timing
  games paced at 60 a second (handover's `REALTIME=1`) against unpaced runs, pictures compared.

## Sound

- **A constant offset in silence** (-5 in Waku Waku 7, about -16 in Grandia; Mednafen 0): likely
  the effect DSP's outputs at -1. Unmeasured with the effect DSP that matches Mednafen's bit for
  bit.
- **Final Fight Revenge and Panzer Dragoon Saga** are 1.14x and 1.26x louder with the per-sample
  model than with the block model, the only two of the 98 (the block model is 1.6-1.7x Mednafen's
  level in the others): their levels against Mednafen's are unmeasured.
- **By ear, unchecked with the per-sample model:** Burning Rangers' busy scenes (output at full
  scale with the block model) and Dragon Force II's dialogue (about 1.5x Mednafen's level with it).

## Speed

Figures are from the ARC-S at a locked 1.104 GHz unless said, the frontend stopped and the screen
off.

- **What a timing is worth.** Runs of one core made minutes apart differ by up to 0.15 ms a frame
  (X-Men vs. SF, frames 600-2700: 11.64 and 11.80 ms from two builds of the same source), so cores
  are compared in rounds, the order rotated, four rounds; one round's spread is then 0.03-0.10 ms.
  Code layout alone moves a plain build by 2 %: the hot C helpers (`get_addr`, `verify_code`,
  `dyna_linker`) moving 0x50-0x90 bytes takes X-Men vs. SF from 11.45 to 11.70 ms.
  `-falign-functions=64` takes that lottery out of plain builds (11.41 and 11.42 ms) and changes
  nothing in the PGO+LTO build (the 14 timing games within 0.9 %), so it is not in the build. A
  cost under 2 % in a plain build means nothing without a control of the same size.
- **Burning Rangers** (0.5.3; a recorded session of 24,426 frames replayed):
  - Every block of the two pages the game rewrites compares its source on entry (6,600 a frame,
    7 % with the 200 failures' lookups on top). Keeping the pages protected needs the data stores
    beside the code cheap (3,000 to 4,000 a frame through the store stub and `invalidate_addr`),
    then the rewritten blocks switched between their forms as clean entries.
  - MAC.L and MAC.W are C calls (4.3 %). The VDP1 timing model's walk is 8.5 %.
- **Marvel Super Heroes vs. Street Fighter in play:** 59.9 fps from a mid-fight state. The
  per-sample sound runs on the emulation thread, 1.5 ms a frame: the game's sound driver raises
  main CPU interrupts from the sound side (bit 5, the 68K's own request through MCIPD, every 20
  frames or so) and polls the slot monitor hundreds of times a frame, and the sound thread's
  pipeline turns off at the first such interrupt. A split (the 68K and the timers exact on the
  emulation thread, the synthesis one line behind on another, the line's register writes
  journaled, a monitor read waiting for the line before) is exact, byte for byte under QEMU in
  Marvel vs. SF, X-Men vs. SF, Burning Rangers and Grandia, and slower: 55.5 and 55.0 fps against
  57.9 and 57.2 without (plain builds, the performance governor), since the driver reads the
  monitor about 2.6 times a line and each read waits for the other thread. What could work: the
  slots' addressing and envelopes stepped on the emulation thread too (the monitor answered
  there), only the sample fetch, interpolation, mixing and DSP on the thread; worth it only if
  those are most of the time (a profile of `generate_sample` first). Per frame of its bench run:
  684 monitor reads, 698 68K register writes, 1,919 68K sound RAM writes.
- **The SCU DSP recompiler's next step** (flags worked out only where read, counters in host
  registers): the compiled code is 4 % of a Marvel vs. SF fight's frame, under 0.6 ms to save
  there; Grandia's movie has about 2 ms of its 10.7 ms frame left in the DSP (20 cycles an
  instruction).
- **Dirty blocks reached by indirect jumps:** a block whose page lost its protection stays entered
  through its check (the hash table holds the dirty stub) until `clean_blocks` restores it, which
  needs the page protected again. Re-protecting pages quiet for a while (once a frame, 64 pages in
  turn, each dirty block's source compared) gives Fighters Megamix -2.5 %, but X-Men vs. SF +37 %
  and Grandia +30 % (their many dirty blocks compared every frame): not taken.
- **The code buffer at 32 MB** (`TARGET_SIZE_2` 25): X-Men vs. SF, a plain build, 11.53 -> 11.41 ms
  (it recompiles enough to wrap 16 MB); 16 MB more RAM in a game that fills it. Unmeasured in the
  PGO+LTO build.
- **Moved rows on every NBG:** the reuse the zoomed screens have, for unzoomed NBG0 and NBG1 and
  for NBG2 and NBG3: -1.5 % at best (Dino Island), Marvel vs. SF +0.3 %, as the copy runs on one
  thread before the band workers draw. Worth another look if the copy moves to the workers.
- **The band workers' losses:** Duke Nukem 3D and Quake +1.5-1.8 %, Radiant Silvergun +2.6 %
  against no workers: the emulation thread's waits for the sound thread with seven busy threads.
- **From the profiles:** the rotation layer split across threads by lines (Panzer Dragoon Saga's
  wait for it, 3.1 ms on one thread); Radiant Silvergun's HBlank capture (1.2 ms).
- **The decoder kept to reachable addresses:** blocks decode past unconditional branches into
  literal pools, which `keep_as_code`, the delay-slot scan and the illegal-opcode checks each
  patch.
- **`retro_serialize_size`** runs a whole save to learn the size, and `retro_serialize` saves into
  a buffer of its own and copies it: a cost with rewind or run-ahead only.
- **`Vdp2HBlankOUT`** copies all of VDP2's registers every line; a copy only after a write changed
  them would do.
- **The 68000:** upstream Musashi's fixes after 3.4 (STOP and interrupts, prefetch, cycle counts of
  shifts, MUL, PEA and TRAP, address errors, reset) are not in. Moira (MIT, C++, vAmiga's core) is
  the alternative: the 68K costs 0.2 ms a frame, and bus-exact timing matters only with the 68K
  and the SCSP sharing sound RAM modelled.
- **Fast forward:** a woven interlaced screen is drawn in full on hidden frames (Virtua Fighter 2,
  Fighting Vipers: 9.09 ms a frame either way; with Bob its hidden fields are skipped). The first
  field of an interlaced screen that follows a hidden frame repeats its own lines where the frame
  before's would be. One hidden frame of Burning Rangers stalled for 79.7 ms in play, cause
  unknown.
- **Heat:** after half an hour of play the RK3566 sits near 70 C, its first trip point, and runs at
  1.1-1.4 GHz. The trip points are the system's; the core's part is headroom at those clocks.

## x86-64 and other hosts

- **Two differences from the ARM64 build.** Of the 239 picture hashes of the Burning Rangers
  recording the x86-64 build gives eight others (frames 21,180, 21,300, 21,360, 22,140, 22,380,
  23,400, 23,700, 23,880), the same eight in every run, pinned to one CPU, with the VDP1 split
  forced and with FMA: 7 to 376 dots, polygon edges a dot off and one small polygon, so a
  coordinate the x86-64 recompiler computes differently, not a race. King of Fighters '96's last
  second of bench sound (frame 3,540) differs from run to run on the PC. Until both are
  explained a plain `make` on x86-64 builds the interpreter and the recompiler takes `DYNAREC=2`.
- **The recording's first picture hash** (frame 60) differs in every replay on any host: a black
  picture, 352 wide in the recording and 320 in a replay. The renderer keeps the last picture's
  size while the display is off, and that size is not in a save state.
- **The frontend's own replays** of that recording differ in 0, 0, 7 and 1 pictures beyond frame
  60 across four runs; no headless run repeats it.
- **Windows:** the backend and the linkage assume the System V convention (arguments in rdi, rsi,
  rdx, rcx; r8 and r9 saved by `emit_call`). Win64 passes rcx, rdx, r8, r9, wants 32 bytes of
  shadow space, and keeps rsi and rdi: `emit_call`, the helpers in `linkage_x64.s` and the frame
  loop's calls need a second form, and `mprotect` becomes `VirtualProtect`. The interpreter build
  with MinGW-w64 comes first.
- **Hosts that refuse writable and executable memory** (macOS, SELinux's `execmem`, newer Android
  devices): the SH-2 recompiler `mprotect`s a static buffer RWX and the DSP recompilers `mmap`
  RWX. The robust way is a dual mapping (`memfd_create` or ashmem, mapped once writable and once
  executable at another address), each recompiler writing through one and running from the other:
  the buffers allocated through one helper, the code that stores into the buffer and patches links
  using the writable view, `__builtin___clear_cache` on the executable one. A shadow stack (CET)
  would refuse the return addresses `verify_code` and the BIOS hooks drop; Linux turns none on by
  default.
- **Android, the rest:** the scheduler policy call (`SCHED_BATCH` for the sound thread) needs a
  guard; the bench's games are unrun on a device (the harness builds as a command-line binary
  over adb).
- **MAC.W on x86-64** always goes through `DynarecMacW`; ARM64 has the unsaturated case in
  assembly.
- **The DSP recompilers** compile to nothing off AArch64 (`SCU_DSP_A64`, `SCSP_DSP_A64`) and the
  interpreters run, exact. A port is a new emitter beside `a64_emit.h` with the same structure,
  worth it only if a desktop's fast forward needs it.

## Play, beyond the bench

- **A core kept loaded between games** (a frontend that never unloads one). Unmeasured on the
  device: `MemAvailable` and the frontend's resident memory after each game of one session, across
  several cores; and the bench's pairs of games run one after another, which the PC covers only
  in part (the cache effects and the VDP1 every-frame list run on the recompiler). glibc keeps
  7 MB of freed memory after Marvel vs. SF on the PC, which a `malloc_trim(0)` in the frontend
  after each unload returns.
- **Saves:** internal backup RAM and the cartridge's backup memory across a reboot and a core
  update are unchecked.
- **Ports 2-4:** a second pad joining mid-game is unchecked in play (Virtual On passes its device
  select with one pad and the other ports empty).
- **Other controllers:** the 3D Control Pad's analog mode (NiGHTS), light guns (Virtua Cop, The
  House of the Dead) and the mouse are not offered; the light-gun games run with a pad.
- **PAL:** only Rayman and Exhumed run at 50 Hz in the test set.
- **ST-V:** the EEPROM is not kept between starts, so high scores and settings reset. Critter
  Crusher's hammer and Groove on Fight's static are to compare with Mednafen. The 315-5881 and
  315-5838 chips are not modelled (Final Fight Revenge, Astra SuperStars, Decathlete, Steep Slope
  Sliders), nor are the sets Mednafen marks as not working; the two split clones need a merged
  set, or the parent's zip read.

## Candidates

- **From YabaSanshiro's notes**, only if a game shows the symptom: CD "Play" with every field "no
  change" should not restart reading (Tenchi o Kurau II); VDP1 draw-end timing for Astal, Die Hard
  Trilogy, Sonic Jam; Lunar's text box if it jumps in play. The SH-2's stores to sound RAM must
  stay ordered with the threaded sound CPU's (Techno Motor's mailbox). Its notes on Area 51 and
  Cyberia are about its replacement BIOS.

## Games outside the test set

From the references; each needs its disc. Mednafen's "fixes game hang" entries are games it runs
with full SH-2 cache emulation, so the first test for each is Yabause's cache model with stale
reads logged, which Yabanjin's builds leave out.

- Mednafen, full cache: Virtua Cop 2 (Europe), Rampage World Tour, Revolution X, Real Sound,
  Yuukyuu Gensoukyoku, Gal Jan.
- Ymir, forced cache: Hissatsu! and Olympos (crash).
- Ymir, slow VDP1: Jikkyou Oshaberi Parodius (no boot there; past its logos here, every VDP1 list
  being timed), 3D Baseball, Fishing Koushien II, Funky Fantasy; Sekai no Shasou kara (invalid
  VDP1 commands).
- Christmas NiGHTS (CD filters), Snatcher (VDP2 windows).
- The others these lists name are in the test set: WipEout, Albert Odyssey, World Series Baseball,
  Baku Baku Animal, Dragon Ball Z Idainaru Dragon Ball Densetsu, Steamgear Mash, Area 51,
  Clockwork Knight 2, Magic Carpet, Virtua Cop.
