// carfish-doom: sound effects, mixed here and played through PulseAudio.
// The stream is tagged media.role=game, so while Android Auto runs Carfish
// moves it into its capture sink and the car plays it like any media.
// libpulse-simple is loaded at run time: no build dependency, and the game
// still runs (silently) where it is missing. Music is not played yet.
// GNU GPL version 2 or later, like the DOOM engine (see cf_platform.h).

#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "doomdef.h"
#include "doomstat.h"
#include "i_sound.h"
#include "i_system.h"
#include "sounds.h"
#include "w_wad.h"
#include "z_zone.h"

#include "cf_platform.h"

#define MIX_RATE	11025		// DOOM's own sample rate
#define MIX_FRAMES	256		// ~23 ms per write
#define MIX_CHANNELS	8

// --- the libpulse-simple API, declared here and resolved with dlsym ---
typedef struct pa_simple pa_simple;
typedef struct { int format; uint32_t rate; uint8_t channels; } cf_pa_sample_spec;
typedef struct { uint32_t maxlength, tlength, prebuf, minreq, fragsize; } cf_pa_buffer_attr;
#define CF_PA_SAMPLE_S16LE	3
#define CF_PA_STREAM_PLAYBACK	1

static pa_simple* (*pa_new) (const char*, const char*, int, const char*, const char*,
			     const cf_pa_sample_spec*, const void*,
			     const cf_pa_buffer_attr*, int*);
static int (*pa_write) (pa_simple*, const void*, size_t, int*);
static void (*pa_free) (pa_simple*);

typedef struct
{
    const byte*	data;		// unsigned 8-bit samples
    uint32_t	length;		// in samples
    uint32_t	rate;
} sfxdata_t;

typedef struct
{
    const sfxdata_t* sfx;	// NULL = free
    uint32_t	pos;		// 16.16 fixed point
    uint32_t	step;
    int		left;		// 0..127
    int		right;
    int		handle;
    int		id;
    unsigned	start;		// for picking the oldest
} mixchannel_t;

static sfxdata_t	sfxdata[NUMSFX];
static mixchannel_t	mixch[MIX_CHANNELS];
static unsigned		startcount;
static int		nexthandle = 1;

static pthread_t	audio_thread;
static int		audio_running;
static int		audio_paused;
static int		audio_quit;
static pthread_mutex_t	mix_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t	mix_cond = PTHREAD_COND_INITIALIZER;

// --------------------------------------------------------------- loading

static void load_sfx (int i)
{
    char name[16];
    int lump;
    int size;
    const byte* raw;
    uint32_t rate;
    uint32_t samples;

    snprintf (name, sizeof name, "ds%s", S_sfx[i].name);
    lump = W_CheckNumForName (name);
    if (lump < 0)
	return;		// not in this game (e.g. DOOM II sounds in DOOM 1)
    size = W_LumpLength (lump);
    if (size < 8)
	return;
    raw = W_CacheLumpNum (lump, PU_STATIC);
    if (raw[0] != 3 || raw[1] != 0)
	return;		// not a DMX digital sound
    rate = raw[2] | (raw[3] << 8);
    samples = raw[4] | (raw[5] << 8) | (raw[6] << 16) | ((uint32_t) raw[7] << 24);
    if (samples > (uint32_t) size - 8)
	samples = size - 8;
    // DMX pads every sound with 16 samples at each end.
    if (samples > 32)
    {
	sfxdata[i].data = raw + 8 + 16;
	sfxdata[i].length = samples - 32;
    }
    else
    {
	sfxdata[i].data = raw + 8;
	sfxdata[i].length = samples;
    }
    sfxdata[i].rate = rate ? rate : MIX_RATE;
}

// --------------------------------------------------------------- mixing

// DOOM's stereo law: sep 0 (left) .. 255 (right), vol 0..15.
static void set_params (mixchannel_t* c, int vol, int sep)
{
    int v;
    int s;

    if (vol < 0) vol = 0;
    if (vol > 15) vol = 15;
    if (sep < 0) sep = 0;
    if (sep > 255) sep = 255;
    v = vol * 127 / 15;
    s = sep + 1;
    c->left = v - ((v * s * s) >> 16);
    s = s - 257;
    c->right = v - ((v * s * s) >> 16);
    if (c->left < 0) c->left = 0;
    if (c->right < 0) c->right = 0;
}

