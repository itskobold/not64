/* wfctl.h - a game's controller mappings from WiiFlow, for the session it starts.
 *
 * WiiFlow keeps per-game mappings (its controller menu: settings/controls.ini) and passes a
 * game's to the emulator it starts as one argument, after the usual ones:
 *
 *   WFCTL:<scheme>.<input>=<buttons>;<scheme>.<input>=<buttons>;...
 *
 *   scheme   sideways (a Wii Remote held sideways, its d-pad named as it is held: W_UP is the
 *            button under the player's thumb pointing up), nunchuk (a Wii Remote with a Nunchuk,
 *            upright), classic, gamecube
 *   input    the console's button, by the emulator's own names (WiiFlow's controls_maps.cpp)
 *   buttons  a button below ("C_A"), "X+Y" both held, "X/Y" either, "none"
 *
 * A scheme it passes is complete: an input it leaves out has no button. The emulator uses the
 * schemes in place of its own mappings for that controller for the session, and never saves
 * them. (The DS4 reaches the emulators as a Classic Controller: fakemote, told by WiiFlow's
 * launch hint, puts its buttons on the Classic Controller's.)
 *
 * WiiFlow has several users, each with their own saves, and passes the folder of the one who is
 * playing as another argument, without the device: WFSAVES:/WIIFLOW PROFILES/<user>. The emulator
 * keeps its saves on the USB drive below it, in a folder named for the console (wfctl_saves_root).
 *
 * The same file is in every emulator WiiFlow starts (fceugx, snes9xgx, vbagx, Genesis Plus GX,
 * WiiSXRX, Not64): keep the copies the same. Plain C, no allocation. */
#ifndef WFCTL_H
#define WFCTL_H

#include <string.h>

#define WFCTL_PREFIX "WFCTL:"
#define WFSAVES_PREFIX "WFSAVES:"
#define WFSAVES_PROFILES "/WIIFLOW PROFILES/"
#define WFSAVES_DEFAULT WFSAVES_PROFILES "Guest" /* started without WiiFlow */
#define WFSAVES_MAX 48 /* the longest folder taken, with its end */

/* The schemes */
enum { WFCTL_SIDEWAYS, WFCTL_NUNCHUK, WFCTL_CLASSIC, WFCTL_GAMECUBE, WFCTL_SCHEMES };

/* The buttons, in WiiFlow's order (controls_maps.hpp) */
enum {
	WFB_NONE,
	WFB_W_A, WFB_W_B, WFB_W_1, WFB_W_2, WFB_W_PLUS, WFB_W_MINUS, WFB_W_HOME,
	WFB_W_UP, WFB_W_DOWN, WFB_W_LEFT, WFB_W_RIGHT, WFB_N_C, WFB_N_Z,
	WFB_C_A, WFB_C_B, WFB_C_X, WFB_C_Y, WFB_C_L, WFB_C_R, WFB_C_ZL, WFB_C_ZR,
	WFB_C_PLUS, WFB_C_MINUS, WFB_C_HOME, WFB_C_UP, WFB_C_DOWN, WFB_C_LEFT, WFB_C_RIGHT,
	WFB_C_RS_UP, WFB_C_RS_DOWN, WFB_C_RS_LEFT, WFB_C_RS_RIGHT,
	WFB_G_A, WFB_G_B, WFB_G_X, WFB_G_Y, WFB_G_Z, WFB_G_L, WFB_G_R, WFB_G_START,
	WFB_G_UP, WFB_G_DOWN, WFB_G_LEFT, WFB_G_RIGHT,
	WFB_G_C_UP, WFB_G_C_DOWN, WFB_G_C_LEFT, WFB_G_C_RIGHT,
	WFB_COUNT
};

/* An input's buttons: b[0] alone (b[1] WFB_NONE), either of the two, or both held (both) */
typedef struct {
	unsigned char b[2];
	unsigned char both;
} wfctl_buttons;

typedef void (*wfctl_fn)(void *ctx, int scheme, const char *input, const wfctl_buttons *btns);

static const char *const wfctl_scheme_names[WFCTL_SCHEMES] = { "sideways", "nunchuk", "classic", "gamecube" };

