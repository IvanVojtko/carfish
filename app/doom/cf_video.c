// carfish-doom: video. Each finished frame goes to the app as the 8-bit
// screen plus its (gamma-corrected) palette; the app scales and draws it.
// GNU GPL version 2 or later, like the DOOM engine (see cf_platform.h).

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "doomdef.h"
#include "doomstat.h"
#include "i_system.h"
#include "i_video.h"
#include "v_video.h"

#include "cf_platform.h"

#define FRAME_HEADER	8
#define FRAME_SIZE	(FRAME_HEADER + 768 + SCREENWIDTH*SCREENHEIGHT)

static byte frame[FRAME_SIZE];
static uint32_t frameno;

void I_InitGraphics (void)
{
    static int done;

    if (done)
	return;
    done = 1;
    memcpy (frame, "CFDM", 4);
    cf_input_init ();
}

void I_ShutdownGraphics (void)
{
}

void I_SetPalette (byte* palette)
{
    byte* out = frame + FRAME_HEADER;
    int i;

    for (i = 0; i < 768; i++)
	out[i] = gammatable[usegamma][palette[i]];
}

void I_UpdateNoBlit (void)
{
}

void I_FinishUpdate (void)
{
    size_t done = 0;

    if (cf_paused || cf_frame_fd < 0)
	return;

    frameno++;
    frame[4] = frameno & 0xff;
    frame[5] = (frameno >> 8) & 0xff;
    frame[6] = (frameno >> 16) & 0xff;
    frame[7] = (frameno >> 24) & 0xff;
    memcpy (frame + FRAME_HEADER + 768, screens[0], SCREENWIDTH*SCREENHEIGHT);

    while (done < sizeof frame)
    {
	ssize_t n = write (cf_frame_fd, frame + done, sizeof frame - done);
	if (n < 0)
	{
	    if (errno == EINTR)
		continue;
	    exit (0);	// the app closed the pipe
	}
	done += n;
    }
}

void I_ReadScreen (byte* scr)
{
    memcpy (scr, screens[0], SCREENWIDTH*SCREENHEIGHT);
}