static void mix (short* out, int frames)
{
    int f;
    int i;

    for (f = 0; f < frames; f++)
    {
	int l = 0;
	int r = 0;

	for (i = 0; i < MIX_CHANNELS; i++)
	{
	    mixchannel_t* c = &mixch[i];
	    int s;

	    if (!c->sfx)
		continue;
	    s = ((int) c->sfx->data[c->pos >> 16] - 128) << 8;
	    l += s * c->left / 127;
	    r += s * c->right / 127;
	    c->pos += c->step;
	    if ((c->pos >> 16) >= c->sfx->length)
		c->sfx = NULL;
	}
	if (l > 32767) l = 32767;
	if (l < -32768) l = -32768;
	if (r > 32767) r = 32767;
	if (r < -32768) r = -32768;
	out[2*f] = l;
	out[2*f + 1] = r;
    }
}

static int load_pulse (void)
{
    void* lib = dlopen ("libpulse-simple.so.0", RTLD_NOW);

    if (!lib)
    {
	fprintf (stderr, "sound: no libpulse-simple (%s), playing silently\n", dlerror ());
	return 0;
    }
    pa_new = dlsym (lib, "pa_simple_new");
    pa_write = dlsym (lib, "pa_simple_write");
    pa_free = dlsym (lib, "pa_simple_free");
    return pa_new && pa_write && pa_free;
}

static pa_simple* open_stream (void)
{
    cf_pa_sample_spec spec = { CF_PA_SAMPLE_S16LE, MIX_RATE, 2 };
    cf_pa_buffer_attr attr;
    int err = 0;
    pa_simple* s;

    // ~70 ms of buffering: low latency, still safe against hiccups.
    attr.maxlength = (uint32_t) -1;
    attr.tlength = MIX_RATE * 4 * 70 / 1000;
    attr.prebuf = (uint32_t) -1;
    attr.minreq = (uint32_t) -1;
    attr.fragsize = (uint32_t) -1;
    s = pa_new (NULL, "DOOM", CF_PA_STREAM_PLAYBACK, NULL, "DOOM sound effects",
		&spec, NULL, &attr, &err);
    if (!s)
	fprintf (stderr, "sound: cannot open the PulseAudio stream (error %d)\n", err);
    return s;
}

static void* audio_main (void* arg)
{
    short buf[MIX_FRAMES * 2];
    pa_simple* stream = NULL;
    int have_pulse = load_pulse ();
    int retry = 0;

    (void) arg;
    for (;;)
    {
	pthread_mutex_lock (&mix_lock);
	if (audio_paused && stream && !audio_quit)
	{
	    // Give the stream back while paused.
	    pthread_mutex_unlock (&mix_lock);
	    pa_free (stream);
	    stream = NULL;
	    pthread_mutex_lock (&mix_lock);
	}
	while (audio_paused && !audio_quit)
	    pthread_cond_wait (&mix_cond, &mix_lock);
	if (audio_quit)
	{
	    pthread_mutex_unlock (&mix_lock);
	    break;
	}
	mix (buf, MIX_FRAMES);
	pthread_mutex_unlock (&mix_lock);

	if (!stream && have_pulse && retry <= 0)
	{
	    stream = open_stream ();
	    if (!stream)
		retry = MIX_RATE * 2 / MIX_FRAMES;	// try again in ~2 s
	}
	if (stream)
	{
	    int err;
	    if (pa_write (stream, buf, sizeof buf, &err) < 0)
	    {
		fprintf (stderr, "sound: PulseAudio write failed (error %d)\n", err);
		pa_free (stream);
		stream = NULL;
	    }
	}
	else
	{
	    // No device: keep time so sounds still finish.
	    retry--;
	    usleep (1000000 / MIX_RATE * MIX_FRAMES);
	}
    }
    if (stream)
	pa_free (stream);
    return NULL;
}

void cf_sound_pause (int paused)
{
    int i;

    pthread_mutex_lock (&mix_lock);
    audio_paused = paused;
    if (paused)
	for (i = 0; i < MIX_CHANNELS; i++)
	    mixch[i].sfx = NULL;
    pthread_cond_broadcast (&mix_cond);
    pthread_mutex_unlock (&mix_lock);
}

// --------------------------------------------------------------- DOOM API