static const char *const wfctl_button_names[WFB_COUNT] = {
	"none",
	"W_A", "W_B", "W_1", "W_2", "W_PLUS", "W_MINUS", "W_HOME",
	"W_UP", "W_DOWN", "W_LEFT", "W_RIGHT", "N_C", "N_Z",
	"C_A", "C_B", "C_X", "C_Y", "C_L", "C_R", "C_ZL", "C_ZR",
	"C_PLUS", "C_MINUS", "C_HOME", "C_UP", "C_DOWN", "C_LEFT", "C_RIGHT",
	"C_RS_UP", "C_RS_DOWN", "C_RS_LEFT", "C_RS_RIGHT",
	"G_A", "G_B", "G_X", "G_Y", "G_Z", "G_L", "G_R", "G_START",
	"G_UP", "G_DOWN", "G_LEFT", "G_RIGHT",
	"G_C_UP", "G_C_DOWN", "G_C_LEFT", "G_C_RIGHT",
};

static inline int wfctl_is_controls(const char *arg)
{
	return arg != NULL && strncmp(arg, WFCTL_PREFIX, sizeof(WFCTL_PREFIX) - 1) == 0;
}

/* one of WiiFlow's arguments, not one of the emulator's own */
static inline int wfctl_is_arg(const char *arg)
{
	return wfctl_is_controls(arg) || (arg != NULL && strncmp(arg, WFSAVES_PREFIX, sizeof(WFSAVES_PREFIX) - 1) == 0);
}

/* The folder of the user who is playing, "/WIIFLOW PROFILES/<user>" */
static inline const char *wfctl_saves_root(int argc, char *argv[])
{
	int i;
	for (i = 1; i < argc; ++i)
		if (argv[i] != NULL && strncmp(argv[i], WFSAVES_PREFIX, sizeof(WFSAVES_PREFIX) - 1) == 0) {
			const char *root = argv[i] + sizeof(WFSAVES_PREFIX) - 1;
			const size_t len = strlen(root), base = sizeof(WFSAVES_PROFILES) - 1;
			if (len > base && len < WFSAVES_MAX && strncmp(root, WFSAVES_PROFILES, base) == 0
					&& strpbrk(root + base, "/\\:") == NULL)
				return root;
		}
	return WFSAVES_DEFAULT;
}

/* The index of name (len characters) in names[count], or -1 */
static inline int wfctl_lookup(const char *name, size_t len, const char *const *names, int count)
{
	int i;
	for (i = 0; i < count; ++i)
		if (strlen(names[i]) == len && strncmp(name, names[i], len) == 0)
			return i;
	return -1;
}

/* A button by its name (len characters), WFB_NONE if it isn't one */
static inline int wfctl_button(const char *name, size_t len)
{
	int b = wfctl_lookup(name, len, wfctl_button_names, WFB_COUNT);
	return b < 0 ? WFB_NONE : b;
}

/* Calls fn for each mapping in WiiFlow's argument, if there is one among argv. Mappings it can't
   read are passed over. Returns how many it passed to fn. */
static inline int wfctl_read(int argc, char *argv[], wfctl_fn fn, void *ctx)
{
	const char *p = NULL;
	int i, n = 0;

	for (i = 1; i < argc && p == NULL; ++i)
		if (wfctl_is_controls(argv[i]))
			p = argv[i] + sizeof(WFCTL_PREFIX) - 1;
	if (p == NULL)
		return 0;
	while (*p) {
		const char *end = strchr(p, ';');
		const char *dot, *eq, *sep;
		char input[24];
		wfctl_buttons btns;
		int scheme;

		if (end == NULL)
			end = p + strlen(p);
		dot = (const char *)memchr(p, '.', end - p);
		eq = dot ? (const char *)memchr(dot, '=', end - dot) : NULL;
		if (dot && eq && (size_t)(eq - dot - 1) < sizeof(input)) {
			scheme = wfctl_lookup(p, dot - p, wfctl_scheme_names, WFCTL_SCHEMES);
			memcpy(input, dot + 1, eq - dot - 1);
			input[eq - dot - 1] = '\0';
			btns.both = 0;
			btns.b[1] = WFB_NONE;
			sep = eq + 1;
			while (sep < end && *sep != '+' && *sep != '/')
				++sep;
			btns.b[0] = (unsigned char)wfctl_button(eq + 1, sep - eq - 1);
			if (sep < end) {
				btns.both = *sep == '+';
				btns.b[1] = (unsigned char)wfctl_button(sep + 1, end - sep - 1);
			}
			if (scheme >= 0) {
				fn(ctx, scheme, input, &btns);
				++n;
			}
		}
		p = *end ? end + 1 : end;
	}
	return n;
}

#endif
