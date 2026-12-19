// carfish-doom: Bluetooth / USB game controllers and keyboards, read straight
// from evdev (/dev/input/event*; the device user is in the "input" group).
// Only external devices (Bluetooth or USB bus) are used, never the phone's
// own buttons or touch screen. They are grabbed while the game runs, so the
// phone's UI doesn't see the presses too, and new ones are picked up as they
// connect.
//
// Default controller layout (Xbox names; PlayStation / Nintendo positions):
//   left stick    move / strafe (analog)     right stick  turn (analog)
//   d-pad         move / turn, menu arrows   A            use / menu select
//   B             run / menu back            X            fire
//   Y, Select     automap                    LB / RB      previous / next weapon
//   LT            run                        RT           fire
//   Start         menu
// GNU GPL version 2 or later, like the DOOM engine (see cf_platform.h).

#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "doomdef.h"
#include "doomstat.h"
#include "d_event.h"
#include "d_items.h"
#include "d_main.h"
#include "g_game.h"
#include "i_system.h"
#include "m_menu.h"

#include "cf_platform.h"

// DOOM's key codes, renamed: linux/input.h uses the same KEY_* names.
enum
{
    DK_RIGHT = KEY_RIGHTARROW, DK_LEFT = KEY_LEFTARROW,
    DK_UP = KEY_UPARROW, DK_DOWN = KEY_DOWNARROW,
    DK_ESCAPE = KEY_ESCAPE, DK_ENTER = KEY_ENTER, DK_TAB = KEY_TAB,
    DK_F1 = KEY_F1, DK_F11 = KEY_F11, DK_F12 = KEY_F12,
    DK_BACKSPACE = KEY_BACKSPACE, DK_PAUSE = KEY_PAUSE,
    DK_EQUALS = KEY_EQUALS, DK_MINUS = KEY_MINUS,
    DK_RSHIFT = KEY_RSHIFT, DK_RCTRL = KEY_RCTRL, DK_RALT = KEY_RALT
};
#undef KEY_ENTER
#undef KEY_TAB
#undef KEY_F1
#undef KEY_F2
#undef KEY_F3
#undef KEY_F4
#undef KEY_F5
#undef KEY_F6
#undef KEY_F7
#undef KEY_F8
#undef KEY_F9
#undef KEY_F10
#undef KEY_F11
#undef KEY_F12
#undef KEY_BACKSPACE
#undef KEY_PAUSE
#undef KEY_MINUS
#include <linux/input.h>

// From g_game.c / m_menu.c (not in their headers).
extern int key_fire;
extern int key_use;
extern int key_speed;
extern fixed_t forwardmove[2];
extern fixed_t sidemove[2];
extern int messageToPrint;
extern boolean messageNeedsInput;
extern int saveStringEnter;
extern int saveSlot;
extern int saveCharIndex;
#define SAVESTRINGSIZE 24	// as in m_menu.c
extern char savegamestrings[10][SAVESTRINGSIZE];

#define MAX_DEVS	8
#define MAX_IGNORED	64
#define SCAN_TICS	(TICRATE * 2)	// look for new devices every 2 s
#define REPEAT_DELAY	12		// menu arrow auto-repeat, in tics
#define REPEAT_RATE	5

#define NBITS(x)	((((x) - 1) / (8 * sizeof (long))) + 1)

static int test_bit (const unsigned long* bits, int n)
{
    return (bits[n / (8 * sizeof (long))] >> (n % (8 * sizeof (long)))) & 1;
}

// Logical controller axes and buttons.
enum { AX_LX, AX_LY, AX_RX, AX_RY, AX_LT, AX_RT, AX_HX, AX_HY, AX_COUNT };
enum
{
    PB_A, PB_B, PB_X, PB_Y, PB_LB, PB_RB, PB_LT, PB_RT, PB_START, PB_SELECT,
    PB_UP, PB_DOWN, PB_LEFT, PB_RIGHT,
    // the left stick as arrows (menus only)
    PB_SUP, PB_SDOWN, PB_SLEFT, PB_SRIGHT,
    PB_COUNT
};

