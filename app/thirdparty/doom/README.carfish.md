# DOOM engine for Carfish

The `.c`/`.h` files here are id Software's Linux DOOM 1.10 source
(<https://github.com/id-Software/DOOM>, `linuxdoom-1.10/`, commit a77dfb96),
licensed under the GNU GPL version 2 (`LICENSE.TXT`). Carfish builds them into
`carfish-doom`, a separate program the car UI's Entertainment pane runs (see
`app/doom/cf_platform.h` for how the two talk).

Not taken: `i_video.c` (X11), `i_sound.c` (OSS / sound server) and `i_main.c`;
`app/doom/` replaces them (frames to the app, PulseAudio sound effects,
evdev game controllers, the app's pause command).

Changes to id's files, each marked with a `carfish:` comment where it isn't
obvious:

- 64-bit: pointer-sized allocations in `r_data.c` (texture tables) and
  `p_setup.c` (`P_GroupLines`), `intptr_t` casts in `r_data.c`, `r_draw.c`,
  `z_zone.c`, `p_saveg.c`, the on-disk `maptexture_t` (`columndirectory` is 4
  bytes, not a pointer), string config defaults in `m_misc.c`, zone blocks
  aligned to 8 bytes, a larger zone (`mb_used` 32 MiB) and a 1 MiB savegame
  buffer of its own (`g_game.c`; it used to overrun `screens[1]`).
- `sprnames` (`info.c`/`info.h`) is NULL-terminated; the original was read
  past its end.
- `SNDSERV` is off (`doomdef.h`): no external sound server.
- `-iwad <file>` and game mode from the WAD's maps (`d_main.c`); The Ultimate
  DOOM is recognised under any name.
- v1.9 demos (the IWADs' own) play in the title loop (`g_game.c`).
- The tic wait and the screen wipe sleep instead of spinning a CPU core
  (`d_net.c`, `d_main.c`, `I_WaitForTic` in `i_system.h`).
- A hook for the controller's analog sticks and weapon cycling in
  `G_BuildTiccmd` (`I_PadTiccmd`, `g_game.c`).
- No screen border by default (`screenblocks` 10, `m_misc.c`).

The build (`app/CMakeLists.txt`) uses `-fsigned-char` (ARM's `char` is
unsigned; DOOM's ticcmd movement relies on signed), `-fno-strict-aliasing`
and `-fcommon`.
