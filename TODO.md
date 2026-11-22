# Yabanjin: to do

One line per item; the findings and numbers behind each are in [NOTES.md](NOTES.md), under the same
section. RikuGame's `RECORDS.md` and `saturn/TEST-GAMES.md` keep the longer story; the bench and the
test games are in its workspace (`workbench/saturn`, `saturn/games/`).

## Next, in order (toward 0.5.0, then the card)

1. **Deep Fear and Exhumed:** Exhumed (Bap, 2026-11-22) goes black after the Lobotomy logo with its sound
   looping, on this morning's core too (no input under QEMU; the bench's Start presses skip it): likely
   the same movie problem. Deep Fear's opening FMV plays its sound but no picture (and, in the ladder room, the player's
   model torn and the AIR/HP labels missing). Found so far (NOTES.md): the CD traffic is Mednafen's up
   to the movie's start; there the game's movie task requests its stream about 120 frames late, after
   its other reads, and abandons it. DTREQ and four timing settings tried: no change. Next: the PC
   issuing each CD command, in both emulators.
2. **The per-sample model's cost** (+0.3 to +2.4 ms a frame at 1.104 GHz): skip silent slots, shorten
   the main thread's wait at each SH-2 access to the SCSP. Burning Rangers in play (57.7 fps, fast
   forward capped at 1.5x) measured from Bap's slot-1 state before and after.
3. **SCU DSP recompiler, step 5** ([DSP-JIT.md](DSP-JIT.md)).
4. **A PGO profile on the final code.**
5. **0.5.0:** the core reports 0.5.0; `dev` and `main` fast-forward to `experimental`, tagged `v0.5.0`.
6. **The card upgrade:** core, Saturn shelf, diatom and TortOS; the rename's stored settings
   (frameskip, Deinterlacing, the button map) and `systems.cfg`'s row, with TortOS 5eb45c6 and diatom
   945bb83.

## Games, open

- **Drive model's bench flags:** a few more silent or black seconds in nine games; check against
  Mednafen. Then recheck what CD timing touched: Discworld's studio logos (shorter than Mednafen's),
  Die Hard Trilogy's loading screen, Waku Waku 7's select music over the voice, loads in play.
- **Waku Waku 7:** shadows flicker at a fight's start (the game alternates frames; the device's
  pacing breaks it); its voices brighter than Beetle Saturn's (recheck with the per-sample model).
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

- SCU DSP recompiler, step 5 ([DSP-JIT.md](DSP-JIT.md)).
- Dirty blocks reached by indirect jumps: branch `reprotect`, to time on the device.
- Panzer Dragoon Saga's rotation layer split across threads; Radiant Silvergun's HBlank capture.
- Fast forward: frameskip 'auto' in TortOS's Saturn profile.
- Heat: the RK3566 near 70 C after half an hour (a plastron decision, Bap).

## Play, open

- A core kept loaded between games: memory across Saturn, PlayStation and FBNeo; the bench's `pairs`
  on the device.
- Disc swapping through an `.m3u` (Panzer Dragoon Saga, Deep Fear).
- Saves across a reboot and a core update.
- Other controllers: 3D Control Pad analog, light guns, mouse.
- PAL: a few PAL-only discs in the test set.

## The fork, open

- A version of its own (it reports Yabadabadoo's "0.4 (Yabause 0.9.15)"; Bap's call).
- A Windows `.dll` (MinGW-w64) for Bap to test.
- The rest of the prune: debug switches and `#if 0` blocks in the built files; the bundled libraries'
  unused parts.
- The shelf for real: a plastron package, the Saturn row in TortOS's `systems.cfg`, credits.
- Offer upstream what applies to elderica's branch.
- The x86-64 recompiler (branch `x64`, parked).
- Games outside the test set, from Mednafen's, Ymir's and YabaSanshiro's notes (NOTES.md, Bigger
  steps and Candidates).

## Done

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
- Measured, nothing to do: SCSP interpolation's cost, worker priority, `-mcpu=cortex-a55`.
- Tried and dropped: NEON for Titan's compositing.
- Not bugs: Radiant Silvergun's WARNING screen; Grandia's unskippable opening movie; the bench's
  sound columns since the CD audio buffer change (ce97cb76).