typedef struct
{
    int		fd;
    int		pad;		// 1 = game controller, 0 = keyboard
    char	name[80];
    int		code[AX_COUNT];	// evdev ABS_* code per axis, -1 = none
    int		min[AX_COUNT];
    int		max[AX_COUNT];
    float	val[AX_COUNT];	// sticks/hat -1..1, triggers 0..1
    char	btn[PB_COUNT];	// buttons held on this device
} cfdev_t;

typedef struct
{
    ino_t	ino;
    time_t	ctime;
} nodeid_t;

static cfdev_t	devs[MAX_DEVS];
static int	ndevs;
static nodeid_t	ignored[MAX_IGNORED];
static int	nignored;
static int	lastscan = -SCAN_TICS;
static int	grabbing = 1;
static int	announced_none;

static char	held[PB_COUNT];		// combined over all controllers
static int	sentkey[PB_COUNT];	// the DOOM key a press sent, for its release
static int	heldsince[PB_COUNT];
static int	weapon_step;		// -1 / +1: LB / RB pressed since last tic
static char	keysdown[256];		// keys we posted down (for release_all)

// ------------------------------------------------------------------ events

void cf_post_key (int key, int down)
{
    event_t ev;

    if (key <= 0 || key > 255)
	return;
    ev.type = down ? ev_keydown : ev_keyup;
    ev.data1 = key;
    ev.data2 = ev.data3 = 0;
    D_PostEvent (&ev);
    keysdown[key] = down != 0;
}

void cf_input_release_all (void)
{
    int k;
    int b;

    for (k = 1; k < 256; k++)
	if (keysdown[k])
	    cf_post_key (k, 0);
    for (b = 0; b < PB_COUNT; b++)
    {
	held[b] = 0;
	sentkey[b] = 0;
    }
    weapon_step = 0;
}

// ------------------------------------------------------------------ devices

static int is_ignored (const struct stat* st)
{
    int i;

    for (i = 0; i < nignored; i++)
	if (ignored[i].ino == st->st_ino && ignored[i].ctime == st->st_ctime)
	    return 1;
    return 0;
}

static void ignore (const struct stat* st)
{
    if (nignored == MAX_IGNORED)
	nignored = 0;	// forget the oldest; they'd just be checked again
    ignored[nignored].ino = st->st_ino;
    ignored[nignored].ctime = st->st_ctime;
    nignored++;
}

static void setup_axis (cfdev_t* d, int axis, int code, const unsigned long* absbits)
{
    struct input_absinfo ai;

    d->code[axis] = -1;
    if (code < 0 || !test_bit (absbits, code))
	return;
    if (ioctl (d->fd, EVIOCGABS (code), &ai) < 0 || ai.maximum <= ai.minimum)
	return;
    d->code[axis] = code;
    d->min[axis] = ai.minimum;
    d->max[axis] = ai.maximum;
}

static float normalize (const cfdev_t* d, int axis, int raw)
{
    float range = (float) (d->max[axis] - d->min[axis]);
    float t = (raw - d->min[axis]) / range;		// 0..1

    if (axis == AX_LT || axis == AX_RT)
	return t;
    if (axis == AX_HX || axis == AX_HY)
	return raw < 0 ? -1.0f : raw > 0 ? 1.0f : 0.0f;
    return t * 2.0f - 1.0f;
}

