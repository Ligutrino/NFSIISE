// SPDX-License-Identifier: MIT

/*
 * On-screen touch controls for Android (race only).
 *
 * The controls feed a virtual SDL joystick, which DInput.c opens as the first
 * joystick when no real gamepad is connected. Its layout mimics a gamepad on
 * Android, so the in-game joystick configuration of a real gamepad also works:
 *   axis 0 - steering (half wheel or tilt), axis 4 - brake (L trigger), axis 5 - gas (R trigger)
 *   buttons - handbrake, gear up, gear down, camera, look back, horn (configurable, see TouchButtons), reset (F11)
 * Pause sends the Android Back key (Escape).
 *
 * The controls are visible when the screen was touched, no real gamepad is open,
 * no physical key was pressed since the last touch and the game is racing
 * (or waiting for a control in the controls menu).
 */

#include "TouchControls.h"

#ifdef __ANDROID__

#include <SDL2/SDL.h>
#include <SDL2/SDL_opengles2.h>

#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdio.h>
#include <math.h>

#define ACCELEROMETER_NAME "Android Accelerometer"
#define WHEEL_MAX_DEG 80.0f
#define MAX_FINGERS 10

enum
{
	C_WHEEL,
	C_GAS,
	C_BRAKE,
	C_HANDBRAKE,
	C_GEARUP,
	C_GEARDOWN,
	C_PAUSE,
	C_CAMERA,
	C_LOOKBACK,
	C_HORN,
	C_STEERMODE, /* Wheel / tilt switch, only with an accelerometer */
	C_MENUOK, /* Pause menu only, Enter (gear up / down are the arrows there) */
	C_RESET, /* Puts the car back on the road (F11, player 1 reset key) */
	C_DPAD, /* Pause menu and quit questions only: arrow keys */
	C_COUNT
};

enum
{
	B_HANDBRAKE,
	B_GEARUP,
	B_GEARDOWN,
	B_CAMERA,
	B_LOOKBACK,
	B_HORN,
	B_COUNT
};

/* Configuration */
static int32_t g_mode = 1; /* 0 - disabled, 1 - auto */
static BOOL g_tiltSteering = false;
static int32_t g_opacity = 80;
static int32_t g_scale = 100;
static int32_t g_tiltSensitivity = 25;
static int32_t g_tiltDeadzone = 2;
static BOOL g_tiltInvert = false;
static int32_t g_buttons[B_COUNT] = {0, 10, 9, 3, 1, 2};

/* State, written by the main thread, read by the game thread */
static volatile BOOL g_touchSeen, g_hiddenByKey;
static volatile float g_wheelSteer;
static volatile int32_t g_pressed[C_COUNT];
static volatile BOOL g_pauseOnly; /* Hit test: only the controls shown in the pause menu */

typedef struct
{
	SDL_FingerID id;
	int32_t ctrl; /* -1 - free */
	BOOL lever; /* On the gear lever: ctrl is C_LEVER_IDLE until a slide picks gear up / down */
	float startY;
} Finger;
#define C_LEVER_IDLE C_COUNT /* Finger on the gear lever, not shifting (not a real control) */
static Finger g_fingers[MAX_FINGERS];
static BOOL g_fingersInit;

static SDL_Joystick *g_virtJoy, *g_accelJoy;
static volatile BOOL g_accelAvailable;

extern int32_t winWidth, winHeight;

/* Layout (window pixels, origin top-left) */

typedef struct
{
	float x0, y0, x1, y1;
} Rect;
typedef struct
{
	float u;
	float wheelX, wheelY, wheelOuter, wheelInner, wheelKnobOrbit, wheelKnob;
	float leverX0, leverY0, leverX1, leverY1;
	Rect rects[C_COUNT]; /* Wheel: bounding box of the drawn ring */
} Layout;

static void computeLayout(int32_t w, int32_t h, Layout *l)
{
	const float u = SDL_min(w, h) / 800.0f * g_scale / 100.0f;
	float cx, cy, r, hudBottom, barW;

	l->u = u;

	l->wheelX = 208.0f * u;
	l->wheelY = h - 34.0f * u;
	l->wheelOuter = 170.0f * u;
	l->wheelInner = 90.0f * u;
	l->wheelKnobOrbit = 130.0f * u;
	l->wheelKnob = 32.0f * u;
	l->rects[C_WHEEL].x0 = l->wheelX - l->wheelOuter - 4.0f * u;
	l->rects[C_WHEEL].x1 = l->wheelX + l->wheelOuter + 4.0f * u;
	l->rects[C_WHEEL].y0 = l->wheelY - l->wheelOuter - 4.0f * u;
	l->rects[C_WHEEL].y1 = l->wheelY + 18.0f * u;

	l->rects[C_GAS].x0 = w - 196.0f * u;
	l->rects[C_GAS].x1 = w - 36.0f * u;
	l->rects[C_GAS].y0 = h - 276.0f * u;
	l->rects[C_GAS].y1 = h - 36.0f * u;

	l->rects[C_BRAKE].x0 = w - 356.0f * u;
	l->rects[C_BRAKE].x1 = w - 216.0f * u;
	l->rects[C_BRAKE].y0 = h - 206.0f * u;
	l->rects[C_BRAKE].y1 = h - 36.0f * u;

	l->rects[C_HANDBRAKE].x0 = w - 196.0f * u;
	l->rects[C_HANDBRAKE].x1 = w - 36.0f * u;
	l->rects[C_HANDBRAKE].y0 = h - 372.0f * u;
	l->rects[C_HANDBRAKE].y1 = h - 300.0f * u;

	/* Sequential gear lever: upper half shifts up, lower half shifts down */
	l->leverX0 = 34.0f * u;
	l->leverX1 = 126.0f * u;
	l->leverY0 = h - 440.0f * u;
	l->leverY1 = h - 240.0f * u;
	l->rects[C_GEARUP].x0 = l->rects[C_GEARDOWN].x0 = l->leverX0;
	l->rects[C_GEARUP].x1 = l->rects[C_GEARDOWN].x1 = l->leverX1;
	/* Tapping the "+" / "-" ends shifts at once, the middle shifts by sliding */
	l->rects[C_GEARUP].y0 = l->leverY0;
	l->rects[C_GEARUP].y1 = l->leverY0 + 56.0f * u;
	l->rects[C_GEARDOWN].y0 = l->leverY1 - 56.0f * u;
	l->rects[C_GEARDOWN].y1 = l->leverY1;

	/* Out of the game HUD (top bar, about 15% of the 4:3 picture): in the right black bar if it is wide enough, otherwise below the HUD */
	hudBottom = h * 0.155f;
	barW = (w - h * 4.0f / 3.0f) / 2.0f;
	r = 32.0f * u;
	if (barW >= 2.0f * r + 12.0f * u)
	{
		cx = w - barW / 2.0f;
		cy = hudBottom + 48.0f * u; /* Same height as the wheel / tilt switch */
	}
	else
	{
		cx = w - 36.0f * u - r;
		cy = h * 0.245f + 12.0f * u + r; /* Below the rear view mirror */
	}
	l->rects[C_PAUSE].x0 = cx - r; l->rects[C_PAUSE].x1 = cx + r;
	l->rects[C_PAUSE].y0 = cy - r; l->rects[C_PAUSE].y1 = cy + r;

	l->rects[C_CAMERA].x0 = w - 196.0f * u;
	l->rects[C_CAMERA].x1 = w - 36.0f * u;
	l->rects[C_CAMERA].y0 = h - 468.0f * u;
	l->rects[C_CAMERA].y1 = h - 396.0f * u;

	/* Column above the brake */
	l->rects[C_HORN].x0 = w - 356.0f * u;
	l->rects[C_HORN].x1 = w - 216.0f * u;
	l->rects[C_HORN].y0 = h - 372.0f * u;
	l->rects[C_HORN].y1 = h - 300.0f * u;

	l->rects[C_LOOKBACK].x0 = w - 356.0f * u;
	l->rects[C_LOOKBACK].x1 = w - 216.0f * u;
	l->rects[C_LOOKBACK].y0 = h - 468.0f * u;
	l->rects[C_LOOKBACK].y1 = h - 396.0f * u;

	l->rects[C_STEERMODE].x0 = 24.0f * u;
	l->rects[C_STEERMODE].x1 = 184.0f * u;
	l->rects[C_STEERMODE].y0 = hudBottom + 16.0f * u;
	l->rects[C_STEERMODE].y1 = hudBottom + 80.0f * u;

	l->rects[C_MENUOK] = l->rects[C_GAS];

	/* Above the gear buttons */
	l->rects[C_RESET].x0 = 24.0f * u;
	l->rects[C_RESET].x1 = 136.0f * u;
	l->rects[C_RESET].y0 = h - 520.0f * u;
	l->rects[C_RESET].y1 = h - 456.0f * u;

	/* Bottom left corner, same margins as the buttons */
	l->rects[C_DPAD].x0 = 24.0f * u;
	l->rects[C_DPAD].x1 = 224.0f * u;
	l->rects[C_DPAD].y0 = h - 236.0f * u;
	l->rects[C_DPAD].y1 = h - 36.0f * u;
}

