# Yabanjin: open findings

This file holds what is known about each open problem:

- games that misbehave;
- differences from the references;
- speed and sound left on the table;
- candidates;
- games outside the test set.

The one-line list is in [README.md](README.md), under Plans and Known issues. What the code does is
in [DEVELOPMENT.md](DEVELOPMENT.md).

The bench is the 98 test games run headless. It takes a picture every 300 frames and a hash of every
second of sound. It runs in three places:

- on the ARC-S;
- under QEMU, which runs the ARC-S build's instructions, and where a run repeats exactly;
- on a PC.

## Games that don't work or play wrong

These were seen on builds before 0.5.3 and are still to check on it.

- **Magic Carpet (USA), its speed:** its game loop runs about a fifth faster than in Mednafen and
  Ymir. Its 3D view changes 39 times in 200 frames here, 32 in both. The panel's icons blink every
  3 frames here and every 4 on Mednafen, and the pause stops them at another point. Memory timing is the
  lead: see the candidates from 5thPlanet's notes.
- **Waku Waku 7, the shadows:**
  - ROUND 1 / FIGHT and the fighters' shadows flicker at the start of a fight.
  - The game draws the shadows on alternate frames: two lists, of 131 and 103 commands, with a
    frame change each frame. On a CRT this is a 30 Hz see-through.
  - Mednafen's frames alternate the same way (126 of 450 frames of a fight).
  - It shows as flicker when the display repeats a refresh, which breaks the alternation. An ARC-S
    session log has 200 of 4,632 refreshes repeated, and 22 long gaps.
  - To look at: the device's pacing in a fight. Failing that, a frame-blend option for such games.
- **Waku Waku 7, the voices:**
  - Its voices sound brighter than Mednafen's.
  - The measurement is against Mednafen's sound recording of the same scene. It is of the block
    sound model, which d356's per-sample model replaces.
  - It shows no clipping and a slightly lower level, but 1.3-4x Mednafen's share of energy above
    5 kHz.
  - Sample interpolation is a small part of it (Mednafen's is linear, with 6 fraction bits;
    165a391d).
  - The per-sample model is unmeasured.
- **Waku Waku 7, the select music:**
  - At the character select, Mednafen stops the music on the pick. Then come 0.7 s of silence, then
    "RAI!" alone.
  - Yabanjin keeps the music over the voice.
  - If that music is CD audio, its stop comes late (CD timing, below).
  - To look at: what plays the select music (CD audio or the SCSP), and the voice clip compared
    alone.
- **Waku Waku 7, the SH-2 cache:** Ymir forces the SH-2 cache for "flickering sprites". None shows
  in a 24-frame fight sample. Yabause's cache model shows only two stale reads at a load.
- **X-Men vs. Street Fighter, a super on Ryu's stage:** a narrow dark strip shows between the canopy
  and the trunk, at the top centre, during the super. It is uncompared with Mednafen on that stage.
- **Discworld's studio logos:** each runs shorter than Mednafen's at boot, so their sounds are cut
  sooner. On Mednafen the next logo's CD play comes 4-12 s later. Ymir is like Yabanjin.
- **Theme Park:** its intro movie is cut short. Mednafen plays it, with the SH-2 cache emulated
  for that game.
- **Marvel Super Heroes vs. Street Fighter:** wrong colours when the intro is skipped, seen once.
- **Assault Suit Leynos 2:** missions past the first are unchecked. Ymir's notes have a VDP2 fix
  for sprite data with the 0x8000 value.
- **Exhumed's other releases** (Powerslave, the Japanese one) are unchecked. So is Clockwork
  Knight 2 past its movies.
- **Grandia:** the end of disc 1 hangs in Mednafen without its full cache and its VDP1 VRAM 0x5000
  fix. No save reaches that point here.
- **Baku Baku Animal's Movie Viewer** (Ymir: cache) is unchecked as well.
- **Dragon Force II:** a 100 against 100 battle is unchecked in play. Ymir has a jump to 0 there
  without the cache. The slave's code page is kept (f88e11e8).
- **Dark Savior's data-array stand-in** (`libretro.c`, `data_array_standin`) is the one per-game
  entry of its kind. The game's map scan reads the SH-2 cache's data array, which Mednafen
  emulates.
- **Bench pictures to compare by eye with Mednafen's:**
  - Gex: Mednafen reads two files near frame 4100, Yabanjin none.
  - Soukyuu Gurentai, near frame 2500.

## CD timing

Every CD timing change shifts nearly all the bench's games, so each is checked against Mednafen
game by game.