void I_InitSound (void)
{
    int i;

    setenv ("PULSE_PROP", "media.role=game", 0);
    for (i = 1; i < NUMSFX; i++)
	if (!S_sfx[i].link)
	    load_sfx (i);
    for (i = 1; i < NUMSFX; i++)
    {
	if (S_sfx[i].link)
	    sfxdata[i] = sfxdata[S_sfx[i].link - S_sfx];
	// s_sound only checks that this is set.
	S_sfx[i].data = &sfxdata[i];
    }
    if (pthread_create (&audio_thread, NULL, audio_main, NULL) == 0)
	audio_running = 1;
    fprintf (stderr, "I_InitSound: %d Hz software mixer\n", MIX_RATE);
}

void I_ShutdownSound (void)
{
    if (!audio_running)
	return;
    pthread_mutex_lock (&mix_lock);
    audio_quit = 1;
    pthread_cond_broadcast (&mix_cond);
    pthread_mutex_unlock (&mix_lock);
    pthread_join (audio_thread, NULL);
    audio_running = 0;
}

void I_SetChannels (void)
{
}

void I_UpdateSound (void)
{
}

void I_SubmitSound (void)
{
}

int I_GetSfxLumpNum (sfxinfo_t* sfx)
{
    char name[16];

    snprintf (name, sizeof name, "ds%s", sfx->name);
    return W_CheckNumForName (name) >= 0 ? W_CheckNumForName (name) : 0;
}

int I_StartSound (int id, int vol, int sep, int pitch, int priority)
{
    const sfxdata_t* sfx;
    int i;
    int slot = -1;
    int handle;

    (void) pitch;	// v1.9 played every sound at its own pitch
    (void) priority;
    if (id <= 0 || id >= NUMSFX)
	return 0;
    sfx = &sfxdata[id];
    if (!sfx->data || !sfx->length)
	return 0;

    pthread_mutex_lock (&mix_lock);
    // These play one at a time (as in the original).
    if (id == sfx_sawup || id == sfx_sawidl || id == sfx_sawful
	|| id == sfx_sawhit || id == sfx_stnmov || id == sfx_pistol)
    {
	for (i = 0; i < MIX_CHANNELS; i++)
	    if (mixch[i].sfx && mixch[i].id == id)
		mixch[i].sfx = NULL;
    }
    for (i = 0; i < MIX_CHANNELS && slot < 0; i++)
	if (!mixch[i].sfx)
	    slot = i;
    if (slot < 0)
    {
	slot = 0;	// all busy: replace the oldest
	for (i = 1; i < MIX_CHANNELS; i++)
	    if (mixch[i].start < mixch[slot].start)
		slot = i;
    }
    handle = nexthandle++;
    if (nexthandle > 0x7fff0000)
	nexthandle = 1;
    mixch[slot].pos = 0;
    mixch[slot].step = (uint32_t) (((uint64_t) sfx->rate << 16) / MIX_RATE);
    mixch[slot].handle = handle;
    mixch[slot].id = id;
    mixch[slot].start = startcount++;
    set_params (&mixch[slot], vol, sep);
    mixch[slot].sfx = sfx;
    pthread_mutex_unlock (&mix_lock);
    return handle;
}

void I_StopSound (int handle)
{
    int i;

    pthread_mutex_lock (&mix_lock);
    for (i = 0; i < MIX_CHANNELS; i++)
	if (mixch[i].handle == handle)
	    mixch[i].sfx = NULL;
    pthread_mutex_unlock (&mix_lock);
}

int I_SoundIsPlaying (int handle)
{
    int i;
    int playing = 0;

    pthread_mutex_lock (&mix_lock);
    for (i = 0; i < MIX_CHANNELS; i++)
	if (mixch[i].sfx && mixch[i].handle == handle)
	    playing = 1;
    pthread_mutex_unlock (&mix_lock);
    return playing;
}

void I_UpdateSoundParams (int handle, int vol, int sep, int pitch)
{
    int i;

    (void) pitch;
    pthread_mutex_lock (&mix_lock);
    for (i = 0; i < MIX_CHANNELS; i++)
	if (mixch[i].sfx && mixch[i].handle == handle)
	    set_params (&mixch[i], vol, sep);
    pthread_mutex_unlock (&mix_lock);
}

// --- music: not played (yet) ---
void I_InitMusic (void) { }
void I_ShutdownMusic (void) { }
void I_SetMusicVolume (int volume) { (void) volume; }
void I_PauseSong (int handle) { (void) handle; }
void I_ResumeSong (int handle) { (void) handle; }
int I_RegisterSong (void* data) { (void) data; return 1; }
void I_PlaySong (int handle, int looping) { (void) handle; (void) looping; }
void I_StopSong (int handle) { (void) handle; }
void I_UnRegisterSong (int handle) { (void) handle; }