static BOOL inRect(const Rect *r, float x, float y, float margin)
{
	return x >= r->x0 - margin && x < r->x1 + margin && y >= r->y0 - margin && y < r->y1 + margin;
}

static BOOL shownInPause(int32_t ctrl)
{
	return ctrl == C_PAUSE || ctrl == C_STEERMODE || ctrl == C_DPAD || ctrl == C_MENUOK;
}
static BOOL ctrlShown(int32_t ctrl, BOOL pause)
{
	return pause ? shownInPause(ctrl) : (ctrl != C_MENUOK && ctrl != C_DPAD);
}

static int32_t hitTest(const Layout *l, float x, float y, BOOL pedalsOnly)
{
	const float margin = 10.0f * l->u;
	int32_t i;

	for (i = C_GAS; i < C_COUNT; ++i)
	{
		if (pedalsOnly && i != C_GAS && i != C_BRAKE && i != C_HANDBRAKE)
			continue;
		if (i == C_STEERMODE && !g_accelAvailable)
			continue;
		if (!ctrlShown(i, g_pauseOnly))
			continue;
		if (inRect(&l->rects[i], x, y, margin))
			return i;
	}

	if (!pedalsOnly && !g_pauseOnly && x >= l->leverX0 - margin && x < l->leverX1 + margin && y >= l->leverY0 - margin && y < l->leverY1 + margin)
		return C_LEVER_IDLE;

	if (!pedalsOnly && !g_tiltSteering && !g_pauseOnly)
	{
		const float dx = x - l->wheelX, dy = y - l->wheelY;
		if (dx * dx + dy * dy <= SDL_pow(l->wheelOuter + 40.0f * l->u, 2.0))
			return C_WHEEL;
	}

	return -1;
}

/* Game (NFS2SE.cpp) */
extern int32_t nfsHudGearIndex; /* 0 reverse, 1 neutral, 2 first, ... */
extern int32_t *nfsHudGear; /* HUD copy of car+0x2DA */
extern int32_t *nfsRaceTicks; /* Race simulation ticks */

/* Visibility */

#define OVERLAY_RACE 1
#define OVERLAY_PAUSE 2


/* The game polls the joystick from its own thread both in the race and in the pause menu. The race
 * simulation tick counter tells them apart: it stops while paused. g_paused / g_pauseMenuItem only follow
 * the pause menu keys. */
static volatile BOOL g_paused;
static volatile int32_t g_pauseMenuItem; /* CONTINUE, RESTART, RACING MUSIC, SOUND EFFECTS, QUIT, QUIT TO SYSTEM */

/* 0 - hidden, OVERLAY_RACE - race controls, OVERLAY_PAUSE - pause, wheel / tilt switch and menu arrows / Enter */
static int32_t overlayVisible(void)
{
	static volatile int32_t lastState = -1;
	const BOOL realPad = dinputRealJoystickOpen();
	const int32_t polls = dinputGamePollState();
	BOOL race, paused, raceTicking;
	if (!(polls & 5))
		g_paused = false;
	{
		/* The race simulation counter stops in the pause menu and the quit questions */
		static volatile int32_t lastTicks;
		static volatile uint32_t lastTicksChange;
		const int32_t ticks = nfsRaceTicks ? *nfsRaceTicks : 0;
		const uint32_t now = SDL_GetTicks();
		if (ticks != lastTicks)
		{
			lastTicks = ticks;
			lastTicksChange = now;
		}
		raceTicking = (int32_t)(now - lastTicksChange) < 300;
	}
	race = (polls & 4) || ((polls & 1) && raceTicking);
	paused = !race && (polls & 1);
	const int32_t state = (g_touchSeen << 0) | (g_hiddenByKey << 1) | (realPad << 2) | (race << 3) | (paused << 4) | (polls << 5);
	const int32_t visible = (g_mode != 0 && g_touchSeen && !g_hiddenByKey && !realPad) ? (race ? OVERLAY_RACE : paused ? OVERLAY_PAUSE : 0) : 0;
	if (state != lastState && g_mode != 0)
	{
		lastState = state;
		printf("Touch controls: %s (touched: %d, hidden by key: %d, gamepad: %d, race: %d, pause: %d, polls: %d)\n", visible == OVERLAY_RACE ? "shown" : visible == OVERLAY_PAUSE ? "shown for pause" : "hidden", g_touchSeen, g_hiddenByKey, realPad, race, paused, polls);
		fflush(stdout);
	}
	return visible;
}

/* Steering */

static float tiltSteer(void)
{
	float a0, a1, a2, roll, sign, mag;

	if (!g_accelJoy)
		return 0.0f;

	/* Accelerometer axes are already rotated to the screen orientation by SDL (1g = 32767) */
	a0 = SDL_JoystickGetAxis(g_accelJoy, 0) / 32767.0f;
	a1 = SDL_JoystickGetAxis(g_accelJoy, 1) / 32767.0f;
	a2 = SDL_JoystickGetAxis(g_accelJoy, 2) / 32767.0f;

	/* Rotation around the axis perpendicular to the screen, works both upright and flat */
	roll = atan2f(a0, sqrtf(a1 * a1 + a2 * a2)) * 180.0f / (float)M_PI;
	if (g_tiltInvert)
		roll = -roll;

	sign = roll < 0.0f ? -1.0f : 1.0f;
	mag = fabsf(roll);
	if (mag <= g_tiltDeadzone)
		return 0.0f;
	mag = (mag - g_tiltDeadzone) / SDL_max(g_tiltSensitivity - g_tiltDeadzone, 1);
	return sign * SDL_min(mag, 1.0f);
}

static float currentSteer(void)
{
	return g_tiltSteering ? tiltSteer() : g_wheelSteer;
}

/* Virtual joystick */

static void SDLCALL virtualJoystickUpdate(void *userdata)
{
	const BOOL visible = overlayVisible() == OVERLAY_RACE;
	int32_t i;

	(void)userdata;

	if (!g_virtJoy)
		return;

	SDL_JoystickSetVirtualAxis(g_virtJoy, 0, visible ? (Sint16)(currentSteer() * 32767.0f) : 0);
	for (i = 1; i < 4; ++i)
		SDL_JoystickSetVirtualAxis(g_virtJoy, i, 0);
	/* Triggers rest at -32768 like real triggers on Android */
	SDL_JoystickSetVirtualAxis(g_virtJoy, 4, (visible && g_pressed[C_BRAKE]) ? 32767 : -32768);
	SDL_JoystickSetVirtualAxis(g_virtJoy, 5, (visible && g_pressed[C_GAS]) ? 32767 : -32768);

	for (i = 0; i < 15; ++i)
		SDL_JoystickSetVirtualButton(g_virtJoy, i, SDL_RELEASED);
	if (visible)
	{
		const int32_t ctrls[B_COUNT] = {C_HANDBRAKE, C_GEARUP, C_GEARDOWN, C_CAMERA, C_LOOKBACK, C_HORN};
		for (i = 0; i < B_COUNT; ++i)
		{
			if (g_buttons[i] >= 0 && g_buttons[i] < 15 && g_pressed[ctrls[i]])
				SDL_JoystickSetVirtualButton(g_virtJoy, g_buttons[i], SDL_PRESSED);
		}
	}
}