- **The data-play seek:**
  - On the bench (3,600 frames), most games get less far with it than without.
  - Rockman X3 and Marvel Super Heroes reach play when run to 6,600 frames. Rockman X3's first
    stage comes near frame 4,200, and Mednafen's near 5,400.
  - Whether loads feel right in play is unchecked.
- **MiSTer's seek table** is a candidate if loads feel slow.
  - It is in Main_MiSTer's `support/saturn/saturncdd.cpp`, `CalcSeekDelay`.
  - A seek takes n drive reports of 13.3 ms. n is 2 within 4 sectors. Otherwise n is the distance
    / 2,000, clamped to 4-13, +20 past 10,000 sectors, +27 to another track, +2 going back.
  - It is faster for short seeks: 27-53 ms against 80 ms and more.
  - Mednafen's timeline is the one Yabanjin matches command for command.
- **The drive model's bench flags:**
  - Nine games have a few more silent or black seconds than with the model before it. This is
    unchecked against Mednafen.
  - The games the bench flags as "end still" all play on when run to 6,600 frames.
- **The cases to recheck after any change here:**
  - the pause before Discworld's logos (Seek 0xFFFFFF);
  - the two games above: Discworld, and Waku Waku 7's select music.

## Differences from the chips, no game known to need them

- **Recompiler, LDC to SR:** an interrupt is taken one instruction early after LDC to SR. The SH-2
  blocks interrupts for the instruction after LDC, LDS, STC and STS.
- **Recompiler, a store over code later in the same block:** the block runs the old instruction
  until it is left. A loop that rewrites itself inside one block runs stale code. This is 4 of the
  5 differences `sh2fuzz` finds against Mednafen and Ymir.
- **An invalid opcode or a branch in a delay slot:** the chip raises the slot illegal instruction
  exception. That is vector 6, with the branch's target stacked (SH7604 hardware manual 4.5.3).
  Neither SH-2 core does. This is the fifth `sh2fuzz` difference.
- **Recompiler, smaller:**
  - The first pass reads the previous block's length when it decides whether a literal lies inside
    the block. The effect is cancelled where register jumps are resolved. The root is left.
  - A conditional delayed branch followed at once by a branch is handled only when not taken.
