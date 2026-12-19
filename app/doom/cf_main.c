// carfish-doom: process setup, the app's command channel and pausing.
// GNU GPL version 2 or later, like the DOOM engine (see cf_platform.h).

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <unistd.h>

#include "doomdef.h"
#include "doomstat.h"
#include "d_main.h"
#include "m_argv.h"
#include "m_menu.h"
#include "i_system.h"

#include "cf_platform.h"

int cf_frame_fd = -1;
int cf_paused;

static int pause_wanted;
static char ctl_line[256];
static int ctl_len;

void cf_status (const char* fmt, ...)
{
    char line[256];
    va_list ap;

    va_start (ap, fmt);
    vsnprintf (line, sizeof line, fmt, ap);
    va_end (ap);
    fprintf (stderr, "@%s\n", line);
    fflush (stderr);
}

static void handle_command (char* cmd)
{
    int key, down;

    if (!strcmp (cmd, "pause"))
	pause_wanted = 1;
    else if (!strcmp (cmd, "resume"))
	pause_wanted = 0;
    else if (!strcmp (cmd, "quit"))
	I_Quit ();	// saves the settings, exits
    else if (sscanf (cmd, "key %d %d", &key, &down) == 2)
	cf_post_key (key, down);
}

// Read whatever commands are waiting. Returns 0 once the app has closed
// our stdin (it went away): the caller quits.
static int read_commands (void)
{
    char buf[256];
    ssize_t n;
    ssize_t i;

    while ((n = read (STDIN_FILENO, buf, sizeof buf)) > 0)
    {
	for (i = 0; i < n; i++)
	{
	    if (buf[i] == '\n')
	    {
		ctl_line[ctl_len] = 0;
		handle_command (ctl_line);
		ctl_len = 0;
	    }
	    else if (ctl_len < (int) sizeof ctl_line - 1)
		ctl_line[ctl_len++] = buf[i];
	}
    }
    if (n == 0)
	return 0;
    return 1;	// EAGAIN: nothing more for now
}

// Paused by the app: show the menu (it also pauses a single-player game),
// let go of the controllers and the sound device, and sleep until resumed.
static void pause_game (void)
{
    if (!menuactive)
	M_StartControlPanel ();
    cf_input_release_all ();
    cf_input_grab (0);
    cf_sound_pause (1);
    cf_paused = 1;
    cf_status ("paused");

    while (pause_wanted)
    {
	struct pollfd p = { STDIN_FILENO, POLLIN, 0 };
	poll (&p, 1, 1000);
	if (!read_commands ())
	    I_Quit ();
    }

    cf_paused = 0;
    cf_input_flush ();
    cf_input_grab (1);
    cf_sound_pause (0);
    cf_status ("resumed");
}

//
// I_StartFrame: before each frame's tics.
//
void I_StartFrame (void)
{
    if (!read_commands ())
	I_Quit ();
    if (pause_wanted && !cf_paused)
	pause_game ();
}

//
// I_StartTic: before each tic; controllers post their events here.
//
void I_StartTic (void)
{
    if (!read_commands ())
	I_Quit ();
    cf_input_poll ();
}

void I_WaitForTic (void)
{
    usleep (2000);
}

int main (int argc, char** argv)
{
    // Exit with the app, however it ends.
    prctl (PR_SET_PDEATHSIG, SIGTERM);

    // Frames go to the original stdout; the engine's printf output joins
    // stderr (the app's log) so it can never land inside a frame.
    cf_frame_fd = dup (STDOUT_FILENO);
    dup2 (STDERR_FILENO, STDOUT_FILENO);
    setvbuf (stdout, NULL, _IOLBF, 0);
#ifdef F_SETPIPE_SZ
    fcntl (cf_frame_fd, F_SETPIPE_SZ, 1 << 20);	// a few frames of slack
#endif
    fcntl (STDIN_FILENO, F_SETFL, fcntl (STDIN_FILENO, F_GETFL) | O_NONBLOCK);

    myargc = argc;
    myargv = argv;
    D_DoomMain ();
    return 0;
}