static void openAccelerometer(void)
{
	int32_t i, n;
	if (g_accelJoy)
		return;
	n = SDL_NumJoysticks();
	for (i = 0; i < n; ++i)
	{
		const char *name = SDL_JoystickNameForIndex(i);
		if (name && strcmp(name, ACCELEROMETER_NAME) == 0)
		{
			g_accelJoy = SDL_JoystickOpen(i);
			break;
		}
	}
	g_accelAvailable = (g_accelJoy != NULL);
	printf("Touch controls: accelerometer %s\n", g_accelAvailable ? "available" : "not found"); fflush(stdout);
}

/* The wheel / tilt switch is remembered in the app's internal storage, it overrides TouchSteering */
static const char *steeringFilePath(void)
{
	static char path[512];
	if (!path[0])
	{
		const char *dir = SDL_AndroidGetInternalStoragePath();
		if (!dir)
			return NULL;
		SDL_snprintf(path, sizeof path, "%s/touch-steering", dir);
	}
	return path;
}
static void loadSteeringChoice(void)
{
	const char *path = steeringFilePath();
	FILE *f = path ? fopen(path, "r") : NULL;
	char buf[16] = {0};
	if (!f)
		return;
	if (fgets(buf, sizeof buf, f))
	{
		if (!strncmp(buf, "tilt", 4))
			g_tiltSteering = true;
		else if (!strncmp(buf, "wheel", 5))
			g_tiltSteering = false;
	}
	fclose(f);
}
static void saveSteeringChoice(void)
{
	const char *path = steeringFilePath();
	FILE *f = path ? fopen(path, "w") : NULL;
	if (!f)
		return;
	fputs(g_tiltSteering ? "tilt\n" : "wheel\n", f);
	fclose(f);
}

static void toggleSteering(void)
{
	g_tiltSteering = !g_tiltSteering;
	g_wheelSteer = 0.0f;
	if (g_tiltSteering)
		openAccelerometer();
	saveSteeringChoice();
	printf("Touch controls: steering switched to %s\n", g_tiltSteering ? "tilt" : "wheel"); fflush(stdout);
}

static void attachVirtualJoystick(void)
{
	SDL_VirtualJoystickDesc desc;
	int32_t idx;

	if (g_virtJoy || !SDL_WasInit(SDL_INIT_JOYSTICK))
		return;

	SDL_zero(desc);
	desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
	desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
	desc.naxes = 6;
	desc.nbuttons = 15;
	desc.nhats = 0;
	desc.name = TOUCH_JOYSTICK_NAME;
	desc.Update = virtualJoystickUpdate;

	SDL_LockJoysticks();
	idx = SDL_JoystickAttachVirtualEx(&desc);
	if (idx >= 0)
		g_virtJoy = SDL_JoystickOpen(idx);
	SDL_UnlockJoysticks();

	if (!g_virtJoy)
	{
		printf("Touch controls: can't create virtual joystick: %s\n", SDL_GetError()); fflush(stdout);
		return;
	}
	printf("Touch controls: virtual joystick created (%s steering)\n", g_tiltSteering ? "tilt" : "wheel"); fflush(stdout);

	openAccelerometer();
	if (g_tiltSteering && !g_accelAvailable)
		g_tiltSteering = false;
}

/* Input (main thread) */

static void pushKey(SDL_Keycode sym, SDL_Scancode scancode, BOOL pressed)
{
	SDL_Event event;
	memset(&event, 0, sizeof event);
	event.type = pressed ? SDL_KEYDOWN : SDL_KEYUP;
	event.key.state = pressed ? SDL_PRESSED : SDL_RELEASED;
	event.key.keysym.sym = sym;
	event.key.keysym.scancode = scancode;
	SDL_PushEvent(&event);
}
static void setArrowKey(SDL_Keycode sym);
static void pushBackKey(BOOL pressed)
{
	pushKey(SDLK_AC_BACK, SDL_SCANCODE_AC_BACK, pressed);
}

/* Key sent by a control in the pause menu, until it is released */
static SDL_Keycode g_menuKey[C_COUNT];
static void pushMenuKey(int32_t ctrl, BOOL pressed)
{
	SDL_Keycode sym = g_menuKey[ctrl];
	SDL_Scancode scancode;
	if (pressed)
		sym = g_menuKey[ctrl] = (ctrl == C_GEARUP) ? SDLK_UP : (ctrl == C_GEARDOWN) ? SDLK_DOWN : SDLK_RETURN;
	else
		g_menuKey[ctrl] = 0;
	if (!sym)
		return;
	scancode = (sym == SDLK_UP) ? SDL_SCANCODE_UP : (sym == SDLK_DOWN) ? SDL_SCANCODE_DOWN : SDL_SCANCODE_RETURN;
	pushKey(sym, scancode, pressed);
}

static void pressCtrl(int32_t ctrl)
{
	if (g_pressed[ctrl]++ == 0)
	{
		if (ctrl == C_PAUSE)
			pushBackKey(true);
		else if (ctrl == C_RESET)
			pushKey(SDLK_F11, SDL_SCANCODE_F11, true);
		else if (ctrl == C_STEERMODE)
			toggleSteering();
		else if (g_pauseOnly && ctrl == C_MENUOK)
			pushMenuKey(ctrl, true);
	}
}
static void releaseCtrl(int32_t ctrl)
{
	if (ctrl >= C_COUNT || g_pressed[ctrl] <= 0)
		return;
	if (--g_pressed[ctrl] == 0)
	{
		if (ctrl == C_PAUSE)
			pushBackKey(false);
		else if (ctrl == C_RESET)
			pushKey(SDLK_F11, SDL_SCANCODE_F11, false);
		else if (g_menuKey[ctrl])
			pushMenuKey(ctrl, false);
		else if (ctrl == C_WHEEL)
			g_wheelSteer = 0.0f;
		else if (ctrl == C_DPAD)
			setArrowKey(0);
	}
}

static void releaseAll(void)
{
	int32_t i;
	for (i = 0; i < MAX_FINGERS; ++i)
	{
		if (g_fingers[i].ctrl >= 0)
		{
			releaseCtrl(g_fingers[i].ctrl);
			g_fingers[i].ctrl = -1;
		}
	}
}

static Finger *findFinger(SDL_FingerID id)
{
	int32_t i;
	for (i = 0; i < MAX_FINGERS; ++i)
	{
		if (g_fingers[i].ctrl >= 0 && g_fingers[i].id == id)
			return &g_fingers[i];
	}
	return NULL;
}

/* In the pause menu and the quit questions the D-pad sends the arrow keys. Left / Right
 * (volumes) repeat while held; Up / Down don't, so the pause menu item can be followed. */
static SDL_Keycode g_arrowKey;
static SDL_TimerID g_arrowKeyTimer;
static SDL_Scancode arrowScancode(SDL_Keycode sym)
{
	switch (sym)
	{
		case SDLK_LEFT:
			return SDL_SCANCODE_LEFT;
		case SDLK_RIGHT:
			return SDL_SCANCODE_RIGHT;
		case SDLK_UP:
			return SDL_SCANCODE_UP;
		default:
			return SDL_SCANCODE_DOWN;
	}
}
static Uint32 SDLCALL arrowKeyRepeat(Uint32 interval, void *param)
{
	const SDL_Keycode sym = g_arrowKey;
	(void)interval;
	(void)param;
	if (sym == SDLK_LEFT || sym == SDLK_RIGHT)
	{
		SDL_Event event;
		memset(&event, 0, sizeof event);
		event.type = SDL_KEYDOWN;
		event.key.state = SDL_PRESSED;
		event.key.repeat = 1;
		event.key.keysym.sym = sym;
		event.key.keysym.scancode = arrowScancode(sym);
		SDL_PushEvent(&event);
	}
	return 120;
}
static void setArrowKey(SDL_Keycode sym)
{
	if (sym == g_arrowKey)
		return;
	if (g_arrowKeyTimer)
	{
		SDL_RemoveTimer(g_arrowKeyTimer);
		g_arrowKeyTimer = 0;
	}
	if (g_arrowKey)
		pushKey(g_arrowKey, arrowScancode(g_arrowKey), false);
	g_arrowKey = sym;
	if (sym)
	{
		pushKey(sym, arrowScancode(sym), true);
		if (sym == SDLK_LEFT || sym == SDLK_RIGHT)
			g_arrowKeyTimer = SDL_AddTimer(400, arrowKeyRepeat, NULL);
	}
}
static void updateDpad(const Layout *l, float x, float y)
{
	const Rect *r = &l->rects[C_DPAD];
	const float dx = x - (r->x0 + r->x1) / 2.0f, dy = y - (r->y0 + r->y1) / 2.0f;
	if (dx * dx + dy * dy < SDL_pow(20.0f * l->u, 2.0))
		setArrowKey(0); /* Center */
	else if (fabsf(dx) > fabsf(dy))
		setArrowKey(dx < 0.0f ? SDLK_LEFT : SDLK_RIGHT);
	else
		setArrowKey(dy < 0.0f ? SDLK_UP : SDLK_DOWN);
}

