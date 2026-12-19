// carfish-doom: platform layer shared declarations.
//
// carfish-doom runs id Software's DOOM (thirdparty/doom, GPL-2.0) as its own
// process for Carfish's Entertainment pane. It talks to the app over its
// standard streams:
//   stdout (fd 1 at start) - video frames: "CFDM", u32 frame number (LE),
//                            768-byte RGB palette, 320x200 8-bit pixels
//   stdin                  - commands, one per line: pause | resume | quit |
//                            key <doomkey> <1 down / 0 up>
//   stderr                 - the engine's own log, plus status lines that
//                            start with '@': @pad <name> | @keyboard <name> |
//                            @nopad | @paused | @resumed
// Doom's printf chatter is redirected to stderr so it can't corrupt frames.
//
// This file and the other cf_*.c files are licensed like the engine they
// drive: GNU GPL version 2 or (at your option) any later version.

#ifndef CF_PLATFORM_H
#define CF_PLATFORM_H

// Set while the app has the game paused (car moving, pane hidden): no
// frames, no sound, controllers released to the rest of the phone.
extern int cf_paused;

// fd the video frames are written to (the app's pipe).
extern int cf_frame_fd;

// A status line for the app on stderr; "@" is prepended.
void cf_status (const char* fmt, ...);

// Controllers (cf_input.c)
void cf_input_init (void);
void cf_input_poll (void);		// read devices, post events
void cf_input_grab (int on);		// exclusive access while playing
void cf_input_release_all (void);	// key-up for everything held
void cf_input_flush (void);		// drop input queued while paused
void cf_post_key (int key, int down);

// Sound (cf_sound.c)
void cf_sound_pause (int paused);

#endif