- **Titan's fast compositor and per-line priorities** (hosts without NEON; ARM64 builds don't use it):
  - Layers take their priority per line (1ebcb09f, Need for Speed's cockpit).
  - But `TitanRenderLinesSimplified` sorts whole layers by the frame's registers.
  - Need for Speed takes the per-pixel path, because colour calculation is on.
  - A game that changes a priority mid-frame, with nothing else forcing that path, sorts wrong.
  - The fix: the per-pixel path when any line's PRINA, PRINB or PRIR differs from the frame's.
- **SH-2 DMA, its time:** a transfer is done at once. libyaul's cpu-dmac counts 65,287, 48,333 and
  27,658 timer ticks for a megabyte by bytes, words and longs on Mednafen, and 0 to 21 here.
- **The SCU DMA:**
  - It takes less time than Mednafen's: 45 ticks against 140 in libyaul's vdp1-balls.
- **libyaul's smpc-rtc reads the clock before it is there.** The SMPC returns the time, but the program
  reads it once, before its first INTBACK's collection ends. Neither a SCU DMA four times slower nor the
  SH-2's wait cycles on the B-bus change that. What makes the program get there sooner than on Mednafen
  is not found. Mednafen holds INTBACK busy for 92 + 952 SMPC clocks at 4 MHz, about 261 µs, before
  the peripherals' phase.
  - StrikerX3's SCU DMA test, every setting run by itself. The usual strides match Mednafen's bytes at
    any offset and length: 2 to the B-bus, 4 to work RAM. So do the others with aligned addresses and
    lengths, apart from a stride of 2 to work RAM. The others with an unaligned address or a length
    that isn't a multiple of 4 differ.
- **The product code T-99901G** is the Real Bout Garou Densetsu demo's and libyaul's own. So a program
  built with libyaul gets that demo's 1 MB cartridge (`rom_cart_for_disc`, `libretro.c`).
- **SH-2 DMA, write notice:** `dma_tick` passes `*DAR + dst_increment` as the length to
  `SH2WriteNotify`. So a stepped SH-2 DMA invalidates far more compiled code than it wrote. This is
  a cost only.
- **Colour RAM mode 0 mirror:**
  - Ymir and Mednafen write both halves of colour RAM in mode 0 (1,024 colours).
  - Yabanjin writes one. The mirror is commented out in `Vdp2ColorRamWriteWord`.
  - Mirroring as they do breaks Sega Rally's title and menu colours (pale, black text), and fixes
    nothing seen.
  - So the order of RAMCTL writes and colour RAM writes there comes first.
- **VDP2:**
  - Colour calculation left on at ratio 0 (Steamgear Mash, The Lost World, Saturn Bomberman's
    sprites a step off).
  - Colour RAM mode 1 in high resolution.
  - Extended colour calculation.
  - Soukyuu Gurentai is 1.6 % slower with the colour offset after colour calculation. The cause is
    not established.
- **VDP1:**
  - End codes on texels a shrink skips.
  - A 64- or 128-colour dot of 0 with a colour bank of 0. The chip writes it.
  - Mode 5. The references differ.
- **SCSP:**
  - The 68K and the samples go a line at a time: two or three samples together, with one sample
    interrupt (bit 10) for them all, and a KYONEX in between taken by the line's first sample.
    - celeriyacon's scspadpcm counts 12 sample interrupts between a KYONEX and a correction of the
      slots' pitch, and so does libyaul's scsp-adpcm, with the same driver. Their ADPCM voices come
      out noisy here.
    - An experiment ran 256 cycles of the 68K, then a sample, in turn (sound thread and idle skip
      off). The voice at 14 s is then Ymir's, correlation 1.0000. Others differ still.
    - Doing it means a queue entry a sample, 44,100 a second for 15,700. No game is known to need it.
  - Key off's envelope step.
  - SBCTL on an ended waveform.
  - Noise with SDIR.
  - Addresses past 512 KB.
  - FM beside a reverse loop.
- **SCU DSP:**
  - The PC after END reads one less than on Mednafen and Ymir. For an END at 0 it reads 1, and
    they read 2. YabauseUT's DSP Execution and MVI tests fail on it.
  - The hardware has the next instruction fetched. A restart without a PC load runs it on both, so
    only the read differs.
  - Its speed against the HBlank timer is 0.3 % short: 0xB387 against 0xB40F. Ymir fails that test
    too.
  - The other differences left by choice are listed in the commit that brought Mednafen's
    conditions.
- **68000:**
  - Address errors are not raised.
  - The idle skip steps a counter, NiGHTS' 0x7864. It drifts a step now and then. Nothing in the
    98 games reads it.
- **YabauseUT, the rest:**
  - The pad interrupt: Mednafen passes, Ymir fails.
  - The slave SH-2's interrupts: the references disagree with the test and with each other.
  - The VDP1 and VDP2 sections send pictures. They are uncompared with Mednafen's and Ymir's.
  - The CD block's own tests need the full disc, with its Mode 2 track and CD audio.

## Shortcuts and timing sensitivity

- **The SH-2's idle skipping** changes 14 games' pictures and 37 sounds on the bench, against a run
  without it. Nothing is found wrong.
  - 22 games resume up to one loop pass early, because the cycle remainder is dropped.
  - 11 games see the 68000's answer up to half a line sooner, Sega Rally among them. An unskipped
    polling loop pays the SCSP's 24 wait cycles a read over several slices. A skipped slice reads
    once.
  - Dragon Force II has the early resume in a forward-branch loop.
  - Five are unexplained: Virtual Hydlide, NiGHTS, Astal, Wipeout and Soviet Strike. Virtual
    Hydlide's is narrowed to its wait for the SMPC's status flag at 0600ea88.
- **The two SH-2s taking turns at every cycle check** (`YAB_DRC_TINY=1`) changes 16 games' pictures
  and 22 sounds.
  - The games: Burning Rangers, Dragon Ball Z Idainaru, Gex, Guardian Heroes, Magic Carpet, Manx
    TT, NiGHTS, Panzer Dragoon II, Sonic R, Soviet Strike, Virtua Fighter 2, Kids and Remix, Virtua
    Racing, Virtual Hydlide, X-Men vs. SF.
  - Each is a scene to compare with Mednafen frame by frame.
  - Three crashed once each in that mode under QEMU: Dragon Ball Z near frame 4680, Guardian
    Heroes near 2600, X-Men near 3240. None crashed in ten reruns. It is a race in a stress mode,
    or QEMU's.
- **The size of the compiled code changes Burning Rangers' recorded session.** On the x86-64
  recompiler, 32 bytes of padding in every store stub change 3 of the replay's 239 compared
  pictures, with nothing else changed. The stubs that store data words themselves change one, at
  frame 19440, and the same stubs sent through the call give that picture too. The bench's 98 games
  show nothing of it. Which step depends on the code's size is unknown: the blocks' expiry in a
  session that recompiles 130 blocks a frame is the first suspect.
- **The interpreter** (`YAB_SH2_INTERP=1`, tenth-line slices):
  - 96 games reach the same scenes as on the recompiler.
  - 90 have other pictures and all 98 have other sound. Another timing model moves every game.
  - Astal and Soviet Strike stay black from the start.
  - In the PC build, Resident Evil stops after the SEGA logo (black, garbage on the top line). The
    recompiler reaches the title.
- **Duke Nukem 3D and Quake** give other pictures on the ARC-S than under QEMU, from frames 1500
  and 900. They are the same in every run on each.
  - Nothing in the emulation follows host time but the SMPC's clock. Discs are read synchronously,
    and every frame is emulated in full.
  - The check: the timing games paced at 60 a second (handover's `REALTIME=1`) against unpaced
    runs, with the pictures compared.

## Sound

- **A constant offset in silence:** -5 in Waku Waku 7 and about -16 in Grandia, where Mednafen has
  0. The likely cause is the effect DSP's outputs at -1. It is unmeasured with the effect DSP that
  matches Mednafen's bit for bit.
- **Final Fight Revenge and Panzer Dragoon Saga** are 1.14x and 1.26x louder with the per-sample
  model than with the block model. They are the only two of the 98. In the others, the block model
  is 1.6-1.7x Mednafen's level. The levels of these two against Mednafen's are unmeasured.
- **An interrupt the sound side raises from the queue is late.** With the sound thread on, the
  first interrupt for the main CPUs after a reset reaches them at the emulation thread's next
  touch of sound hardware, or 2,048 queue entries later at most, about two and a half frames.
  So does any raised by a 68K that sets MCIEB itself.
  - 14 of the 98 test games have one such interrupt in their bench run. King of Fighters '96 is
    the only one whose sound differs from the option off: one second of it, from frame 3540.
  - It is the same in every run, and on the ARM64 and x86-64 builds.
- **By ear, unchecked with the per-sample model:**
  - Burning Rangers' busy scenes. Their output is at full scale with the block model.
  - Dragon Force II's dialogue. It is about 1.5x Mednafen's level with the block model.

## Speed

Figures are from the ARC-S at a locked 1.104 GHz unless said, with the frontend stopped and the
screen off.

- **What a timing is worth.**
  - Runs of one core made minutes apart differ by up to 0.15 ms a frame. X-Men vs. SF, frames
    600-2700, gives 11.64 and 11.80 ms from two builds of the same source.
  - So cores are compared in rounds, with the order rotated, over four rounds. One round's spread
    is then 0.03-0.10 ms.
  - Code layout alone moves a plain build by 2 %. When the hot C helpers (`get_addr`,
    `verify_code`, `dyna_linker`) move by 0x50-0x90 bytes, X-Men vs. SF goes from 11.45 to
    11.70 ms.
  - `-falign-functions=64` takes that lottery out of plain builds (11.41 and 11.42 ms). It changes
    nothing in the PGO+LTO build: the 14 timing games stay within 0.9 %. So it is not in the build.
  - A cost under 2 % in a plain build means nothing without a control of the same size.
- **Burning Rangers** (0.5.3; a recorded session of 24,426 frames replayed):
  - The game rewrites two pages. Every block of those pages compares its source on entry. That is
    6,600 compares a frame, and 7 % with the lookups of the 200 failures on top.
  - The data stores beside code no longer cost a page its protection. Replayed on the x86-64
    recompiler, that takes the session's compares from 4,200 to 3,700 a frame, with 134 failures.
  - What is left is the two rewritten pages and the page before them, whose blocks run into them.
    Their blocks must switch between their forms as clean entries.
  - MAC.L and MAC.W are C calls (4.3 %).
  - The VDP1 timing model is 5.8 % of the hangar's samples on the ARC-S. Its walk alone is 0.44 ms
    a frame (2.8 %); it is at most 3.5 % in any timing game.
  - The emulation thread waited 2.3 ms a frame for the VDP1 threads in the hangar (frames
    20,400-22,200 of the replay, the ARC-S at 1.104 GHz): the buffer swap about 7 ms once in four
    frames, the fire's framebuffer reads 0.6 ms. The fire's 3,285 reads a frame mostly return at
    once. The game draws a small list, then its scene, every frame. The second VDP1 thread was
    chosen from the previous list's time, so the scene ran on one thread. Each kind of list now
    keeps its own history: the whole session goes from 10.71 to 10.00 ms a frame.
  - The scene's hottest drawing function is `QuadRevCM1Gouraud`, Gouraud-shaded quads in colour
    mode 1: 38 % of the VDP1 thread's samples.
- **The sound queue** (DEVELOPMENT.md, SCSP), a plain build against the build before it, four
  rounds, 14 games and the recorded Burning Rangers session:
  - Faster: Panzer Dragoon Saga 6.29 to 5.54 ms a frame, Panzer Dragoon II 6.82 to 6.03, X-Men
    vs. SF 8.67 to 7.83, Marvel vs. SF 8.58 to 7.87, Sega Rally 6.39 to 5.94, Quake 6.49 to 6.28,
    Grandia 8.61 to 8.33, Duke Nukem 3D 6.46 to 6.29, the recorded session 11.00 to 10.78.
  - Within 2 %: Metal Slug, Burning Rangers, Virtua Fighter 2, Daytona USA CE (6.84 to 6.91) and
    Fighters Megamix (6.47 to 6.56).
  - **Radiant Silvergun is slower, 8.34 to 8.90 ms.** Its driver reads every slot's monitor in
    turn, 6.8 reads a frame, and each read waits for all the samples queued. The 68K holds the
    first stage meanwhile, and the emulation thread spins on it: its CPU time goes from 4.78 to
    5.74 ms a frame. Stepping every slot it reads was slower still. Daytona USA CE reads the
    monitors the same way.
  - Marvel vs. SF and X-Men vs. SF make their samples on the sound thread. All threads together
    use 0.8 to 1.9 ms a frame more CPU there.
  - The frame's end still waits for the samples of the frame's last lines. Handing them out a
    few lines late would end that wait, and delay the sound by as much.
  - With the 68K and the timers on the emulation thread in every game, Grandia was 1.7 ms a frame
    slower and Duke Nukem 3D 0.35 ms: their drivers are never idle. So they stay on the sound
    thread.
  - `YAB_M68K_WAKE`, `YAB_M68K_SPIN` and `YAB_SCSP_LINE_WAKE` change Radiant Silvergun and
    Daytona USA CE by under 0.1 ms a frame.
- **Dirty blocks reached through the hash table or the linker:**
  - A block whose page lost its protection stays entered through its check. The hash table holds
    the dirty stub.
  - This lasts until `clean_blocks` restores it, which needs the page protected again.
  - Only changed code takes a page's protection now, or a DMA into it. Per frame of the bench
    runs on the x86-64 recompiler, the source compares went from 9,098 to 55 in Marvel vs. SF,
    4,507 to 3 in X-Men vs. SF, 6,852 to 0 in Grandia and 172 to 0 in Virtua Fighter 2. The
    stores their stubs make instead number 1,643, 2,787, 7,697 and 2,820 a frame.
  - On the ARC-S at 1.104 GHz, plain builds, four rounds: Marvel vs. SF goes from 10.38 to
    8.69 ms a frame, X-Men vs. SF from 9.64 to 8.67 and Grandia from 9.36 to 8.72. Virtua Fighter 2
    (9.12) and Panzer Dragoon II (6.87 and 6.85) stay. Burning Rangers' replayed session stays too:
    11.05 and 11.03 ms.
  - Marks per 64 bytes would not do: 35 to 62 % of those stores in the first three games land in
    a 64-byte line that also holds code.
  - One way is to re-protect pages that stay quiet for a while: once a frame, 64 pages in turn,
    each dirty block's source compared.
  - It gives Fighters Megamix -2.5 %, but X-Men vs. SF +37 % and Grandia +30 %. Their many dirty
    blocks are compared every frame. It is not taken.
- **MAC.L and MAC.W compiled in place** (ARM64, the operands read from their pages, the call kept
  for handlers) gain nothing that shows. Against the build before it, on the ARC-S at 1.104 GHz
  over four rounds: Grandia 8.72 to 8.64 ms, Virtua Fighter 2 9.12 and 9.12, Panzer Dragoon II
  6.85 to 6.92, Burning Rangers' replay 11.03 to 11.07. Every MAC of those bench runs took the
  new path. The cost is not the call: what is left is the registers written back and loaded
  again around each MAC (`alloc_all`), and the operands' loads.
- **The SH2s' FRT and WDT stepped only when due:** they run when an event falls due or a register
  is read. The 98 bench games under QEMU give the same pictures and sound as before.
  - On the ARC-S at 1.104 GHz, plain builds, four rounds, every game is faster: X-Men vs. SF 8.77
    to 8.53 ms a frame, Marvel vs. SF 8.64 to 8.46, Daytona USA 6.88 to 6.74, Grandia 8.69 to
    8.57, Burning Rangers' replay 11.05 to 10.92.
  - The least: Panzer Dragoon Saga 6.27 to 6.25 and Virtua Fighter 2 9.12 to 9.09.
- **The code buffer at 32 MB** (`TARGET_SIZE_2` 25):
  - X-Men vs. SF, a plain build, goes from 11.53 to 11.41 ms. The game recompiles enough to wrap
    16 MB.
  - It costs 16 MB more RAM in a game that fills it.
  - It is unmeasured in the PGO+LTO build.
- **Moved rows on every NBG:** the reuse the zoomed screens have, for unzoomed NBG0 and NBG1 and
  for NBG2 and NBG3.
  - It gives -1.5 % at best (Dino Island), and Marvel vs. SF +0.3 %. The copy runs on one thread
    before the band workers draw.
  - It is worth another look if the copy moves to the workers.
- **The band workers' losses:** against no workers, Duke Nukem 3D and Quake are +1.5-1.8 % and
  Radiant Silvergun +2.6 %. The cause is the emulation thread's waits for the sound thread, with
  seven busy threads.
- **From the profiles:**
  - The rotation layer split across threads by lines. Panzer Dragoon Saga's wait for it is 3.1 ms
    on one thread.
  - Radiant Silvergun's HBlank capture (1.2 ms).
- **The decoder kept to reachable addresses:** blocks decode past unconditional branches into
  literal pools. `keep_as_code`, the delay-slot scan and the illegal-opcode checks each patch
  that.
- **`retro_serialize_size`** runs a whole save to learn the size. `retro_serialize` saves into a
  buffer of its own and copies it. This is a cost with rewind or run-ahead only.
- **`Vdp2HBlankOUT`** copies all of VDP2's registers every line. A copy only after a write changed
  them would do.
- **The 68000:**
  - Upstream Musashi's later 68000 fixes that apply are in. Left out, each for its reason:
    - MOVEM's cycles (577966a): ours already give the manual's; it would undercount here.
    - Extra shift cycles (24366e2, and that half of 7ec87cd): the cycle table already adds them.
    - ANDI, EORI and ORI to CCR as byte operations: the same result; upstream reverted it.
    - Interrupts taken at a slice's start, and STOP's wake-up with them (0a75e6e, f0d95c3): the
      idle skip takes an interrupt where the SCSP raises it.
    - Virtual IRQ lines, and the interrupt level cleared by a reset: the SCSP holds its line
      across a 68000 reset.
    - A reset's 40 cycles (6eb0d06): Mednafen charges the two vector reads, about 16.
  - SingleStepTests' 680x0 set (workbench `m68ktest`) gives every instruction's cycles as Musashi
    does, but for:
    - ADDQ.L and SUBQ.L to an address register: the set gives 6, the manual and Mednafen 8. Musashi
      keeps 8.
    - ASR's flags in 3,700 tests, all a shift by the operand's size or more of a negative value. The
      manual and Mednafen give Musashi's.
    - Its one divide by zero (DIVU) stacks the PC 4 bytes lower than Musashi does. CHK's traps stack
      it as Musashi does.
  - RESET takes 132 cycles; Mednafen's takes 128. On the Saturn it resets the 68000 itself, as in
    Mednafen.
  - Moira (MIT, C++, vAmiga's core) is the alternative.
  - The 68K costs 0.2 ms a frame.
  - Bus-exact timing matters only with the 68K and the SCSP sharing sound RAM modelled.
- **The bundled libraries:**
  - libchdr is upstream's 72db197, with miniz 3.1.2, Zstandard 1.6.0, the LZMA SDK 26.02 and
    dr_flac. junzip and the ST-V set lookup use its miniz for inflate and CRC-32.
  - A Zstandard CHD (`cdzs`, made with chdman) plays as the same game's LZMA CHD: Sexy Parodius,
    3600 frames, the same pictures and sound.
  - libretro-common is upstream's ae22debd, cut to the 41 files the core builds with: file access,
    threads, string helpers and `libretro.h`. Two of them, the eventcount, build only for Windows.
- **Fast forward:**
  - A woven interlaced screen is drawn in full on hidden frames. Virtua Fighter 2 and Fighting
    Vipers take 9.09 ms a frame either way. With Bob, its hidden fields are skipped.
  - The first field of an interlaced screen that follows a hidden frame repeats its own lines
    where the frame before's would be.
  - One hidden frame of Burning Rangers stalled for 79.7 ms in play, cause unknown.
- **Heat:** after half an hour of play the RK3566 sits near 70 C, its first trip point, and runs at
  1.1-1.4 GHz. The trip points are the system's. The core's part is headroom at those clocks.

## x86-64 and other hosts

- **Two differences from the ARM64 build.**
  - The Burning Rangers recording has 239 picture hashes. The x86-64 build gives eight others, at
    frames 21,180, 21,300, 21,360, 22,140, 22,380, 23,400, 23,700 and 23,880.
  - They are the same eight in every run, pinned to one CPU, with the VDP1 split forced, and with
    FMA.
  - They differ by 7 to 376 dots: polygon edges a dot off, and one small polygon. So it is a
    coordinate the x86-64 recompiler computes differently, not a race.
  - King of Fighters '96's last second of bench sound (frame 3,540) differs from run to run on
    the PC.
  - A plain `make` on x86-64 builds the recompiler, with both differences. `DYNAREC=0` builds the
    interpreter.
- **The recording's first picture hash** (frame 60) differs in every replay on any host. It is a
  black picture, 352 wide in the recording and 320 in a replay. The renderer keeps the last
  picture's size while the display is off, and that size is not in a save state.
- **The frontend's own replays** of that recording differ in 0, 0, 7 and 1 pictures beyond frame
  60, across four runs. No headless run repeats it.
- **Windows:**
  - The backend and the linkage assume the System V convention: arguments in rdi, rsi, rdx, rcx,
    with r8 and r9 saved by `emit_call`.
  - Win64 passes rcx, rdx, r8, r9, wants 32 bytes of shadow space, and keeps rsi and rdi.
  - So `emit_call`, the helpers in `linkage_x64.s` and the frame loop's calls need a second form.
  - `mprotect` becomes `VirtualProtect`.
  - The interpreter build with MinGW-w64 comes first.
- **Hosts that refuse writable and executable memory** (macOS, SELinux's `execmem`, newer Android
  devices):
  - The SH-2 recompiler `mprotect`s a static buffer RWX. The DSP recompilers `mmap` RWX.
  - The robust way is a dual mapping: `memfd_create` or ashmem, mapped once writable and once
    executable at another address. Each recompiler writes through one and runs from the other.
  - It needs three things. The buffers are allocated through one helper. The code that stores into
    the buffer and patches links uses the writable view. `__builtin___clear_cache` runs on the
    executable one.
  - A shadow stack (CET) would refuse the return addresses that `verify_code` and the BIOS hooks
    drop. Linux turns none on by default.
- **Android, the rest:**
  - The scheduler policy call (`SCHED_BATCH` for the sound thread) needs a guard.
  - The bench's games are unrun on a device. The harness builds as a command-line binary over adb.
- **MAC.W on x86-64** always goes through `DynarecMacW`. ARM64 has the unsaturated case in
  assembly.
- **The DSP recompilers** compile to nothing off AArch64 (`SCU_DSP_A64`, `SCSP_DSP_A64`). The
  interpreters run, exact. A port is a new emitter beside `a64_emit.h` with the same structure. It
  is worth it only if a desktop's fast forward needs it.

## Robustness

- **Zipped disc images:** the zip reader (`cd-libretro.c`) holds each track whole in memory, so a
  600 MB track fails on the ARC-S's 1 GB. It calls `exit()` if an entry's allocation fails, which
  closes the frontend with the core.
- **Save states:** `MemStateRead` copies without checking the state's size, and each section's size
  field is trusted. A truncated or altered state is read past its buffer. Two values are checked:
  the SH-2's pending-interrupt count and the saved picture's size.
- **The recompiler:** six internal checks ("this shouldn't happen") call `exit()` in each build: four
  in `sh2_dynarec.c`, two in its backend.
- **The disc parsers** (`.cue`, `.ccd`, `.mds`) copy names into fixed buffers with `strcpy` and
  `sscanf`.
- **The sanitizers** (`DEBUG_ASAN`, `DEBUG_UBSAN`) have run over the bench on the x86-64
  recompiler: the address sanitizer over 38 games, the undefined-behaviour sanitizer over 16. No
  leaks, no use after free. Two findings are open:
  - The 68000's idle-loop probe indexes below its array (`probe_classify`, index -1 to -4 into
    `l.soff`) in 10 of the 16 games. A learned counter's offset is then taken from a status
    register value, so a skipped loop advances its counter at the wrong cycle, the same in every
    run. The cause is not established.
  - A 16-bit slot with an odd start address reads a word across two samples (`op3` in
    `scspnew.c`), in Burning Rangers. Mednafen drops the address's bit 0.
  - The thread sanitizer (`DEBUG_TSAN`) has not run.

## Play, beyond the bench

- **A core kept loaded between games** (a frontend that never unloads one). Unmeasured on the
  device:
  - `MemAvailable` and the frontend's resident memory after each game of one session, across
    several cores;
  - the bench's pairs of games run one after another. The PC covers these only in part: the cache
    effects and the VDP1 every-frame list run on the recompiler.

  On the PC, glibc keeps 7 MB of freed memory after Marvel vs. SF. A `malloc_trim(0)` in the
  frontend after each unload returns it.
- **Saves:** internal backup RAM and the cartridge's backup memory are unchecked across a reboot
  and a core update.
- **Ports 2-4:** a second pad joining mid-game is unchecked in play. Virtual On passes its device
  select with one pad and the other ports empty.
- **Other controllers:** these are not offered:
  - the 3D Control Pad's analog mode (NiGHTS);
  - light guns (Virtua Cop, The House of the Dead);
  - the mouse.

  The light-gun games run with a pad.
- **PAL:** only Rayman and Exhumed run at 50 Hz in the test set.
- **ST-V:**
  - The EEPROM is not kept between starts, so high scores and settings reset.
  - Critter Crusher's hammer and Groove on Fight's static are to compare with Mednafen.
  - The 315-5881 and 315-5838 chips are not modelled (Final Fight Revenge, Astra SuperStars,
    Decathlete, Steep Slope Sliders).
  - The sets Mednafen marks as not working are not modelled either.
  - The two split clones need a merged set, or the parent's zip read.

## Candidates

- **From YabaSanshiro's notes:**
  - Only if a game shows the symptom:
    - CD "Play" with every field "no change" should not restart reading (Tenchi o Kurau II).
    - VDP1 draw-end timing for Astal, Die Hard Trilogy and Sonic Jam.
    - Lunar's text box, if it jumps in play.
  - The SH-2's stores to sound RAM must stay ordered with the threaded sound CPU's (Techno Motor's
    mailbox).
  - Its notes on Area 51 and Cyberia are about its replacement BIOS.

- **From 5thPlanet's notes** (an accuracy-first emulator in Rust, MIT; its timing numbers are
  Mednafen's, cited by file):
  - SH-2 memory timing as a whole. A cache hit costs nothing (99.9 % of accesses in its profile). A
    miss or a cache-through access to work RAM costs about 7 cycles a 16-bit half (low work RAM 7,
    high work RAM 7 to read, 2 to write), a B-bus read 28 (VDP1), 40 (VDP2) or 48 (SCSP), a write
    2; a write after a write waits on the buffer. The B-bus and SCU register waits alone, with work RAM
    and the cache free, moved the 98 games away from the references (findings 160 to 196). The
    whole is the candidate for Magic Carpet (`crates/saturn/src/bus.rs` there).
  - SCU DMA holding both SH-2s while it runs: in its whole-system timing against Mednafen, it moved
    more than the bus waits did.
  - VDP1 draw time list by list against a Mednafen built to print it (`SS_VDP1DRAW`): it shows at
    once whether a game's VDP1 is what runs fast.
  - A raster probe: each read of VCNT or TVSTAT logged beside the value at its exact cycle. It suits
    the frame loop's turns.

## Games outside the test set

These come from the references. Each needs its disc.

Mednafen's "fixes game hang" entries are games it runs with full SH-2 cache emulation. So the first
test for each is Yabause's cache model with stale reads logged. Yabanjin's builds leave that out.

- Mednafen, full cache: Virtua Cop 2 (Europe), Rampage World Tour, Revolution X, Real Sound,
  Yuukyuu Gensoukyoku, Gal Jan.
- Ymir, forced cache: Hissatsu! and Olympos (crash).
- Ymir, slow VDP1:
  - Jikkyou Oshaberi Parodius. It does not boot there. Here it gets past its logos, as every VDP1
    list is timed.
  - 3D Baseball, Fishing Koushien II, Funky Fantasy.
  - Sekai no Shasou kara (invalid VDP1 commands).
- Christmas NiGHTS (CD filters), Snatcher (VDP2 windows).
- The others these lists name are in the test set: WipEout, Albert Odyssey, World Series Baseball,
  Baku Baku Animal, Dragon Ball Z Idainaru Dragon Ball Densetsu, Steamgear Mash, Area 51,
  Clockwork Knight 2, Magic Carpet, Virtua Cop.