static void updateWheel(const Layout *l, float x, float y)
{
	float a = atan2f(x - l->wheelX, l->wheelY - y) * 180.0f / (float)M_PI;
	a /= WHEEL_MAX_DEG;
	g_wheelSteer = SDL_clamp(a, -1.0f, 1.0f);
}

BOOL touchControlsHandleFinger(const SDL_Event *event)
{
	const SDL_TouchFingerEvent *tf = &event->tfinger;
	Layout l;
	Finger *f;
	float x, y;
	int32_t i, ctrl;

	if (g_mode == 0)
		return false;

	if (!g_fingersInit)
	{
		for (i = 0; i < MAX_FINGERS; ++i)
			g_fingers[i].ctrl = -1;
		g_fingersInit = true;
	}

	if (event->type == SDL_FINGERDOWN)
	{
		if (SDL_GetTouchDeviceType(tf->touchId) != SDL_TOUCH_DEVICE_DIRECT)
			return false;
		if (!g_touchSeen)
		{
			g_touchSeen = true;
			attachVirtualJoystick();
		}
		g_hiddenByKey = false;
	}

	ctrl = overlayVisible();
	if (!ctrl)
	{
		releaseAll();
		return false;
	}
	g_pauseOnly = (ctrl == OVERLAY_PAUSE);

	computeLayout(winWidth, winHeight, &l);
	x = tf->x * winWidth;
	y = tf->y * winHeight;

	switch (event->type)
	{
		case SDL_FINGERDOWN:
			ctrl = hitTest(&l, x, y, false);
			if (ctrl < 0)
				return false;
			for (i = 0; i < MAX_FINGERS; ++i)
			{
				if (g_fingers[i].ctrl < 0)
				{
					g_fingers[i].id = tf->fingerId;
					g_fingers[i].ctrl = ctrl;
					g_fingers[i].lever = (ctrl == C_LEVER_IDLE || ctrl == C_GEARUP || ctrl == C_GEARDOWN);
					g_fingers[i].startY = y;
					break;
				}
			}
			if (i == MAX_FINGERS)
				return true;
			if (ctrl == C_LEVER_IDLE)
				return true; /* Waits for a slide */
			pressCtrl(ctrl);
			if (ctrl == C_WHEEL)
				updateWheel(&l, x, y);
			else if (ctrl == C_DPAD)
				updateDpad(&l, x, y);
			return true;
		case SDL_FINGERMOTION:
			f = findFinger(tf->fingerId);
			if (!f)
				return false;
			if (f->ctrl == C_WHEEL)
			{
				updateWheel(&l, x, y);
			}
			else if (f->ctrl == C_DPAD)
			{
				updateDpad(&l, x, y);
			}
			else if (f->lever && f->ctrl == C_LEVER_IDLE)
			{
				/* One shift per slide, held until the finger is lifted */
				const float dy = y - f->startY;
				if (dy <= -30.0f * l.u || dy >= 30.0f * l.u)
				{
					f->ctrl = dy < 0.0f ? C_GEARUP : C_GEARDOWN;
					pressCtrl(f->ctrl);
				}
			}
			else if (f->ctrl == C_GAS || f->ctrl == C_BRAKE || f->ctrl == C_HANDBRAKE)
			{
				/* Allow sliding the thumb between pedals */
				ctrl = hitTest(&l, x, y, true);
				if (ctrl >= 0 && ctrl != f->ctrl)
				{
					releaseCtrl(f->ctrl);
					f->ctrl = ctrl;
					pressCtrl(ctrl);
				}
			}
			return true;
		case SDL_FINGERUP:
			f = findFinger(tf->fingerId);
			if (!f)
				return false;
			releaseCtrl(f->ctrl);
			f->ctrl = -1;
			return true;
	}

	return false;
}

void touchControlsKeyDown(const SDL_Event *event)
{
	if (!event->key.repeat)
	{
		const SDL_Keycode sym = event->key.keysym.sym;
		if (sym == SDLK_AC_BACK || sym == SDLK_ESCAPE)
		{
			g_paused = !g_paused && (dinputGamePollState() & 1);
			g_pauseMenuItem = 0;
		}
		else if (g_paused && sym == SDLK_UP)
		{
			g_pauseMenuItem = SDL_max(g_pauseMenuItem - 1, 0);
		}
		else if (g_paused && sym == SDLK_DOWN)
		{
			g_pauseMenuItem = SDL_min(g_pauseMenuItem + 1, 5);
		}
		else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER)
		{
			/* Only CONTINUE and RESTART go back to the race. The volumes stay in the menu,
			 * QUIT and QUIT TO SYSTEM open a yes / no question (leaving the race resets the pause). */
			if (g_pauseMenuItem <= 1)
				g_paused = false;
		}
	}

	/* A physical key (not Android Back, not a key simulated by the wrapper) hides the controls until the next touch */
	if (event->key.windowID != 0 && event->key.keysym.sym != SDLK_AC_BACK && !event->key.repeat)
	{
		if (!g_hiddenByKey && g_touchSeen)
		{
			printf("Touch controls: hidden after key press 0x%X (touch the screen to show them again)\n", (unsigned)event->key.keysym.sym); fflush(stdout);
		}
		g_hiddenByKey = true;
	}
}

/* Configuration */

BOOL touchControlsParseConf(const char *line)
{
	if (!strncasecmp("TouchControls=", line, 14))
		g_mode = atoi(line + 14) ? 1 : 0;
	else if (!strncasecmp("TouchSteering=", line, 14))
		g_tiltSteering = !strncasecmp(line + 14, "tilt", 4);
	else if (!strncasecmp("TouchOpacity=", line, 13))
		g_opacity = SDL_clamp(atoi(line + 13), 10, 100);
	else if (!strncasecmp("TouchScale=", line, 11))
		g_scale = SDL_clamp(atoi(line + 11), 50, 200);
	else if (!strncasecmp("TouchButtons=", line, 13))
		sscanf(line + 13, "%d,%d,%d,%d,%d,%d", &g_buttons[0], &g_buttons[1], &g_buttons[2], &g_buttons[3], &g_buttons[4], &g_buttons[5]);
	else if (!strncasecmp("TiltSensitivity=", line, 16))
		g_tiltSensitivity = SDL_clamp(atoi(line + 16), 5, 90);
	else if (!strncasecmp("TiltDeadzone=", line, 13))
		g_tiltDeadzone = SDL_clamp(atoi(line + 13), 0, 30);
	else if (!strncasecmp("TiltInvert=", line, 11))
		g_tiltInvert = !!atoi(line + 11);
	else
		return false;
	return true;
}

void touchControlsConfLoaded(void)
{
	if (g_mode != 0)
	{
		SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "1"); /* Needed for tilt steering, DInput.c doesn't use it as a game joystick */
		loadSteeringChoice();
	}
	if (g_tiltDeadzone >= g_tiltSensitivity)
		g_tiltDeadzone = g_tiltSensitivity - 1;
	printf("Touch controls: %s, steering: %s, opacity: %d%%, scale: %d%%, buttons: %d,%d,%d,%d,%d,%d\n",
		g_mode ? "auto" : "disabled", g_tiltSteering ? "tilt" : "wheel", g_opacity, g_scale,
		g_buttons[0], g_buttons[1], g_buttons[2], g_buttons[3], g_buttons[4], g_buttons[5]);
	fflush(stdout);
}