static void open_device (const char* path, const struct stat* st)
{
    unsigned long keybits[NBITS (KEY_MAX + 1)];
    unsigned long absbits[NBITS (ABS_MAX + 1)];
    struct input_id id;
    cfdev_t* d;
    int fd;
    int pad;
    int kbd;
    int a;

    if (ndevs == MAX_DEVS)
	return;
    fd = open (path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
	return;		// not readable (yet): udev may still be setting it up

    memset (keybits, 0, sizeof keybits);
    memset (absbits, 0, sizeof absbits);
    if (ioctl (fd, EVIOCGID, &id) < 0
	|| ioctl (fd, EVIOCGBIT (EV_KEY, sizeof keybits), keybits) < 0)
    {
	close (fd);
	ignore (st);
	return;
    }
    ioctl (fd, EVIOCGBIT (EV_ABS, sizeof absbits), absbits);

    // Only accessories: the phone's own keys and screen are on other buses.
    if (id.bustype != BUS_BLUETOOTH && id.bustype != BUS_USB)
    {
	close (fd);
	ignore (st);
	return;
    }
    pad = test_bit (keybits, BTN_SOUTH) || test_bit (keybits, BTN_TRIGGER);
    kbd = test_bit (keybits, KEY_Q) && test_bit (keybits, KEY_P)
	&& test_bit (keybits, KEY_SPACE) && test_bit (keybits, KEY_ENTER);
    if (!pad && !kbd)
    {
	close (fd);
	ignore (st);
	return;
    }

    d = &devs[ndevs++];
    memset (d, 0, sizeof *d);
    d->fd = fd;
    d->pad = pad;
    if (ioctl (fd, EVIOCGNAME (sizeof d->name - 1), d->name) < 0)
	strcpy (d->name, pad ? "game controller" : "keyboard");

    if (pad)
    {
	// Sticks: X/Y left. The right stick is RX/RY on most controllers
	// (triggers then on Z/RZ); simpler HID pads put it on Z/RZ instead,
	// with the triggers on BRAKE/GAS.
	setup_axis (d, AX_LX, ABS_X, absbits);
	setup_axis (d, AX_LY, ABS_Y, absbits);
	if (test_bit (absbits, ABS_RX) && test_bit (absbits, ABS_RY))
	{
	    setup_axis (d, AX_RX, ABS_RX, absbits);
	    setup_axis (d, AX_RY, ABS_RY, absbits);
	    setup_axis (d, AX_LT, test_bit (absbits, ABS_Z) ? ABS_Z : ABS_BRAKE, absbits);
	    setup_axis (d, AX_RT, test_bit (absbits, ABS_RZ) ? ABS_RZ : ABS_GAS, absbits);
	}
	else
	{
	    setup_axis (d, AX_RX, ABS_Z, absbits);
	    setup_axis (d, AX_RY, ABS_RZ, absbits);
	    setup_axis (d, AX_LT, ABS_BRAKE, absbits);
	    setup_axis (d, AX_RT, ABS_GAS, absbits);
	}
	setup_axis (d, AX_HX, ABS_HAT0X, absbits);
	setup_axis (d, AX_HY, ABS_HAT0Y, absbits);
	for (a = 0; a < AX_COUNT; a++)
	{
	    struct input_absinfo ai;
	    if (d->code[a] >= 0 && ioctl (fd, EVIOCGABS (d->code[a]), &ai) == 0)
		d->val[a] = normalize (d, a, ai.value);
	}
    }

    if (grabbing && !cf_paused)
	ioctl (fd, EVIOCGRAB, 1);
    announced_none = 0;
    cf_status ("%s %s", pad ? "pad" : "keyboard", d->name);
    fprintf (stderr, "input: using %s \"%s\" (%s)\n", pad ? "controller" : "keyboard",
	     d->name, path);
}

static void close_device (int i)
{
    int k;

    fprintf (stderr, "input: \"%s\" disconnected\n", devs[i].name);
    close (devs[i].fd);
    for (k = i; k < ndevs - 1; k++)
	devs[k] = devs[k + 1];
    ndevs--;
}

static void scan_devices (void)
{
    DIR* dir = opendir ("/dev/input");
    struct dirent* de;
    int i;

    if (!dir)
	return;
    while ((de = readdir (dir)))
    {
	char path[300];
	struct stat st;
	int known = 0;

	if (strncmp (de->d_name, "event", 5))
	    continue;
	snprintf (path, sizeof path, "/dev/input/%s", de->d_name);
	if (stat (path, &st) < 0 || is_ignored (&st))
	    continue;
	for (i = 0; i < ndevs; i++)
	{
	    struct stat ds;
	    if (fstat (devs[i].fd, &ds) == 0 && ds.st_rdev == st.st_rdev)
		known = 1;
	}
	if (!known)
	    open_device (path, &st);
    }
    closedir (dir);

    if (!ndevs && !announced_none)
    {
	announced_none = 1;
	cf_status ("nopad");
    }
}

void cf_input_init (void)
{
    scan_devices ();
    lastscan = I_GetTime ();
}

void cf_input_grab (int on)
{
    int i;

    grabbing = on;
    for (i = 0; i < ndevs; i++)
	ioctl (devs[i].fd, EVIOCGRAB, on ? 1 : 0);
}

void cf_input_flush (void)
{
    struct input_event ev[64];
    int i;

    for (i = 0; i < ndevs; i++)
	while (read (devs[i].fd, ev, sizeof ev) > 0)
	    ;
}

// ------------------------------------------------------------------ mapping

static int keyboard_key (int code)
{
    static const char letters[] = "qwertyuiop" "asdfghjkl" "zxcvbnm";
    static const int lettercodes[] = {
	KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P,
	KEY_A, KEY_S, KEY_D, KEY_F, KEY_G, KEY_H, KEY_J, KEY_K, KEY_L,
	KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M };
    unsigned i;

    for (i = 0; i < sizeof lettercodes / sizeof lettercodes[0]; i++)
	if (lettercodes[i] == code)
	    return letters[i];
    if (code >= KEY_1 && code <= KEY_9)
	return '1' + (code - KEY_1);
    if (code >= KEY_F1 && code <= KEY_F10)
	return DK_F1 + (code - KEY_F1);
    switch (code)
    {
      case KEY_0:		return '0';
      case KEY_F11:		return DK_F11;
      case KEY_F12:		return DK_F12;
      case KEY_ESC:		return DK_ESCAPE;
      case KEY_ENTER:
      case KEY_KPENTER:		return DK_ENTER;
      case KEY_TAB:		return DK_TAB;
      case KEY_BACKSPACE:	return DK_BACKSPACE;
      case KEY_SPACE:		return ' ';
      case KEY_MINUS:		return DK_MINUS;
      case KEY_EQUAL:		return DK_EQUALS;
      case KEY_COMMA:		return ',';
      case KEY_DOT:		return '.';
      case KEY_SLASH:		return '/';
      case KEY_SEMICOLON:	return ';';
      case KEY_APOSTROPHE:	return '\'';
      case KEY_LEFTBRACE:	return '[';
      case KEY_RIGHTBRACE:	return ']';
      case KEY_UP:		return DK_UP;
      case KEY_DOWN:		return DK_DOWN;
      case KEY_LEFT:		return DK_LEFT;
      case KEY_RIGHT:		return DK_RIGHT;
      case KEY_LEFTCTRL:
      case KEY_RIGHTCTRL:	return DK_RCTRL;
      case KEY_LEFTSHIFT:
      case KEY_RIGHTSHIFT:	return DK_RSHIFT;
      case KEY_LEFTALT:
      case KEY_RIGHTALT:	return DK_RALT;
      case KEY_PAUSE:		return DK_PAUSE;
    }
    return 0;
}

static int pad_button (int code)
{
    switch (code)
    {
      case BTN_SOUTH:	case BTN_TRIGGER:	return PB_A;
      case BTN_EAST:	case BTN_THUMB:		return PB_B;
      case BTN_WEST:	case BTN_THUMB2:	return PB_X;
      case BTN_NORTH:	case BTN_TOP:		return PB_Y;
      case BTN_TL:	case BTN_TOP2:		return PB_LB;
      case BTN_TR:	case BTN_PINKIE:	return PB_RB;
      case BTN_TL2:	case BTN_BASE:		return PB_LT;
      case BTN_TR2:	case BTN_BASE2:		return PB_RT;
      case BTN_START:	case BTN_BASE4:		return PB_START;
      case BTN_SELECT:	case BTN_BASE3:		return PB_SELECT;
      case BTN_DPAD_UP:				return PB_UP;
      case BTN_DPAD_DOWN:			return PB_DOWN;
      case BTN_DPAD_LEFT:			return PB_LEFT;
      case BTN_DPAD_RIGHT:			return PB_RIGHT;
    }
    return -1;
}

// An empty save slot gets a name, so a controller can save without typing.
static void name_empty_save (void)
{
    char* s = savegamestrings[saveSlot];

    if (s[0])
	return;
    if (gamemode == commercial)
	snprintf (s, SAVESTRINGSIZE, "MAP%02d", gamemap);
    else
	snprintf (s, SAVESTRINGSIZE, "E%dM%d", gameepisode, gamemap);
    saveCharIndex = strlen (s);
}

// The DOOM key a controller button sends right now (0 = none).
static int button_key (int b)
{
    int menu = menuactive;
    int asking = messageToPrint && messageNeedsInput;

    switch (b)
    {
      case PB_A:
	if (!menu)
	    return key_use;
	if (asking)
	    return 'y';
	if (saveStringEnter)
	    name_empty_save ();
	return DK_ENTER;
      case PB_B:
	if (!menu)
	    return key_speed;
	return asking ? 'n' : DK_BACKSPACE;
      case PB_X:
      case PB_RT:	return menu ? 0 : key_fire;
      case PB_LT:	return menu ? 0 : key_speed;
      case PB_Y:
      case PB_SELECT:	return menu ? 0 : DK_TAB;
      case PB_START:	return DK_ESCAPE;
      case PB_UP:
      case PB_SUP:	return DK_UP;
      case PB_DOWN:
      case PB_SDOWN:	return DK_DOWN;
      case PB_LEFT:
      case PB_SLEFT:	return DK_LEFT;
      case PB_RIGHT:
      case PB_SRIGHT:	return DK_RIGHT;
    }
    return 0;
}

static int is_arrow (int b)
{
    return b >= PB_UP && b <= PB_SRIGHT;
}

static void update_buttons (void)
{
    char now[PB_COUNT];
    int t = I_GetTime ();
    int b;
    int i;

    memset (now, 0, sizeof now);
    for (i = 0; i < ndevs; i++)
    {
	cfdev_t* d = &devs[i];
	if (!d->pad)
	    continue;
	for (b = 0; b < PB_COUNT; b++)
	    now[b] |= d->btn[b];
	// analog triggers, hat d-pad
	if (d->code[AX_LT] >= 0 && d->val[AX_LT] > 0.5f) now[PB_LT] = 1;
	if (d->code[AX_RT] >= 0 && d->val[AX_RT] > 0.5f) now[PB_RT] = 1;
	if (d->val[AX_HY] < 0) now[PB_UP] = 1;
	if (d->val[AX_HY] > 0) now[PB_DOWN] = 1;
	if (d->val[AX_HX] < 0) now[PB_LEFT] = 1;
	if (d->val[AX_HX] > 0) now[PB_RIGHT] = 1;
	// in menus the left stick steps through items
	if (menuactive)
	{
	    if (d->val[AX_LY] < -0.6f) now[PB_SUP] = 1;
	    if (d->val[AX_LY] > 0.6f) now[PB_SDOWN] = 1;
	    if (d->val[AX_LX] < -0.6f) now[PB_SLEFT] = 1;
	    if (d->val[AX_LX] > 0.6f) now[PB_SRIGHT] = 1;
	}
    }

    for (b = 0; b < PB_COUNT; b++)
    {
	if (now[b] && !held[b])
	{
	    heldsince[b] = t;
	    if (b == PB_LB || b == PB_RB)
	    {
		if (!menuactive)
		    weapon_step = b == PB_LB ? -1 : 1;
	    }
	    else
	    {
		sentkey[b] = button_key (b);
		if (sentkey[b])
		    cf_post_key (sentkey[b], 1);
	    }
	}
	else if (!now[b] && held[b])
	{
	    if (sentkey[b])
		cf_post_key (sentkey[b], 0);
	    sentkey[b] = 0;
	}
	else if (now[b] && menuactive && is_arrow (b) && sentkey[b]
		 && t - heldsince[b] >= REPEAT_DELAY)
	{
	    // menus react to key presses only: repeat a held direction
	    cf_post_key (sentkey[b], 1);
	    heldsince[b] = t - REPEAT_DELAY + REPEAT_RATE;
	}
	held[b] = now[b];
    }
}

static void read_device (cfdev_t* d, int* gone)
{
    struct input_event ev[64];
    ssize_t n;
    int i;
    int a;

    while ((n = read (d->fd, ev, sizeof ev)) > 0)
    {
	for (i = 0; i < (int) (n / sizeof ev[0]); i++)
	{
	    if (ev[i].type == EV_KEY)
	    {
		if (d->pad)
		{
		    int b = pad_button (ev[i].code);
		    if (b >= 0)
			d->btn[b] = ev[i].value != 0;
		}
		else
		{
		    int k = keyboard_key (ev[i].code);
		    if (k)
			cf_post_key (k, ev[i].value != 0);	// 2 = auto-repeat
		}
	    }
	    else if (ev[i].type == EV_ABS && d->pad)
	    {
		for (a = 0; a < AX_COUNT; a++)
		    if (d->code[a] == ev[i].code)
			d->val[a] = normalize (d, a, ev[i].value);
	    }
	}
    }
    if (n < 0 && errno != EAGAIN && errno != EINTR)
	*gone = 1;	// ENODEV: disconnected
}

void cf_input_poll (void)
{
    int t = I_GetTime ();
    int i;

    if (t - lastscan >= SCAN_TICS)
    {
	lastscan = t;
	scan_devices ();
    }
    for (i = 0; i < ndevs; i++)
    {
	int gone = 0;
	read_device (&devs[i], &gone);
	if (gone)
	{
	    // let go of whatever it was holding
	    memset (devs[i].btn, 0, sizeof devs[i].btn);
	    memset (devs[i].val, 0, sizeof devs[i].val);
	    update_buttons ();
	    close_device (i);
	    i--;
	    if (!ndevs)
	    {
		cf_input_release_all ();
		announced_none = 1;
		cf_status ("nopad");
	    }
	}
    }
    update_buttons ();
}

// ------------------------------------------------------------------ ticcmd

static float deadzone (float v, float dz)
{
    if (v > dz)
	return (v - dz) / (1.0f - dz);
    if (v < -dz)
	return (v + dz) / (1.0f - dz);
    return 0.0f;
}

static float strongest (int axis)
{
    float best = 0.0f;
    int i;

    for (i = 0; i < ndevs; i++)
	if (devs[i].pad && devs[i].code[axis] >= 0)
	{
	    float v = devs[i].val[axis];
	    if ((v < 0 ? -v : v) > (best < 0 ? -best : best))
		best = v;
	}
    return best;
}

// Weapon slots as keys 1-7 select them: the chainsaw shares the fist's slot,
// the super shotgun the shotgun's.
static int slot_usable (player_t* p, int s)
{
    int owned;
    int ammo;

    if (gamemode == shareware && (s == wp_plasma || s == wp_bfg))
	return 0;
    owned = p->weaponowned[s]
	|| (s == wp_fist && p->weaponowned[wp_chainsaw])
	|| (s == wp_shotgun && gamemode == commercial && p->weaponowned[wp_supershotgun]);
    if (!owned)
	return 0;
    ammo = weaponinfo[s].ammo;
    if (s == wp_shotgun && !p->weaponowned[wp_shotgun])
	ammo = weaponinfo[wp_supershotgun].ammo;
    return ammo == am_noammo || p->ammo[ammo] > 0;
}

static int next_weapon (int dir)
{
    player_t* p = &players[consoleplayer];
    int cur = p->pendingweapon != wp_nochange ? p->pendingweapon : p->readyweapon;
    int i;

    if (cur == wp_chainsaw)
	cur = wp_fist;
    else if (cur == wp_supershotgun)
	cur = wp_shotgun;
    for (i = 1; i < 7; i++)
    {
	int s = (cur + dir * i + 14) % 7;
	if (slot_usable (p, s))
	    return s;
    }
    return -1;
}

void I_PadTiccmd (ticcmd_t* cmd, int* forward, int* side)
{
    float lx, ly, rx;

    if (menuactive || cf_paused || !ndevs)
    {
	weapon_step = 0;
	return;
    }
    lx = deadzone (strongest (AX_LX), 0.2f);
    ly = deadzone (strongest (AX_LY), 0.2f);
    rx = deadzone (strongest (AX_RX), 0.15f);

    // Full stick = running speed; a gentle push walks.
    *forward -= (int) (ly * forwardmove[1]);
    *side += (int) (lx * sidemove[1]);
    // Squared response: fine aim near the centre, fast turns at the edge.
    cmd->angleturn -= (short) (rx * (rx < 0 ? -rx : rx) * 1400.0f);

    if (weapon_step && gamestate == GS_LEVEL && players[consoleplayer].mo)
    {
	int w = next_weapon (weapon_step);
	if (w >= 0)
	{
	    cmd->buttons |= BT_CHANGE;
	    cmd->buttons |= w << BT_WEAPONSHIFT;
	}
    }
    weapon_step = 0;
}