BOOL touchControlsEnabled(void)
{
	return g_mode != 0;
}

/* Drawing: the controls are rasterized on the CPU into textures */

typedef struct
{
	int32_t w, h;
	float *px; /* RGBA, straight alpha */
} Canvas;

typedef float (*SdfFn)(const float *p, float x, float y);

static float sdRoundRect(const float *p, float x, float y)
{
	/* p: cx, cy, half width, half height, radius */
	const float qx = fabsf(x - p[0]) - (p[2] - p[4]);
	const float qy = fabsf(y - p[1]) - (p[3] - p[4]);
	const float ox = SDL_max(qx, 0.0f), oy = SDL_max(qy, 0.0f);
	return sqrtf(ox * ox + oy * oy) + SDL_min(SDL_max(qx, qy), 0.0f) - p[4];
}
static float sdCircle(const float *p, float x, float y)
{
	/* p: cx, cy, radius */
	const float dx = x - p[0], dy = y - p[1];
	return sqrtf(dx * dx + dy * dy) - p[2];
}
static float sdHalfRing(const float *p, float x, float y)
{
	/* p: cx, cy, outer radius, inner radius (upper half) */
	const float dx = x - p[0], dy = y - p[1];
	const float d = sqrtf(dx * dx + dy * dy);
	return SDL_max(SDL_max(d - p[2], p[3] - d), dy);
}
static float sdCross(const float *p, float x, float y)
{
	/* p: cx, cy, arm half length, arm half width, radius */
	const float h[5] = {p[0], p[1], p[2], p[3], p[4]};
	const float v[5] = {p[0], p[1], p[3], p[2], p[4]};
	return SDL_min(sdRoundRect(h, x, y), sdRoundRect(v, x, y));
}
static float sdSegment(const float *p, float x, float y)
{
	/* p: x0, y0, x1, y1, half thickness */
	const float pax = x - p[0], pay = y - p[1];
	const float bax = p[2] - p[0], bay = p[3] - p[1];
	float h = (pax * bax + pay * bay) / (bax * bax + bay * bay);
	h = SDL_clamp(h, 0.0f, 1.0f);
	return sqrtf((pax - bax * h) * (pax - bax * h) + (pay - bay * h) * (pay - bay * h)) - p[4];
}

static void blendPixel(float *dst, const float *color, float coverage)
{
	const float a = color[3] * coverage;
	const float outA = a + dst[3] * (1.0f - a);
	int32_t i;
	if (outA <= 0.0f)
		return;
	for (i = 0; i < 3; ++i)
		dst[i] = (color[i] * a + dst[i] * dst[3] * (1.0f - a)) / outA;
	dst[3] = outA;
}

/* Fill (strokeWidth <= 0) or stroke the shape inside the bounding box */
static void paint(Canvas *c, SdfFn fn, const float *p, float bx0, float by0, float bx1, float by1, float strokeWidth, const float *color)
{
	const int32_t x0 = SDL_max((int32_t)floorf(bx0) - 2, 0), y0 = SDL_max((int32_t)floorf(by0) - 2, 0);
	const int32_t x1 = SDL_min((int32_t)ceilf(bx1) + 2, c->w), y1 = SDL_min((int32_t)ceilf(by1) + 2, c->h);
	int32_t x, y;
	for (y = y0; y < y1; ++y)
	{
		for (x = x0; x < x1; ++x)
		{
			float d = fn(p, x + 0.5f, y + 0.5f), cov;
			if (strokeWidth > 0.0f)
				d = fabsf(d) - strokeWidth * 0.5f;
			cov = SDL_clamp(0.5f - d, 0.0f, 1.0f);
			if (cov > 0.0f)
				blendPixel(c->px + (y * c->w + x) * 4, color, cov);
		}
	}
}

static void paintRoundRect(Canvas *c, float cx, float cy, float hw, float hh, float r, float strokeWidth, const float *color)
{
	const float p[5] = {cx, cy, hw, hh, SDL_min(r, SDL_min(hw, hh))};
	paint(c, sdRoundRect, p, cx - hw - strokeWidth, cy - hh - strokeWidth, cx + hw + strokeWidth, cy + hh + strokeWidth, strokeWidth, color);
}
static void paintCircle(Canvas *c, float cx, float cy, float r, float strokeWidth, const float *color)
{
	const float p[3] = {cx, cy, r};
	paint(c, sdCircle, p, cx - r - strokeWidth, cy - r - strokeWidth, cx + r + strokeWidth, cy + r + strokeWidth, strokeWidth, color);
}
static void paintSegment(Canvas *c, float x0, float y0, float x1, float y1, float width, const float *color)
{
	const float p[5] = {x0, y0, x1, y1, width * 0.5f};
	paint(c, sdSegment, p, SDL_min(x0, x1) - width, SDL_min(y0, y1) - width, SDL_max(x0, x1) + width, SDL_max(y0, y1) + width, 0.0f, color);
}

/* 5x7 font, capital letters without accents */
static const struct
{
	char ch;
	uint8_t rows[7];
} g_font[] = {
	{'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
	{'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
	{'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
	{'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
	{'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
	{'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
	{'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}},
	{'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
	{'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
	{'J', {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}},
	{'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
	{'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
	{'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
	{'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
	{'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
	{'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
	{'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
	{'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
	{'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
	{'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
	{'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
	{'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
	{'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}},
	{'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
	{'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
	{'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
	{'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
	{'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
	{'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
	{'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
	{'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
	{'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
	{'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
	{'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
	{'+', {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00}},
	{'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
};

/* Text centered at (cx, cy), "cell" is the size of one font pixel */
static void paintText(Canvas *c, const char *text, float cx, float cy, float cell, const float *color);
/* Like paintText, but makes the text smaller when it is wider than maxWidth */
static void paintTextFit(Canvas *c, const char *text, float cx, float cy, float cell, float maxWidth, const float *color)
{
	const int32_t len = strlen(text);
	if (len > 0)
		cell = SDL_min(cell, floorf(maxWidth / (len * 6 - 1)));
	paintText(c, text, cx, cy, cell, color);
}
static void paintText(Canvas *c, const char *text, float cx, float cy, float cell, const float *color)
{
	const int32_t len = strlen(text);
	float width, left, top;
	int32_t i, j, row, col;

	/* Whole pixels per font pixel, so neighbouring font pixels don't leave seams */
	cell = SDL_max(roundf(cell), 1.0f);
	width = (len * 6 - 1) * cell;
	left = floorf(cx - width / 2.0f);
	top = floorf(cy - 3.5f * cell);

	for (i = 0; i < len; ++i)
	{
		for (j = 0; j < (int32_t)(sizeof g_font / sizeof *g_font); ++j)
		{
			if (g_font[j].ch != text[i])
				continue;
			for (row = 0; row < 7; ++row)
			{
				for (col = 0; col < 5; ++col)
				{
					if (g_font[j].rows[row] & (0x10 >> col))
					{
						const float x = left + (i * 6 + col) * cell, y = top + row * cell;
						paintRoundRect(c, x + cell / 2.0f, y + cell / 2.0f, cell / 2.0f, cell / 2.0f, 0.0f, 0.0f, color);
					}
				}
			}
			break;
		}
	}
}

/* Labels in the language of the game (first line of "install.win") */
enum
{
	L_GAS, L_BRAKE, L_HANDBRAKE1, L_HANDBRAKE2, L_VIEW, L_LOOKBACK1, L_LOOKBACK2, L_HORN, L_WHEEL, L_TILT, L_ACCEPT, L_RESET,
	L_COUNT
};
static const struct
{
	const char *language;
	const char *text[L_COUNT];
} g_labels[] = {
	{"english", {"GAS", "BRAKE", "HAND", "BRAKE", "VIEW", "LOOK", "BACK", "HORN", "WHEEL", "TILT", "ACCEPT", "RESET"}},
	{"spanish", {"ACELERAR", "FRENO", "FRENO", "DE MANO", "VISTA", "MIRAR", "ATRAS", "BOCINA", "VOLANTE", "INCLINAR", "ACEPTAR", "RESET"}},
	{"french",  {"ACCELERER", "FREIN", "FREIN", "A MAIN", "VUE", "REGARD", "ARRIERE", "KLAXON", "VOLANT", "INCLINER", "VALIDER", "RESET"}},
	{"german",  {"GAS", "BREMSE", "HAND", "BREMSE", "KAMERA", "BLICK", "ZURUECK", "HUPE", "LENKRAD", "NEIGEN", "OK", "RESET"}},
	{"italian", {"ACCELERA", "FRENO", "FRENO", "A MANO", "VISTA", "GUARDA", "DIETRO", "CLACSON", "VOLANTE", "INCLINA", "CONFERMA", "RESET"}},
	{"swedish", {"GAS", "BROMS", "HAND", "BROMS", "VY", "TITTA", "BAKAT", "TUTA", "RATT", "LUTA", "OK", "RESET"}},
};
static int32_t g_language = -1;

static const char *label(int32_t id)
{
	if (g_language < 0)
	{
		/* e.g. "400 english", the game runs in its data directory */
		FILE *f = fopen("install.win", "rb");
		char line[128] = {0};
		int32_t i;
		g_language = 0;
		if (f)
		{
			if (fgets(line, sizeof line, f))
			{
				for (i = 0; line[i]; ++i)
					line[i] = tolower((unsigned char)line[i]);
				for (i = 0; i < (int32_t)(sizeof g_labels / sizeof *g_labels); ++i)
				{
					if (strstr(line, g_labels[i].language))
					{
						g_language = i;
						break;
					}
				}
			}
			fclose(f);
		}
		printf("Touch controls: labels in %s\n", g_labels[g_language].language); fflush(stdout);
	}
	return g_labels[g_language].text[id];
}

static const float g_colBg[4]      = {0.0f, 0.0f, 0.0f, 0.35f};
static const float g_colBgOn[4]    = {1.0f, 1.0f, 1.0f, 0.6f};
static const float g_colBorder[4]  = {1.0f, 1.0f, 1.0f, 0.75f};
static const float g_colText[4]    = {1.0f, 1.0f, 1.0f, 1.0f};
static const float g_colTextOn[4]  = {0.08f, 0.08f, 0.08f, 1.0f};
static const float g_colKnob[4]    = {1.0f, 1.0f, 1.0f, 0.9f};
static const float g_colKnobDot[4] = {0.17f, 0.44f, 0.84f, 1.0f};

enum
{
	T_WHITE,
	T_RING,
	T_KNOB,
	T_LEVER, /* Gear lever slot */
	T_LEVER_KNOB,
	T_GEARS, /* Gear labels: R, N, 1 .. 8 */
	T_BUTTONS = T_GEARS + 10, /* Normal and pressed texture per control, from C_GAS */
	T_COUNT = T_BUTTONS + (C_COUNT - C_GAS) * 2
};

#define LEVER_KNOB_R(u) (34.0f * (u))


static GLuint g_program, g_vShader, g_fShader;
static GLint g_aPosLoc, g_aUVLoc, g_uColorLoc;
static GLuint g_tex[T_COUNT];
static float g_texScale = -1.0f;
static int32_t g_texHeight;

static const char g_vSrc[] =
	"precision mediump float;"
	"attribute vec2 aPos;"
	"attribute vec2 aUV;"
	"varying vec2 vUV;"
	"void main()"
	"{"
		"vUV = aUV;"
		"gl_Position = vec4(aPos, 0.0, 1.0);"
	"}"
;
static const char g_fSrc[] =
	"precision mediump float;"
	"varying vec2 vUV;"
	"uniform sampler2D uTex;"
	"uniform vec4 uColor;"
	"void main()"
	"{"
		"gl_FragColor = texture2D(uTex, vUV) * uColor;"
	"}"
;

static GLuint compileShader(GLenum type, const char *src)
{
	GLuint shader = glCreateShader(type);
	GLint status = 0;
	glShaderSource(shader, 1, &src, NULL);
	glCompileShader(shader);
	glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
	if (!status)
	{
		printf("Touch controls: shader compilation failed\n"); fflush(stdout);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

static BOOL createProgram(void)
{
	GLint status = 0;

	g_vShader = compileShader(GL_VERTEX_SHADER, g_vSrc);
	g_fShader = compileShader(GL_FRAGMENT_SHADER, g_fSrc);
	if (!g_vShader || !g_fShader)
		return false;

	g_program = glCreateProgram();
	glAttachShader(g_program, g_vShader);
	glAttachShader(g_program, g_fShader);
	glLinkProgram(g_program);
	glGetProgramiv(g_program, GL_LINK_STATUS, &status);
	if (!status)
	{
		printf("Touch controls: shader link failed\n"); fflush(stdout);
		return false;
	}

	g_aPosLoc = glGetAttribLocation(g_program, "aPos");
	g_aUVLoc = glGetAttribLocation(g_program, "aUV");
	g_uColorLoc = glGetUniformLocation(g_program, "uColor");

	glUseProgram(g_program);
	glUniform1i(glGetUniformLocation(g_program, "uTex"), 0);
	return true;
}

static Canvas newCanvas(float w, float h)
{
	Canvas c;
	c.w = SDL_max((int32_t)ceilf(w), 1);
	c.h = SDL_max((int32_t)ceilf(h), 1);
	c.px = (float *)calloc(c.w * c.h * 4, sizeof(float));
	return c;
}

static void uploadCanvas(GLuint tex, Canvas *c)
{
	uint8_t *data = (uint8_t *)malloc(c->w * c->h * 4);
	int32_t i;
	for (i = 0; i < c->w * c->h * 4; ++i)
		data[i] = (uint8_t)(SDL_clamp(c->px[i], 0.0f, 1.0f) * 255.0f + 0.5f);

	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, c->w, c->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);

	free(data);
	free(c->px);
	c->px = NULL;
}

static void paintRoundButton(Canvas *c, int32_t ctrl, BOOL on, float u)
{
	const float cx = c->w / 2.0f, cy = c->h / 2.0f, r = SDL_min(c->w, c->h) / 2.0f - 2.0f * u;
	const float *fg = on ? g_colTextOn : g_colText;
	const float s = r / 32.0f; /* Icon unit */

	paintCircle(c, cx, cy, r, 0.0f, on ? g_colBgOn : g_colBg);
	paintCircle(c, cx, cy, r, 2.0f * u, g_colBorder);

	switch (ctrl)
	{
		case C_GEARUP:
			paintSegment(c, cx - 11.0f * s, cy + 6.0f * s, cx, cy - 6.0f * s, 5.0f * s, fg);
			paintSegment(c, cx, cy - 6.0f * s, cx + 11.0f * s, cy + 6.0f * s, 5.0f * s, fg);
			break;
		case C_GEARDOWN:
			paintSegment(c, cx - 11.0f * s, cy - 6.0f * s, cx, cy + 6.0f * s, 5.0f * s, fg);
			paintSegment(c, cx, cy + 6.0f * s, cx + 11.0f * s, cy - 6.0f * s, 5.0f * s, fg);
			break;
		case C_PAUSE:
			paintRoundRect(c, cx - 6.0f * s, cy, 3.0f * s, 11.0f * s, 1.0f * s, 0.0f, fg);
			paintRoundRect(c, cx + 6.0f * s, cy, 3.0f * s, 11.0f * s, 1.0f * s, 0.0f, fg);
			break;
		case C_CAMERA:
			paintRoundRect(c, cx, cy + 2.0f * s, 13.0f * s, 9.0f * s, 2.0f * s, 2.5f * s, fg);
			paintRoundRect(c, cx, cy - 8.5f * s, 5.0f * s, 2.5f * s, 1.0f * s, 0.0f, fg);
			paintCircle(c, cx, cy + 2.0f * s, 4.5f * s, 2.5f * s, fg);
			break;
	}
}

static void paintPedal(Canvas *c, int32_t ctrl, BOOL on, float u)
{
	const float cx = c->w / 2.0f, cy = c->h / 2.0f;
	const float hw = c->w / 2.0f - 2.0f * u, hh = c->h / 2.0f - 2.0f * u;
	const float *fg = on ? g_colTextOn : g_colText;

	switch (ctrl)
	{
		case C_GAS:
			paintRoundRect(c, cx, cy, hw, hh, 28.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 28.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(L_GAS), cx, cy, 2.5f * u, 2.0f * hw - 16.0f * u, fg);
			break;
		case C_BRAKE:
			paintRoundRect(c, cx, cy, hw, hh, 24.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 24.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(L_BRAKE), cx, cy, 3.0f * u, 2.0f * hw - 16.0f * u, fg);
			break;
		case C_HANDBRAKE:
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(L_HANDBRAKE1), cx, cy - 10.0f * u, 2.2f * u, 2.0f * hw - 16.0f * u, fg);
			paintTextFit(c, label(L_HANDBRAKE2), cx, cy + 10.0f * u, 2.2f * u, 2.0f * hw - 16.0f * u, fg);
			break;
		case C_CAMERA:
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(L_VIEW), cx, cy, 2.5f * u, 2.0f * hw - 16.0f * u, fg);
			break;
		case C_DPAD:
		{
			const float len = SDL_min(hw, hh), aw = len / 3.0f, s = 0.9f * u, d = len - 28.0f * u;
			const float p[5] = {cx, cy, len, aw, 10.0f * u};
			paint(c, sdCross, p, cx - len - 2.0f * u, cy - len - 2.0f * u, cx + len + 2.0f * u, cy + len + 2.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paint(c, sdCross, p, cx - len - 2.0f * u, cy - len - 2.0f * u, cx + len + 2.0f * u, cy + len + 2.0f * u, 2.0f * u, g_colBorder);
			/* Arrows */
			paintSegment(c, cx - 11.0f * s, cy - d + 6.0f * s, cx, cy - d - 6.0f * s, 5.0f * s, fg);
			paintSegment(c, cx, cy - d - 6.0f * s, cx + 11.0f * s, cy - d + 6.0f * s, 5.0f * s, fg);
			paintSegment(c, cx - 11.0f * s, cy + d - 6.0f * s, cx, cy + d + 6.0f * s, 5.0f * s, fg);
			paintSegment(c, cx, cy + d + 6.0f * s, cx + 11.0f * s, cy + d - 6.0f * s, 5.0f * s, fg);
			paintSegment(c, cx - d + 6.0f * s, cy - 11.0f * s, cx - d - 6.0f * s, cy, 5.0f * s, fg);
			paintSegment(c, cx - d - 6.0f * s, cy, cx - d + 6.0f * s, cy + 11.0f * s, 5.0f * s, fg);
			paintSegment(c, cx + d - 6.0f * s, cy - 11.0f * s, cx + d + 6.0f * s, cy, 5.0f * s, fg);
			paintSegment(c, cx + d + 6.0f * s, cy, cx + d - 6.0f * s, cy + 11.0f * s, 5.0f * s, fg);
			break;
		}
		case C_RESET:
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(L_RESET), cx, cy, 2.5f * u, 2.0f * hw - 16.0f * u, fg);
			break;
		case C_MENUOK:
			paintRoundRect(c, cx, cy, hw, hh, 28.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 28.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(L_ACCEPT), cx, cy, 2.5f * u, 2.0f * hw - 16.0f * u, fg); /* At the place of the gas pedal, accepts like a tap */
			break;
		case C_LOOKBACK:
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(L_LOOKBACK1), cx, cy - 10.0f * u, 2.2f * u, 2.0f * hw - 16.0f * u, fg);
			paintTextFit(c, label(L_LOOKBACK2), cx, cy + 10.0f * u, 2.2f * u, 2.0f * hw - 16.0f * u, fg);
			break;
		case C_HORN:
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 0.0f, on ? g_colBgOn : g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(L_HORN), cx, cy, 2.5f * u, 2.0f * hw - 16.0f * u, fg);
			break;
		case C_STEERMODE:
			/* "on" is the tilt mode here */
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 0.0f, g_colBg);
			paintRoundRect(c, cx, cy, hw, hh, 18.0f * u, 2.0f * u, g_colBorder);
			paintTextFit(c, label(on ? L_TILT : L_WHEEL), cx, cy, 2.2f * u, 2.0f * hw - 24.0f * u, g_colText);
			break;
	}
}

static void createTextures(const Layout *l)
{
	const float u = l->u;
	Canvas c;
	int32_t ctrl, on;

	if (g_tex[0] == 0)
		glGenTextures(T_COUNT, g_tex);

	/* White pixel for solid quads */
	c = newCanvas(1, 1);
	c.px[0] = c.px[1] = c.px[2] = c.px[3] = 1.0f;
	uploadCanvas(g_tex[T_WHITE], &c);

	/* Half wheel ring, (outer + 4u) from the center in each direction, 18u below */
	{
		const float pad = 4.0f * u;
		const float cx = l->wheelOuter + pad, cy = l->wheelOuter + pad;
		c = newCanvas(2.0f * (l->wheelOuter + pad), l->wheelOuter + pad + 18.0f * u);
		{
			const float p[4] = {cx, cy, l->wheelOuter, l->wheelInner};
			paint(&c, sdHalfRing, p, 0, 0, c.w, cy, 0.0f, g_colBg);
			paint(&c, sdHalfRing, p, 0, 0, c.w, cy + pad, 2.0f * u, g_colBorder);
		}
		paintSegment(&c, cx, cy - l->wheelOuter + 10.0f * u, cx, cy - l->wheelOuter + 24.0f * u, 3.0f * u, g_colKnob);
		paintSegment(&c, cx - l->wheelOuter + 10.0f * u, cy, cx - l->wheelOuter + 24.0f * u, cy, 3.0f * u, g_colBorder);
		paintSegment(&c, cx + l->wheelOuter - 10.0f * u, cy, cx + l->wheelOuter - 24.0f * u, cy, 3.0f * u, g_colBorder);
		paintCircle(&c, cx, cy, 14.0f * u, 0.0f, g_colBorder);
		uploadCanvas(g_tex[T_RING], &c);
	}

	/* Knob */
	{
		const float r = l->wheelKnob;
		c = newCanvas(2.0f * r + 4.0f, 2.0f * r + 4.0f);
		paintCircle(&c, c.w / 2.0f, c.h / 2.0f, r, 0.0f, g_colKnob);
		paintCircle(&c, c.w / 2.0f, c.h / 2.0f, 12.0f * u, 0.0f, g_colKnobDot);
		uploadCanvas(g_tex[T_KNOB], &c);
	}

	/* Gear lever: slot with + and -, knob, gear labels */
	{
		const float w = l->leverX1 - l->leverX0, h = l->leverY1 - l->leverY0;
		const char *const gears[10] = {"R", "N", "1", "2", "3", "4", "5", "6", "7", "8"};
		int32_t g;
		c = newCanvas(w, h);
		paintRoundRect(&c, w / 2.0f, h / 2.0f, w / 2.0f - 2.0f * u, h / 2.0f - 2.0f * u, w / 2.0f - 2.0f * u, 0.0f, g_colBg);
		paintRoundRect(&c, w / 2.0f, h / 2.0f, w / 2.0f - 2.0f * u, h / 2.0f - 2.0f * u, w / 2.0f - 2.0f * u, 2.0f * u, g_colBorder);
		paintRoundRect(&c, w / 2.0f, h / 2.0f, 4.0f * u, h / 2.0f - 46.0f * u, 4.0f * u, 0.0f, g_colBorder); /* Gate */
		paintText(&c, "+", w / 2.0f, 24.0f * u, 3.0f * u, g_colText);
		paintText(&c, "-", w / 2.0f, h - 24.0f * u, 3.0f * u, g_colText);
		uploadCanvas(g_tex[T_LEVER], &c);

		c = newCanvas(2.0f * LEVER_KNOB_R(u) + 4.0f, 2.0f * LEVER_KNOB_R(u) + 4.0f);
		paintCircle(&c, c.w / 2.0f, c.h / 2.0f, LEVER_KNOB_R(u), 0.0f, g_colKnob);
		uploadCanvas(g_tex[T_LEVER_KNOB], &c);

		for (g = 0; g < 10; ++g)
		{
			c = newCanvas(2.0f * LEVER_KNOB_R(u), 2.0f * LEVER_KNOB_R(u));
			paintText(&c, gears[g], c.w / 2.0f, c.h / 2.0f, 4.0f * u, g_colTextOn);
			uploadCanvas(g_tex[T_GEARS + g], &c);
		}
	}

	for (ctrl = C_GAS; ctrl < C_COUNT; ++ctrl)
	{
		const Rect *r = &l->rects[ctrl];
		for (on = 0; on < 2; ++on)
		{
			c = newCanvas(r->x1 - r->x0, r->y1 - r->y0);
			if (ctrl != C_GEARUP && ctrl != C_GEARDOWN && ctrl != C_PAUSE)
				paintPedal(&c, ctrl, on, u);
			else
				paintRoundButton(&c, ctrl, on, u);
			uploadCanvas(g_tex[T_BUTTONS + (ctrl - C_GAS) * 2 + on], &c);
		}
	}

	glBindTexture(GL_TEXTURE_2D, 0);
}

static int32_t g_w, g_h;

static void drawQuad(GLuint tex, const float *xy /* 4 corners: TL, BL, TR, BR in pixels */, float alpha)
{
	static const float uv[8] = {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f};
	float ndc[8];
	int32_t i;
	for (i = 0; i < 4; ++i)
	{
		ndc[i * 2 + 0] = xy[i * 2 + 0] / g_w * 2.0f - 1.0f;
		ndc[i * 2 + 1] = 1.0f - xy[i * 2 + 1] / g_h * 2.0f;
	}
	glBindTexture(GL_TEXTURE_2D, tex);
	glUniform4f(g_uColorLoc, 1.0f, 1.0f, 1.0f, alpha);
	glVertexAttribPointer(g_aPosLoc, 2, GL_FLOAT, GL_FALSE, 0, ndc);
	glVertexAttribPointer(g_aUVLoc, 2, GL_FLOAT, GL_FALSE, 0, uv);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static void drawRect(GLuint tex, float x0, float y0, float x1, float y1, float alpha)
{
	const float xy[8] = {x0, y0, x0, y1, x1, y0, x1, y1};
	drawQuad(tex, xy, alpha);
}

void touchControlsRender(int32_t width, int32_t height)
{
	Layout l;
	float alpha, steer, sn, cs;
	int32_t ctrl, mode, tex;

	mode = overlayVisible();
	if (!mode || width <= 0 || height <= 0)
		return;

	if (!g_program && !createProgram())
	{
		g_mode = 0; /* Don't try again */
		return;
	}

	computeLayout(width, height, &l);
	if (g_texScale != l.u || g_texHeight != height)
	{
		createTextures(&l);
		g_texScale = l.u;
		g_texHeight = height;
	}

	g_w = width;
	g_h = height;
	alpha = g_opacity / 100.0f;

	glViewport(0, 0, width, height);
	glScissor(0, 0, width, height);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glUseProgram(g_program);
	glEnableVertexAttribArray(g_aPosLoc);
	glEnableVertexAttribArray(g_aUVLoc);
	glActiveTexture(GL_TEXTURE0);

	/* Half wheel, only in the race with wheel steering (the pause menu has the D-pad) */
	if (!g_tiltSteering && mode == OVERLAY_RACE)
	{
		const float pad = 4.0f * l.u;
		const float x0 = l.wheelX - l.wheelOuter - pad, y0 = l.wheelY - l.wheelOuter - pad;
		const float a = alpha;
		float kx, ky, hw, xy[8];

		drawRect(g_tex[T_RING], x0, y0, x0 + 2.0f * (l.wheelOuter + pad), l.wheelY + 18.0f * l.u, a);

		steer = g_wheelSteer;
		sn = sinf(steer * WHEEL_MAX_DEG * (float)M_PI / 180.0f);
		cs = cosf(steer * WHEEL_MAX_DEG * (float)M_PI / 180.0f);
		kx = l.wheelX + sn * l.wheelKnobOrbit;
		ky = l.wheelY - cs * l.wheelKnobOrbit;

		/* Spoke from the hub to the knob */
		hw = 3.0f * l.u;
		xy[0] = kx - cs * hw;      xy[1] = ky - sn * hw;
		xy[2] = l.wheelX - cs * hw; xy[3] = l.wheelY - sn * hw;
		xy[4] = kx + cs * hw;      xy[5] = ky + sn * hw;
		xy[6] = l.wheelX + cs * hw; xy[7] = l.wheelY + sn * hw;
		drawQuad(g_tex[T_WHITE], xy, a * 0.55f);

		drawRect(g_tex[T_KNOB], kx - l.wheelKnob - 2.0f, ky - l.wheelKnob - 2.0f, kx + l.wheelKnob + 2.0f, ky + l.wheelKnob + 2.0f, a);
	}

	for (ctrl = C_GAS; ctrl < C_COUNT; ++ctrl)
	{
		const Rect *r = &l.rects[ctrl];
		const int32_t on = (ctrl == C_STEERMODE) ? g_tiltSteering : (g_pressed[ctrl] > 0);
		if (ctrl == C_STEERMODE && !g_accelAvailable)
			continue;
		if (!ctrlShown(ctrl, mode == OVERLAY_PAUSE))
			continue;
		if (ctrl == C_GEARUP || ctrl == C_GEARDOWN)
			continue; /* Drawn as the gear lever below */
		tex = ctrl;
		drawRect(g_tex[T_BUTTONS + (tex - C_GAS) * 2 + on], r->x0, r->y0, r->x0 + ceilf(r->x1 - r->x0), r->y0 + ceilf(r->y1 - r->y0), alpha);
	}

	/* Sequential gear lever with the current gear on the knob, pushed up / down while pressed */
	if (mode == OVERLAY_RACE)
	{
		const float kr = LEVER_KNOB_R(l.u);
		const float kx = (l.leverX0 + l.leverX1) / 2.0f;
		float ky = (l.leverY0 + l.leverY1) / 2.0f;
		int32_t gear = nfsHudGearIndex;
		{
			/* Debug: both gear values of the car when they change */
			static int32_t lastA = -100, lastB = -100;
			const int32_t b = nfsHudGear ? nfsHudGear[0] : -1;
			if (gear != lastA || b != lastB)
			{
				lastA = gear;
				lastB = b;
				printf("Gear lever: 0x2D9=%d 0x2DA=%d\n", gear, b); fflush(stdout);
			}
		}
		if (g_pressed[C_GEARUP] > 0)
			ky -= 40.0f * l.u;
		else if (g_pressed[C_GEARDOWN] > 0)
			ky += 40.0f * l.u;
		drawRect(g_tex[T_LEVER], l.leverX0, l.leverY0, l.leverX0 + ceilf(l.leverX1 - l.leverX0), l.leverY0 + ceilf(l.leverY1 - l.leverY0), alpha);
		drawRect(g_tex[T_LEVER_KNOB], kx - kr - 2.0f, ky - kr - 2.0f, kx + kr + 2.0f, ky + kr + 2.0f, alpha);
		if (gear >= 0 && gear < 10)
			drawRect(g_tex[T_GEARS + gear], kx - kr, ky - kr, kx + kr, ky + kr, 1.0f);
	}

	glDisableVertexAttribArray(g_aPosLoc);
	glDisableVertexAttribArray(g_aUVLoc);
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_BLEND);
}

void touchControlsGlDestroy(void)
{
	/* Called with the old GL context still current, before it is destroyed */
	if (g_tex[0] != 0)
		glDeleteTextures(T_COUNT, g_tex);
	memset(g_tex, 0, sizeof g_tex);
	g_texScale = -1.0f;
	if (g_program)
	{
		glDeleteProgram(g_program);
		g_program = 0;
	}
	if (g_vShader)
	{
		glDeleteShader(g_vShader);
		g_vShader = 0;
	}
	if (g_fShader)
	{
		glDeleteShader(g_fShader);
		g_fShader = 0;
	}
}

#endif // __ANDROID__
