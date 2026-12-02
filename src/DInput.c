// SPDX-License-Identifier: MIT

#include "DInput.h"
#ifdef __ANDROID__
#include "TouchControls.h"
#endif

#ifdef NFS_CPP
	void Release_wrap(void *);
	void CreateDevice_wrap(void *);
	void EnumDevices_wrap(void *);
	void QueryInterface_wrap(void *);

	void GetCapabilities_wrap(void *);
	void SetProperty_wrap(void *);
	void Acquire_wrap(void *);
	void Unacquire_wrap(void *);
	void GetDeviceState_wrap(void *);
	void GetDeviceData_wrap(void *);
	void SetDataFormat_wrap(void *);
	void SetEventNotification_wrap(void *);
	void SetCooperativeLevel_wrap(void *);
	void GetObjectInfo_wrap(void *);
	void CreateEffect_wrap(void *);
	void SendForceFeedbackCommand_wrap(void *);
	void Poll_wrap(void *);

	void SetParameters_wrap(void *);
	void Start_wrap(void *);
	void Stop_wrap(void *);
	void Download_wrap(void *);
	void Unload_wrap(void *);

	int32_t wrap_stdcall2_ret(void *this, void *func, int32_t arg0, int32_t arg1);

	static void *dinput_game_thread;

	#define WRAP_NAME(name) name##_wrap
	#define MAYBE_STATIC
#else
	#define WRAP_NAME(name) name
	#define MAYBE_STATIC static
#endif

#include <SDL2/SDL_events.h>
#include <SDL2/SDL.h>

#include <stddef.h>

/*
 * COM objects given to the game. The game sees a pointer to a pointer to a vtable.
 * On 64-bit hosts the game can't use 64-bit pointers, so it gets a "holder" in game memory
 * with a 32-bit vtable of function IDs, and the holder keeps the host object pointer.
 */
#ifdef NFS_GUEST_ARENA
	typedef struct
	{
		gptr_t vtbl; // The only field visible to the game
		uint32_t numMethods;
		void *obj;
	} ComHolder;

	#define SELF(this) (*(__typeof__(*(this)) *)&((ComHolder *)(this))->obj)

	static void *createComHolder(void *obj, size_t numMethods)
	{
		ComHolder *holder = (ComHolder *)gcalloc(1, sizeof(ComHolder));
		gptr_t *vtbl = (gptr_t *)gcalloc(numMethods, sizeof(gptr_t));
		void **methods = (void **)obj;
		size_t i;
		for (i = 0; i < numMethods; ++i)
			vtbl[i] = methods[i] ? GAME_FN_ID(methods[i]) : 0;
		holder->vtbl = H2G(vtbl);
		holder->numMethods = numMethods;
		holder->obj = obj;
		return holder;
	}
	static void freeComHolder(void *holder)
	{
		gfree(G2H(((ComHolder *)holder)->vtbl));
		gfree(holder);
	}
#else
	#define SELF(this) (*(this))

	static void *createComHolder(void *obj, size_t numMethods)
	{
		void **holder = (void **)malloc(sizeof(void *));
		*holder = obj;
		return holder;
	}
	static void freeComHolder(void *holder)
	{
		free(holder);
	}
#endif
#define NUM_METHODS(type) (offsetof(type, guid) / sizeof(void *))

#define MOUSE        0x6F1D2B60
#define JOYSTICK     0x6F1D2B70
#define FORCE_CONST  0x13541C20
#define FORCE_SQUARE 0x13541C22
#define FORCE_SPRING 0x13541C27

#define USE_ORIGINAL_SPRING_VALUES 0

static SDL_JoystickID g_joyIds[2] = {-1, -1};

/* Devices which aren't usable as joystick (e.g. Android TV remote) - don't try to open them again */
#define MAX_REJECTED_JOYS 16
static SDL_JoystickID g_rejectedJoyIds[MAX_REJECTED_JOYS];
static int32_t g_numRejectedJoys;
static SDL_threadID g_mainThread;
static uint8_t g_buttonsPressedCount[2][32];

/* Accelerometer and touch controls are used only when nothing better is connected */
static BOOL g_joyIsFallback[2];
static uint32_t g_lastBetterJoyCheck[2];
static volatile uint32_t g_lastGameThreadPoll;
static volatile uint32_t g_lastProcessAxes, g_processAxesCalls; /* The game evaluates the driving controls only during the race, not in the pause menu */

extern SDL_Window *sdlWin;
extern int32_t winWidth, winHeight;
extern float dpr;

extern SDL_TouchID touchId;
extern float touchDX, touchDY;

extern int32_t joystickAxes[2][12];
extern BOOL joystickApplyDeadzone, joystickDisableAxesInMenu;
extern int32_t joystickEscButton[2], joystickResetButton[2], joystickDPadButtons[2][4];

#ifdef NFS_CPP
	extern uint32_t *dword_557540;
	extern uint32_t *mousePositionX, *mousePositionY;
	extern uint8_t *inControlAssignMode;

	#define dword_557540 (*&dword_557540)
	#define mousePositionX (*mousePositionX)
	#define mousePositionY (*mousePositionY)
	#define inControlAssignMode (*inControlAssignMode)
#else
	extern uint32_t dword_557540;
	extern uint32_t mousePositionX, mousePositionY;
	extern uint8_t inControlAssignMode;

	#define dword_557540 (&dword_557540)
#endif

static void simulateKey(int32_t keycode, int32_t scancode, uint8_t pressed, uint8_t *lastPressed)
{
	SDL_Event event = {0};
	event.key.keysym.sym = keycode;
	event.key.keysym.scancode = scancode;
	if (pressed && !*lastPressed)
	{
		event.type = SDL_KEYDOWN;
		SDL_PushEvent(&event);
		*lastPressed = pressed;
	}
	else if (!pressed && *lastPressed)
	{
		event.type = SDL_KEYUP;
		SDL_PushEvent(&event);
		*lastPressed = pressed;
	}
}

static inline int16_t convertDiToS16(int32_t magniture)
{
	return (SDL_min(magniture, 10000) * 0x7FFF) / 10000;
}
#if USE_ORIGINAL_SPRING_VALUES
static inline uint16_t convertDiToU16(uint32_t magniture)
{
	return (SDL_min(magniture, 10000u) * 0xFFFF) / 10000;
}
#endif
static inline uint32_t convertDiLength(uint32_t diLen)
{
	if (diLen == SDL_HAPTIC_INFINITY)
		return SDL_HAPTIC_INFINITY;
	return diLen / 1000;
}

static void maybeInitEffect(DirectInputDevice *dev, DirectInputEffect *eff)
{
	if (eff->joy || eff->haptic)
		return;

	if (dev->rumble)
	{
		/* Use only square force for rumble, because this API is too simple to use two forces smoothly */
		switch (eff->guid.a)
		{
			case FORCE_SQUARE:
				eff->effect.type = SDL_HAPTIC_LEFTRIGHT;
				break;
			default:
				return;
		}
		eff->joy = dev->joy;
	}
	else if (dev->haptic)
	{
		const char *effName = NULL;
		int32_t query = SDL_HapticQuery(dev->haptic);
		switch (eff->guid.a)
		{
			case FORCE_CONST:
			{
				/* Use Sine effect instead of Constant effect if it doesn't exists */
				if (query & SDL_HAPTIC_CONSTANT)
					eff->effect.type = SDL_HAPTIC_CONSTANT;
				else if (query & SDL_HAPTIC_SINE)
					eff->effect.type = SDL_HAPTIC_SINE;
				effName = "Constant";
				break;
			}
			case FORCE_SQUARE:
				/* Use Sine effect instead of Square (SDL2 doesn't have Square effect) */
				if (query & SDL_HAPTIC_SINE)
					eff->effect.type = SDL_HAPTIC_SINE;
				effName = "Sine";
				break;
			case FORCE_SPRING:
				if (query & SDL_HAPTIC_SPRING)
					eff->effect.type = SDL_HAPTIC_SPRING;
				effName = "Spring";
				break;
		}

		int32_t joyIdx = dev->guid.b;
		if (eff->effect.type != 0)
		{
			eff->haptic = dev->haptic;
			eff->useCartesian = dev->useCartesian;
			if (eff->guid.a == FORCE_CONST && eff->effect.type == SDL_HAPTIC_SINE)
			{
				printf("Effect: \"%s\" will be converted to effect: \"Sine\"\n", effName); fflush(stdout);
			}
		}
		else
		{
			printf("Effect: \"%s\" not found for joystick: %d\n", effName, joyIdx); fflush(stdout);
		}
	}
}

static BOOL isJoyRejected(SDL_JoystickID id)
{
	int32_t i;
	for (i = 0; i < g_numRejectedJoys && i < MAX_REJECTED_JOYS; ++i)
	{
		if (g_rejectedJoyIds[i] == id)
			return true;
	}
	return false;
}
static void rejectJoy(SDL_JoystickID id)
{
	g_rejectedJoyIds[g_numRejectedJoys++ % MAX_REJECTED_JOYS] = id;
}

/*
 * Open the best joystick which isn't already open at another index.
 * Devices with less than 2 axes (e.g. TV remote controls, which SDL exposes as joysticks
 * on Android TV / Google TV) are skipped, so they keep working as keyboard (arrows, Enter, Esc).
 * Accelerometer (Android) is used only as the first joystick and only if nothing better
 * is connected - never as the second joystick, like in v1.4.0 (a tilted tablet would
 * otherwise move the cursor in the menus).
 */
static SDL_Joystick *openBestJoystick(SDL_JoystickID otherId, BOOL allowAccelerometer, int32_t *sysIdx, BOOL *isFallback)
{
	SDL_Joystick *fallback = NULL;
	int32_t fallbackIdx = -1;

	const int32_t n = SDL_NumJoysticks();
	int32_t i;
	for (i = 0; i < n; ++i)
	{
		const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
		if (id < 0 || id == otherId || isJoyRejected(id))
			continue;

		const char *name = SDL_JoystickNameForIndex(i);
#ifndef __ANDROID__
		if (name && strstr(name, "SynPS/2"))
		{
			rejectJoy(id);
			continue;
		}
#endif

#ifdef __ANDROID__
		if (name && strcmp(name, "Android Accelerometer") == 0 && (!allowAccelerometer || touchControlsEnabled()))
			continue; /* With touch controls the accelerometer is used only for tilt steering */
		if (name && strcmp(name, TOUCH_JOYSTICK_NAME) == 0 && !allowAccelerometer)
			continue;
#endif

		SDL_Joystick *joy = SDL_JoystickOpen(i);
		if (!joy)
		{
			rejectJoy(id);
			continue;
		}

		if (SDL_JoystickNumAxes(joy) < 2)
		{
			printf("Ignoring joystick \"%s\" at system index: %d (axes: %d, buttons: %d)\n", name ? name : "", i, SDL_JoystickNumAxes(joy), SDL_JoystickNumButtons(joy)); fflush(stdout);
			SDL_JoystickClose(joy);
			rejectJoy(id);
			continue;
		}

#ifdef __ANDROID__
		if (name && (strcmp(name, "Android Accelerometer") == 0 || strcmp(name, TOUCH_JOYSTICK_NAME) == 0))
		{
			/* Touch controls are better than the accelerometer */
			if (!fallback || strcmp(name, TOUCH_JOYSTICK_NAME) == 0)
			{
				if (fallback)
					SDL_JoystickClose(fallback);
				fallback = joy;
				fallbackIdx = i;
			}
			else
			{
				SDL_JoystickClose(joy);
			}
			continue;
		}
#endif

		if (fallback)
			SDL_JoystickClose(fallback);
		*sysIdx = i;
		*isFallback = false;
		return joy;
	}

	*sysIdx = fallbackIdx;
	*isFallback = (fallback != NULL);
	return fallback;
}

#ifdef __ANDROID__
/* Is there a real joystick which could replace the accelerometer or touch controls? */
static BOOL hasBetterJoystick(SDL_JoystickID currentId, SDL_JoystickID otherId)
{
	const int32_t n = SDL_NumJoysticks();
	int32_t i;
	for (i = 0; i < n; ++i)
	{
		const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
		if (id < 0 || id == currentId || id == otherId || isJoyRejected(id))
			continue;

		const char *name = SDL_JoystickNameForIndex(i);
		if (name && (strcmp(name, "Android Accelerometer") == 0 || strcmp(name, TOUCH_JOYSTICK_NAME) == 0))
			continue;

		SDL_Joystick *joy = SDL_JoystickOpen(i);
		if (!joy)
		{
			rejectJoy(id);
			continue;
		}
		const BOOL usable = SDL_JoystickNumAxes(joy) >= 2;
		SDL_JoystickClose(joy);
		if (usable)
			return true;
		rejectJoy(id);
	}
	return false;
}

BOOL dinputRealJoystickOpen(void)
{
	return g_joyIds[0] >= 0 && !g_joyIsFallback[0];
}
static BOOL recent(uint32_t last)
{
	/* Signed difference: the game thread may store a newer time stamp after SDL_GetTicks() was read here */
	return last != 0 && (int32_t)(SDL_GetTicks() - last) < 500;
}
int32_t dinputGamePollState(void)
{
	return (recent(g_lastGameThreadPoll) ? 1 : 0) | (recent(g_lastProcessAxes) ? 2 : 0) | (inControlAssignMode ? 4 : 0);
}
BOOL dinputInRaceOrControlAssign(void)
{
	const uint32_t last = g_lastGameThreadPoll;
	/* Signed difference: the game thread may store a newer time stamp after SDL_GetTicks() was read here */
	return inControlAssignMode || (last != 0 && (int32_t)(SDL_GetTicks() - last) < 500);
}
#endif

static void ensureJoyOpen(DirectInputDevice *dev)
{
	int32_t joyIdx = dev->guid.b;
	SDL_Joystick *joy = dev->joy;

	int32_t i;

	BOOL replaceFallback = false;
#ifdef __ANDROID__
	if (joy && g_joyIsFallback[joyIdx] && SDL_GetTicks() - g_lastBetterJoyCheck[joyIdx] >= 1000)
	{
		g_lastBetterJoyCheck[joyIdx] = SDL_GetTicks();
		replaceFallback = hasBetterJoystick(g_joyIds[joyIdx], g_joyIds[1 - joyIdx]);
	}
#endif

	if (joy && (!SDL_JoystickGetAttached(joy) || replaceFallback))
	{
		if (dev->haptic)
		{
			printf("Closed haptic for joystick index: %d\n", joyIdx); fflush(stdout);
			SDL_HapticClose(dev->haptic);
			dev->haptic = NULL;
		}

		for (i = 0; i < dev->num_effects; ++i)
		{
			memset(&dev->effects[i]->effect, 0, sizeof(SDL_HapticEffect));
			dev->effects[i]->playing = false;
			dev->effects[i]->joy = NULL;
			dev->effects[i]->haptic = NULL;
			dev->effects[i]->effect_idx = -1;
		}

		SDL_JoystickClose(joy);
		dev->joy = joy = NULL;

		g_joyIds[joyIdx] = -1;
		g_joyIsFallback[joyIdx] = false;

		dev->rumble = false;

		printf("Closed joystick at index: %d\n", joyIdx); fflush(stdout);
	}

	if (!joy)
	{
		if (joyIdx == 1 && g_joyIds[0] < 0)
			return; // First joystick not open - don't open second joystick

		int32_t sysIdx = -1;
		BOOL isFallback = false;
		dev->joy = joy = openBestJoystick(g_joyIds[1 - joyIdx], joyIdx == 0, &sysIdx, &isFallback);
		if (joy)
		{
			g_joyIds[joyIdx] = SDL_JoystickInstanceID(joy);
			g_joyIsFallback[joyIdx] = isFallback;
			printf("Joystick \"%s\" opened at system index: %d at index: %d, axes: %d, buttons: %d, hats: %d\n", SDL_JoystickName(joy), sysIdx, joyIdx, SDL_JoystickNumAxes(joy), SDL_JoystickNumButtons(joy), SDL_JoystickNumHats(joy)); fflush(stdout);
		}
		if (!joy)
			return;

		dev->haptic = SDL_HapticOpenFromJoystick(joy);
		if (dev->haptic)
		{
			printf("Haptic opened for joystick index: %d", joyIdx);
		}
		else
		{
			/* Try to open haptic by matching the name with joystick name */
			const char *joyName = SDL_JoystickName(joy);
			const int32_t n = SDL_NumHaptics();
			for (i = 0; i < n; ++i)
			{
				if (SDL_HapticOpened(i) == SDL_TRUE)
					continue;

				const char *name = SDL_HapticName(i);
				if (strcmp(name, joyName) == 0)
				{
					dev->haptic = SDL_HapticOpen(i);
					if (dev->haptic)
					{
						printf("Haptic \"%s\" opened at system index: %d for joystick index: %d", name, i, joyIdx);
					}
					break;
				}
			}
		}

		if (dev->haptic)
		{
			int32_t hapticNumAxes = SDL_HapticNumAxes(dev->haptic);

			if (hapticNumAxes == 1)
				dev->useCartesian = true;
#ifdef linux
			else if (hapticNumAxes == 2 && SDL_JoystickGetType(joy) == SDL_JOYSTICK_TYPE_WHEEL)
				dev->useCartesian = true; //Linux detects Logitech G29 as 2-axis haptic device
#endif
			else
				dev->useCartesian = false;

			printf(", num axes: %d, %s coordinates\n", hapticNumAxes, dev->useCartesian ? "cartesian" : "polar");
			fflush(stdout);

			/* Re-apply gain */
			if (dev->gain < 100)
				SDL_HapticSetGain(dev->haptic, dev->gain);
		}
		else if (SDL_JoystickGetType(joy) == SDL_JOYSTICK_TYPE_GAMECONTROLLER)
		{
			/* Use rumble as a fallback */
			dev->rumble = SDL_JoystickHasRumble(joy);
			if (dev->rumble)
			{
				printf("Using rumble for joystick index: %d\n", joyIdx); fflush(stdout);
			}
		}

		/* Re-open effects */
		for (i = 0; i < dev->num_effects; ++i)
			maybeInitEffect(dev, dev->effects[i]);
	}
}

static void maybeRestartEffect(DirectInputEffect *eff)
{
	if (!eff->playing)
		return;

//	fprintf(stderr, "[%p] Start effect 0x%.2X\n", eff, eff->effect.type);

	if (eff->joy)
	{
		const SDL_HapticLeftRight *lr = &eff->effect.leftright;
		uint32_t gain = SDL_min(*eff->gain, 100u);
		if (gain > 0)
		{
			SDL_JoystickRumble(eff->joy, lr->large_magnitude * gain / 100, lr->small_magnitude * gain / 100, lr->length);
		}
	}
	else if (eff->haptic && eff->effect_idx >= 0)
	{
		SDL_HapticRunEffect(eff->haptic, eff->effect_idx, 1);
	}
}
static void maybeStopEffect(DirectInputEffect *eff, BOOL pause)
{
	if (!eff->playing)
		return;

//	fprintf(stderr, "[%p] Stop effect 0x%.2X\n", eff, eff->effect.type);

	if (eff->joy)
	{
		SDL_JoystickRumble(eff->joy, 0, 0, 0);
	}
	else if (eff->haptic && eff->effect_idx >= -1)
	{
		SDL_HapticStopEffect(eff->haptic, eff->effect_idx);
	}

	if (!pause)
		eff->playing = false;
}

static void setEffect(DirectInputEffect *dinputEffect, const DIEFFECT *di_eff)
{
	uint32_t length = convertDiLength(di_eff->duration);
	switch (dinputEffect->guid.a)
	{
		case FORCE_CONST:
		{
			const DICONSTANTFORCE *di_constant = (const DICONSTANTFORCE *)G2H(di_eff->typeSpecificParams);
			switch (dinputEffect->effect.type)
			{
				case SDL_HAPTIC_CONSTANT:
				{
					SDL_HapticConstant *sdl_constant = &dinputEffect->effect.constant;
					sdl_constant->length = length;
					sdl_constant->level = convertDiToS16(di_constant->magnitude);
					if (dinputEffect->useCartesian)
					{
						sdl_constant->direction.type = SDL_HAPTIC_CARTESIAN;
						int32_t direction = ((const int32_t *)G2H(di_eff->rglDirection))[0] / 100;
	//					fprintf(stderr, "Constant: %d\n", direction);
						if (direction > 0 && direction < 180)
						{
							int32_t tmp = direction;
							if (tmp > 90)
								tmp = 180 - tmp;
							sdl_constant->level = sdl_constant->level * tmp / 90; //Reduce level if not 90 degrees
							sdl_constant->direction.dir[0] = 1;
						}
						else if (direction > 180 && direction < 360)
						{
							int32_t tmp = direction - 180;
							if (tmp > 90)
								tmp = 180 - tmp;
							sdl_constant->level = sdl_constant->level * tmp / 90; //Reduce level if not 270 degrees
							sdl_constant->direction.dir[0] = -1;
						}
						else if (SDL_HapticQuery(dinputEffect->haptic) & SDL_HAPTIC_SINE)
						{
							/* Use sine force for 0 or 180 (can't determine the direction) */
							SDL_HapticEffect backup = dinputEffect->effect;
							memset(&dinputEffect->effect, 0, sizeof(SDL_HapticEffect));
							dinputEffect->effect.type = SDL_HAPTIC_SINE;
							dinputEffect->constantToSineDivider = 2;
							setEffect(dinputEffect, di_eff);
							dinputEffect->constantToSineDivider = 0;
							dinputEffect->effect = backup;
							return;
						}
						else
						{
							/* Disable effect if sine force is not supported for 0 or 180 */
							sdl_constant->level = 0;
						}
					}
					else
					{
						sdl_constant->direction.type = SDL_HAPTIC_POLAR;
						sdl_constant->direction.dir[0] = ((const int32_t *)G2H(di_eff->rglDirection))[0];
					}
					break;
				}
				case SDL_HAPTIC_SINE:
				{
					/* Convert constant force to sine force */
					SDL_HapticPeriodic *sdl_periodic = &dinputEffect->effect.periodic;
					sdl_periodic->length = length;
					sdl_periodic->period = 75;
					sdl_periodic->magnitude = convertDiToS16(di_constant->magnitude);
					if (dinputEffect->constantToSineDivider > 0)
						sdl_periodic->magnitude /= dinputEffect->constantToSineDivider;
					sdl_periodic->direction.type = SDL_HAPTIC_CARTESIAN;
					break;
				}
			}
			break;
		}
		case FORCE_SQUARE:
		{
			const DIPERIODIC *di_periodic = (const DIPERIODIC *)G2H(di_eff->typeSpecificParams);
			switch (dinputEffect->effect.type)
			{
				case SDL_HAPTIC_SINE:
				{
					SDL_HapticPeriodic *sdl_periodic = &dinputEffect->effect.periodic;
					sdl_periodic->length = length;
					sdl_periodic->period = convertDiLength(di_periodic->period);
					sdl_periodic->magnitude = convertDiToS16(di_periodic->magnitude);
					sdl_periodic->offset = convertDiToS16(di_periodic->offset);
					sdl_periodic->phase = di_periodic->phase;
					sdl_periodic->direction.type = SDL_HAPTIC_CARTESIAN;
					break;
				}
				case SDL_HAPTIC_LEFTRIGHT:
				{
					/* Rumble */
					SDL_HapticLeftRight *sdl_lr = &dinputEffect->effect.leftright;
					sdl_lr->length = length;
					sdl_lr->large_magnitude = convertDiToS16(di_periodic->magnitude);
					sdl_lr->small_magnitude = sdl_lr->large_magnitude;
					break;
				}
			}
			break;
		}
		case FORCE_SPRING:
		{
			const DICONDITION *di_condition = (const DICONDITION *)G2H(di_eff->typeSpecificParams);
			SDL_HapticCondition *sdl_condition = &dinputEffect->effect.condition;
			sdl_condition->length = length;
			sdl_condition->center[0] = convertDiToS16(di_condition[0].offset);
#if USE_ORIGINAL_SPRING_VALUES // When center is negative, other values are almost binary (max/off, game bug?)
			/* Deadband always 0, saturation and coeff always the same */
			sdl_condition->right_sat[0] = convertDiToU16(di_condition[0].positiveSaturation);
			sdl_condition->left_sat[0] = convertDiToU16(di_condition[0].negativeSaturation);
			sdl_condition->right_coeff[0] = convertDiToS16(di_condition[0].positiveCoefficient);
			sdl_condition->left_coeff[0] = convertDiToS16(di_condition[0].negativeCoefficient);
			sdl_condition->deadband[0] = convertDiToU16(di_condition[0].deadBand);
#else // Set saturation and coeff from center value
			int32_t val = SDL_abs(sdl_condition->center[0]);
			sdl_condition->right_sat[0]   = sdl_condition->left_sat[0]   = val * 2;
			sdl_condition->right_coeff[0] = sdl_condition->left_coeff[0] = val;
#endif
			if (dinputEffect->useCartesian)
				sdl_condition->direction.type = SDL_HAPTIC_CARTESIAN;
			else
				sdl_condition->direction.type = SDL_HAPTIC_POLAR;

//			fprintf(stderr, "Spring: %6d %6d\n",
//				sdl_condition->right_coeff[0],
//				sdl_condition->center[0]
//			);

			break;
		}
	}

	if (dinputEffect->haptic)
	{
		if (dinputEffect->effect_idx >= 0 && SDL_HapticUpdateEffect(dinputEffect->haptic, dinputEffect->effect_idx, &dinputEffect->effect) != 0)
		{
			/* Usually happens when we changed effect type */
			SDL_HapticDestroyEffect(dinputEffect->haptic, dinputEffect->effect_idx);
			dinputEffect->effect_idx = -1;
		}
		if (dinputEffect->effect_idx < 0)
		{
			dinputEffect->effect_idx = SDL_HapticNewEffect(dinputEffect->haptic, &dinputEffect->effect);
			if (dinputEffect->effect_idx < 0)
			{
				printf("%s (effect type: 0x%.2X)\n", SDL_GetError(), dinputEffect->effect.type); fflush(stdout);
			}
		}
	}
}

/// DirectInputObject

MAYBE_STATIC REALIGN STDCALL uint32_t QueryInterface(void **this, const IID *const riid, void **object)
{
	/* Joystick only */
	++((DirectInputObject *)(SELF(this) - sizeof(DirectInputObject)))->ref;
	*(gptr_t *)object = H2G(this);
//	fprintf(stderr, "QueryInterface: 0x%X %p\n", (*riid)[0], SELF(this));
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t Release(void **this)
{
	DirectInputObject *dinputObj = (DirectInputObject *)(SELF(this) - sizeof(DirectInputObject));
	if (--dinputObj->ref)
		return 0;

	if (dinputObj->is_device)
	{
		DirectInputDevice *dinputDev = ((DirectInputDevice *)SELF(this));
		if (dinputDev->guid.a == JOYSTICK)
		{
			int32_t joyIdx = dinputDev->guid.b;

//			fprintf(stderr, "Release: close device %p %d\n", dinputDev->joy, joyIdx);

			int32_t i;
			for (i = 0; i != dinputDev->num_effects; ++i)
				free((void *)dinputDev->effects[i] - sizeof(DirectInputObject));
			free(dinputDev->effects);

			if (dinputDev->haptic)
				SDL_HapticClose(dinputDev->haptic);

			if (dinputDev->joy)
				SDL_JoystickClose(dinputDev->joy);

			g_joyIds[joyIdx] = -1;
		}
	}

	free(dinputObj);
	freeComHolder(this);

//	fprintf(stderr, "Release: 0x%p\n", SELF(this));
	return 0;
}

/// DirectInputEffect

MAYBE_STATIC REALIGN STDCALL uint32_t SetParameters(DirectInputEffect **this, const DIEFFECT *eff, uint32_t flags)
{
//	fprintf(stderr, "[%p] SetParameters: %X %X\n", SELF(this), SELF(this)->effect.type, flags);
	setEffect(SELF(this), eff);
	maybeRestartEffect(SELF(this));
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t Start(DirectInputEffect **this, uint32_t iterations, uint32_t flags)
{
//	fprintf(stderr, "[%p] Start: %X %d %X\n", SELF(this), SELF(this)->effect.type, iterations, flags);
	SELF(this)->playing = true;
	maybeRestartEffect(SELF(this));
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t Stop(DirectInputEffect **this)
{
//	fprintf(stderr, "[%p] Stop: %X\n", SELF(this), SELF(this)->effect.type);
	maybeStopEffect(SELF(this), false);
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t Download(DirectInputEffect **this)
{
//	fprintf(stderr, "[%p] Download: %X\n", SELF(this), SELF(this)->real_type);
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t Unload(DirectInputEffect **this)
{
//	fprintf(stderr, "[%p] Unload: %X\n", SELF(this), SELF(this)->effect.type);
	maybeStopEffect(SELF(this), false);
	return 0;
}

/// DirectInputDevice

MAYBE_STATIC REALIGN STDCALL uint32_t GetCapabilities(DirectInputDevice **this, DIDEVCAPS *devCaps)
{
	/* Joystick only */
	if (SELF(this)->guid.a == JOYSTICK)
	{
	//	fprintf(stderr, "GetCapabilities %p\n", SELF(this));
		memset(&devCaps->flags, 0, sizeof(DIDEVCAPS) - sizeof(uint32_t));
		devCaps->flags = 0x100; //DIDC_FORCEFEEDBACK
		devCaps->buttons = 32;
		devCaps->axes = 6;
	}
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t SetProperty(DirectInputDevice **this, const GUID *const rguidProp, const DIPROPHEADER *pdiph)
{
	if (rguidProp == (void *)0x7 /*DIPROP_FFGAIN*/)
	{
		SELF(this)->gain = ((const DIPROPDWORD *)pdiph)->dwData / 100;
		if (SELF(this)->haptic)
			SDL_HapticSetGain(SELF(this)->haptic, SELF(this)->gain);
	}
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t Acquire(DirectInputDevice **this)
{
//	fprintf(stderr, "Acquire: %p %X\n", SELF(this));
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t Unacquire(DirectInputDevice **this)
{
//	fprintf(stderr, "Unacquire: %u\n", SELF(this)->ref);
	return 0;
}
static BOOL joyDebugEnabled(void)
{
	static int32_t debug = -1;
	if (debug < 0)
	{
		const char *env = getenv("NFS_JOY_DEBUG");
		debug = env && atoi(env) > 0;
	}
	return debug > 0;
}
static BOOL joyDebugTick(uint32_t *lastPrint)
{
	if (!joyDebugEnabled() || SDL_GetTicks() - *lastPrint < 1000)
		return false;
	*lastPrint = SDL_GetTicks();
	return true;
}
static uint32_t g_joyDebugLastPrint[2];
MAYBE_STATIC REALIGN STDCALL uint32_t GetDeviceState(DirectInputDevice **this, uint32_t cbData, void *data)
{
	/* Joystick only */
	if (!data || cbData != sizeof(DIJOYSTATE) || SELF(this)->guid.a != JOYSTICK)
		return 0;

	static uint32_t g_callsGame, g_callsMain;
	if (SDL_ThreadID() != g_mainThread)
	{
		g_lastGameThreadPoll = SDL_GetTicks() | 1; /* The game polls joysticks from its own thread only during the race */
		++g_callsGame;
	}
	else
	{
		++g_callsMain;
	}

	DIJOYSTATE *joyState = (DIJOYSTATE *)data;
	SDL_memset4(joyState->axes, 0x8000, 8);
	memset(joyState->buttons, 0, sizeof joyState->buttons);

	SDL_Joystick *joy = SELF(this)->joy;
	if (!joy)
		return 0;

	int32_t joyIdx = SELF(this)->guid.b;

	int32_t numButtons = SDL_min(SDL_JoystickNumButtons(joy), 32);
	int32_t numAxes = SDL_min(SDL_JoystickNumAxes(joy), 6);
	int32_t numHats = SDL_JoystickNumHats(joy);

	int32_t i;

	/* Diagnostics: NFS_JOY_DEBUG=1 prints raw axes, hat and pressed buttons once per second */
	const BOOL printDebug = joyDebugTick(&g_joyDebugLastPrint[joyIdx & 1]);
	{
		if (printDebug)
		{
			const int32_t allAxes = SDL_JoystickNumAxes(joy);
			printf("[joy %d] axes:", joyIdx);
			for (i = 0; i < allAxes; ++i)
				printf(" %d=%d", i, SDL_JoystickGetAxis(joy, i));
			printf(" | hat: %d | buttons:", numHats > 0 ? SDL_JoystickGetHat(joy, 0) : -1);
			for (i = 0; i < SDL_JoystickNumButtons(joy); ++i)
				if (SDL_JoystickGetButton(joy, i))
					printf(" %d", i);
			printf("\n");
			fflush(stdout);
		}
	}

	if (joystickEscButton[joyIdx] >= 0 && joystickEscButton[joyIdx] < numButtons)
	{
		simulateKey(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, SDL_JoystickGetButton(joy, joystickEscButton[joyIdx]), &SELF(this)->escPressed);
	}
	if (joystickResetButton[joyIdx] >= 0 && joystickResetButton[joyIdx] < numButtons)
	{
		simulateKey(SDLK_F11 + joyIdx, SDL_SCANCODE_F11 + joyIdx, SDL_JoystickGetButton(joy, joystickResetButton[joyIdx]), &SELF(this)->resetPressed);
	}
	if (numHats > 0)
	{
		uint8_t pressed[4] = {0};
		switch (SDL_JoystickGetHat(joy, 0))
		{
			case SDL_HAT_CENTERED:
				break;
			case SDL_HAT_UP:
				pressed[3] = 1;
				numButtons = 0;
				break;
			case SDL_HAT_RIGHT:
				pressed[0] = 1;
				numButtons = 0;
				break;
			case SDL_HAT_DOWN:
				pressed[2] = 1;
				numButtons = 0;
				break;
			case SDL_HAT_LEFT:
				pressed[1] = 1;
				numButtons = 0;
				break;
			default:
				numButtons = 0;
				break;
		}
		for (i = 0; i < 4; ++i)
		{
			simulateKey(SDLK_RIGHT + i, SDL_SCANCODE_RIGHT + i, pressed[i], &SELF(this)->dpadPressed[i]);
		}
	}
	else for (i = 0; i < 4; ++i)
	{
		if (joystickDPadButtons[joyIdx][i] >= 0 && joystickDPadButtons[joyIdx][i] < numButtons)
		{
			simulateKey(SDLK_RIGHT + i, SDL_SCANCODE_RIGHT + i, SDL_JoystickGetButton(joy, joystickDPadButtons[joyIdx][i]), &SELF(this)->dpadPressed[i]);
		}
	}

	//Delay the button pressed information in control assign mode to allow axis detection
	//when we have axis which works also like a button
	const BOOL delayButtons = inControlAssignMode;
	for (i = 0; i < numButtons; ++i)
	{
		BOOL ignore = false;
		int32_t j;
		if (i == joystickEscButton[joyIdx] || i == joystickResetButton[joyIdx])
		{
			ignore = true;
		}
		else for (j = 0; j < 4; ++j)
		{
			if (i == joystickDPadButtons[joyIdx][j])
				ignore = true;
		}
		if (!ignore) //Skip joystick button assigned as keyboard keys
		{
			const uint8_t maxPressedCount = 50;
			uint8_t pressed = SDL_JoystickGetButton(joy, i);
			uint8_t *pressedCount = &g_buttonsPressedCount[joyIdx][i];
			if (pressed)
			{
				if (delayButtons && *pressedCount < maxPressedCount)
					*pressedCount += 1;
			}
			else if (*pressedCount > 0)
			{
				*pressedCount -= 1;
			}
			if ((!delayButtons && *pressedCount == 0) || *pressedCount == maxPressedCount)
			{
				joyState->buttons[i] = pressed << 7;
			}
		}
	}

	const BOOL isGameThread = (g_mainThread != SDL_ThreadID());
	if (isGameThread || delayButtons || (numHats <= 0 && !joystickDisableAxesInMenu))
	{
		for (i = 0; i < numAxes; ++i)
		{
			if (joystickAxes[joyIdx][i] < 0)
				continue;

			int32_t *axis = &joyState->axes[i < 3 ? i : i + 2];
			*axis = (uint16_t)SDL_JoystickGetAxis(joy, joystickAxes[joyIdx][i]) ^ 0x8000;
			if (joystickAxes[joyIdx][i + 6] > 0)
				*axis = (*axis >> 1) + 32768;
			else if (joystickAxes[joyIdx][i + 6] < 0)
				*axis = 65535 - (*axis >> 1);
		}
	}

	if (printDebug)
	{
		printf("[joy %d] game axes:", joyIdx);
		for (i = 0; i < 8; ++i)
			printf(" %d", joyState->axes[i]);
		printf(" (%s, %s thread, calls/s game: %u main: %u, control evaluations/s: %u)\n", (isGameThread || delayButtons || (numHats <= 0 && !joystickDisableAxesInMenu)) ? "axes on" : "axes off in menu", isGameThread ? "game" : "main", g_callsGame, g_callsMain, g_processAxesCalls);
		g_callsGame = g_callsMain = g_processAxesCalls = 0;
		fflush(stdout);
	}

	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t GetDeviceData(DirectInputDevice **this, uint32_t cbObjectData, DIDEVICEOBJECTDATA *rgdod, uint32_t *pdwInOut, uint32_t dwFlags)
{
	/* Mouse only. This implementation forces the absolute position of the mouse cursor. */
	if (!rgdod || !pdwInOut || SELF(this)->guid.a != MOUSE || *pdwInOut < 3)
		return 0;

	uint32_t i;
	memset(rgdod, 0, *pdwInOut * sizeof(DIDEVICEOBJECTDATA));
	rgdod[0].dwOfs = 0; //Mouse X
	rgdod[1].dwOfs = 4; //Mouse Y
	rgdod[2].dwOfs = 12; //Mouse Click
	for (i = 3; i < *pdwInOut; ++i)
		rgdod[i].dwOfs = 8; //Nothing

	if (mousePositionX != SELF(this)->lastX || mousePositionY != SELF(this)->lastY)
	{
		/* Move the mouse cursor if game changes cursor position */
		SDL_WarpMouseInWindow(NULL, (mousePositionX / dpr * winWidth / 640.0f) + 0.5f, (mousePositionY / dpr * winHeight / 480.0f) + 0.5f);
		SELF(this)->lastX = mousePositionX;
		SELF(this)->lastY = mousePositionY;
	}
	else
	{
		if (touchId != 0)
		{
			SELF(this)->lastX += touchDX * dpr * 640.0f + 0.5f;
			SELF(this)->lastY += touchDY * dpr * 480.0f + 0.5f;
			touchDX = touchDY = 0.0f;
			rgdod[0].dwData = SELF(this)->lastX - mousePositionX;
			rgdod[1].dwData = SELF(this)->lastY - mousePositionY;
		}
		else
		{
			static int32_t lastMouseButton;
			int32_t x = 0, y = 0;
			int32_t mouseButton = SDL_GetRelativeMouseState(&x, &y) & SDL_BUTTON_LMASK;
			if (x || y) /* Only when mouse moved */
			{
				SDL_GetMouseState(&x, &y);
				SELF(this)->lastX = (x * dpr * 640.0f / winWidth)  + 0.5f;
				SELF(this)->lastY = (y * dpr * 480.0f / winHeight) + 0.5f;
				rgdod[0].dwData = SELF(this)->lastX - mousePositionX;
				rgdod[1].dwData = SELF(this)->lastY - mousePositionY;
			}
			if (!lastMouseButton)
				rgdod[2].dwData = -mouseButton;
			lastMouseButton = mouseButton;
		}
	}

	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t SetDataFormat(DirectInputDevice **this, const DIDATAFORMAT *df)
{
	/* NFSIISE uses standard data format:
	 * 	Mouse    - c_dfDIMouse
	 * 	Joystick - c_dfDIJoystick
	*/
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t SetEventNotification(DirectInputDevice **this, void *hEvent)
{
//	fprintf(stderr, "SetEventNotification: %p 0x%p\n", SELF(this), hEvent);
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t SetCooperativeLevel(DirectInputDevice **this, void *hwnd, uint32_t dwFlags)
{
//	fprintf(stderr, "SetCooperativeLevel: %p %p 0x%X\n", SELF(this), hwnd, dwFlags);
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t CreateEffect(DirectInputDevice **this, const GUID *const rguid, const DIEFFECT *di_eff, DirectInputEffect ***deff, void *punkOuter)
{
	/* Joystick only */
	DirectInputEffect *dinput_eff = (DirectInputEffect *)calloc(1, sizeof(DirectInputObject) + sizeof(DirectInputEffect));
	((DirectInputObject *)dinput_eff)->ref = 1;
	dinput_eff = (void *)dinput_eff + sizeof(DirectInputObject);
	dinput_eff->gain = &SELF(this)->gain;
	dinput_eff->effect_idx = -1;

	dinput_eff->SetParameters = WRAP_NAME(SetParameters);
	dinput_eff->Start = WRAP_NAME(Start);
	dinput_eff->Stop = WRAP_NAME(Stop);
	dinput_eff->Download = WRAP_NAME(Download);
	dinput_eff->Unload = WRAP_NAME(Unload);

	memcpy(&dinput_eff->guid, rguid, sizeof(GUID));

	maybeInitEffect(SELF(this), dinput_eff);
	setEffect(dinput_eff, di_eff);

//	fprintf(stderr, "%X %X %d\n", dinputEff->guid.a, dinputEff->effect.type, dinputEff->effect_idx);

	*(gptr_t *)deff = H2G(createComHolder(dinput_eff, NUM_METHODS(DirectInputEffect)));

	SELF(this)->num_effects += 1;

	SELF(this)->effects = (DirectInputEffect **)realloc(SELF(this)->effects, SELF(this)->num_effects * sizeof(DirectInputEffect *));
	SELF(this)->effects[SELF(this)->num_effects - 1] = dinput_eff;

	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t GetObjectInfo(DirectInputDevice **this, DIDEVICEOBJECTINSTANCEA *pdidoi, uint32_t dwObj, uint32_t dwHow)
{
	/* Joystick only */
//	fprintf(stderr, "GetObjectInfo: %p %d %d\n", SELF(this), dwObj, dwHow);
	memset(&pdidoi->guidType, 0, sizeof(DIDEVICEOBJECTINSTANCEA) - sizeof(uint32_t));
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t SendForceFeedbackCommand(DirectInputDevice **this, uint32_t flags)
{
	/* Joystick only */
//	fprintf(stderr, "[%p] SendForceFeedbackCommand: %X\n", SELF(this), flags);
	int32_t i;
	switch (flags)
	{
		case 0x01: //DISFFC_RESET
		case 0x02: //DISFFC_STOPALL
			for (i = 0; i < SELF(this)->num_effects; ++i)
				maybeStopEffect(SELF(this)->effects[i], false);
			break;
		case 0x04: //DISFFC_PAUSE
		case 0x20: //DISFFC_SETACTUATORSOFF
			for (i = 0; i < SELF(this)->num_effects; ++i)
				maybeStopEffect(SELF(this)->effects[i], true);
			break;
		case 0x08: //DISFFC_CONTINUE
		case 0x10: //DISFFC_SETACTUATORSON
			for (i = 0; i < SELF(this)->num_effects; ++i)
			{
				if (SELF(this)->effects[i]->guid.a == FORCE_SQUARE)
					maybeRestartEffect(SELF(this)->effects[i]);
			}
			break;
	}
	return 0;
}
MAYBE_STATIC REALIGN STDCALL uint32_t Poll(DirectInputDevice **this)
{
	/* Joystick only */

	SDL_JoystickUpdate();

	ensureJoyOpen(SELF(this));

	return 0;
}

/// DirectInput

MAYBE_STATIC REALIGN STDCALL uint32_t CreateDevice(void **this, const GUID *const rguid, DirectInputDevice ***directInputDevice, void *unkOuter)
{
	DirectInputDevice *dinputDev = (DirectInputDevice *)calloc(1, sizeof(DirectInputObject) + sizeof(DirectInputDevice));
	((DirectInputObject *)dinputDev)->ref = 1;
	((DirectInputObject *)dinputDev)->is_device = true;
	dinputDev = (void *)dinputDev + sizeof(DirectInputObject);

	dinputDev->QueryInterface = WRAP_NAME(QueryInterface);
	dinputDev->Release = WRAP_NAME(Release);

	dinputDev->GetCapabilities = WRAP_NAME(GetCapabilities);
	dinputDev->SetProperty = WRAP_NAME(SetProperty);
	dinputDev->Acquire = WRAP_NAME(Acquire);
	dinputDev->Unacquire = WRAP_NAME(Unacquire);
	dinputDev->GetDeviceState = WRAP_NAME(GetDeviceState);
	dinputDev->GetDeviceData = WRAP_NAME(GetDeviceData);
	dinputDev->SetDataFormat = WRAP_NAME(SetDataFormat);
	dinputDev->SetEventNotification = WRAP_NAME(SetEventNotification);
	dinputDev->SetCooperativeLevel = WRAP_NAME(SetCooperativeLevel);
	dinputDev->GetObjectInfo = WRAP_NAME(GetObjectInfo);
	dinputDev->CreateEffect = WRAP_NAME(CreateEffect);
	dinputDev->SendForceFeedbackCommand = WRAP_NAME(SendForceFeedbackCommand);
	dinputDev->Poll = WRAP_NAME(Poll);

	memcpy(&dinputDev->guid, rguid, sizeof(GUID));

	dinputDev->gain = 255;

	if (dinputDev->guid.a == MOUSE || dinputDev->guid.a == JOYSTICK)
	{
		*(gptr_t *)directInputDevice = H2G(createComHolder(dinputDev, NUM_METHODS(DirectInputDevice)));
		return 0;
	}

//	fprintf(stderr, "CreateDevice: error 0x%.8X\n", dinputDev->guid.a);
	free((void *)dinputDev - sizeof(DirectInputObject));
	return -1;
}
MAYBE_STATIC REALIGN STDCALL uint32_t EnumDevices(void **this, uint32_t devType, DIENUMDEVICESCALLBACKA callback, void *ref, uint32_t dwFlags)
{
	if (devType != 4 /* DIDEVTYPE_JOYSTICK */)
		return 0;

	uint32_t i;
	for (i = 0; i < 2; ++i)
	{
#ifdef NFS_GUEST_ARENA
		DIDEVICEINSTANCEA *deviceInstancePtr = (DIDEVICEINSTANCEA *)gcalloc(1, sizeof(DIDEVICEINSTANCEA)); // The game reads it
		#define deviceInstance (*deviceInstancePtr)
#else
		DIDEVICEINSTANCEA deviceInstance = {0};
#endif
		deviceInstance.guidInstance.a = JOYSTICK;
		deviceInstance.guidInstance.b = i;
#ifdef NFS_CPP
		BOOL cont = wrap_stdcall2_ret(dinput_game_thread, callback, (int32_t)(uintptr_t)&deviceInstance, (int32_t)(uintptr_t)ref);
	#ifdef NFS_GUEST_ARENA
		#undef deviceInstance
		gfree(deviceInstancePtr);
	#endif
		if (!cont)
#else
		if (!callback(&deviceInstance, ref))
#endif
		{
			break;
		}
	}
	return 0;
}

/// Entrypoint

REALIGN STDCALL uint32_t DirectInputCreateA_wrap(MAYBE_THIS void *hInstance, uint32_t version, DirectInput ***directInputA, void *unkOuter)
{
	DirectInput *dinput = (DirectInput *)calloc(1, sizeof(DirectInputObject) + sizeof(DirectInput));
	((DirectInputObject *)dinput)->ref = 1;
	dinput = (void *)dinput + sizeof(DirectInputObject);

	dinput->Release = WRAP_NAME(Release);
	dinput->CreateDevice = WRAP_NAME(CreateDevice);
	dinput->EnumDevices = WRAP_NAME(EnumDevices);

	*(gptr_t *)directInputA = H2G(createComHolder(dinput, sizeof(DirectInput) / sizeof(void *)));

#ifdef NFS_CPP
	dinput_game_thread = this;
#endif

	if (SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC) < 0)
		fprintf(stderr, "SDL joystick and haptic init failed: %s\n", SDL_GetError());
	else
	{
		const int32_t n = SDL_NumJoysticks();
		int32_t i;
		printf("Joysticks found by SDL: %d\n", n);
		for (i = 0; i < n; ++i)
		{
			const char *name = SDL_JoystickNameForIndex(i);
			printf("  %d: \"%s\"\n", i, name ? name : "");
		}
		fflush(stdout);
	}

	g_mainThread = SDL_ThreadID();

	return 0;
}

/// Reimplemented game functions

REALIGN REGPARM int32_t processAxes(uint32_t inputValue)
{
	int32_t ret = 0;

	g_lastProcessAxes = SDL_GetTicks() | 1;
	++g_processAxesCalls;

	int32_t axis = dword_557540[((inputValue >> 20) << 4) + ((inputValue >> 16) & 7)];

	int32_t vh = inputValue & 0xFF00;
	int32_t vl = (inputValue & 0xFF) << 8;

	if (vh == 0x6800)
	{
		// 0 in the middle of the axis value, left direction

		int32_t threshold = 0x8000;
		if (joystickApplyDeadzone)
			threshold = vh;

		// Swap values for one-quarter and three-quarter
		if (vl == 0x4E00)
			vl = 0x1A00;
		else if (vl == 0x1A00)
			vl = 0x4E00;

		if (axis < threshold)
			ret = (threshold - axis) / ((threshold - vl) >> 8);
	}
	else if (vh == 0x9800)
	{
		// 0 in the middle of the axis value, right direction

		int32_t threshold = 0x8000;
		if (joystickApplyDeadzone)
			threshold = vh;

		// Swap values for one-quarter and three-quarter
		if (vl == 0xB200)
			vl = 0xE600;
		else if (vl == 0xE600)
			vl = 0xB200;

		vl += 0x100;

		if (axis > threshold)
			ret = (axis - threshold) / ((vl - threshold) >> 8);
	}
	else if (vh == 0x1400 || vl == 0x1400)
	{
		// Full axis

		int32_t threshold = 0x0000;

		if (vl == 0x1400)
		{
			// Axis is reversed - swap axis value and swap vl<=>vh
			axis = 0xffff - axis;
			vl = vl ^ vh;
			vh = vl ^ vh;
			vl = vl ^ vh;
		}

		// Swap values for one-quarter and three-quarter
		if (vl == 0xB600)
			vl = 0x4A00;
		else if (vl == 0x4A00)
			vl = 0xB600;

		if (joystickApplyDeadzone)
			threshold = vh;

		ret = (axis - threshold) / ((vl - threshold) >> 8);
	}

	ret = SDL_clamp(ret, 0, 255);

	if (ret != 0 && joyDebugEnabled())
	{
		/* Print each active (non-zero) axis binding at most once per second */
		static uint32_t lastInput[8], lastTicks[8];
		const uint32_t slot = (inputValue ^ (inputValue >> 8) ^ (inputValue >> 16)) & 7;
		if (lastInput[slot] != inputValue || SDL_GetTicks() - lastTicks[slot] >= 1000)
		{
			lastInput[slot] = inputValue;
			lastTicks[slot] = SDL_GetTicks();
			printf("[processAxes] input=0x%08X axisSlot=%u value=%d -> %d\n", inputValue, ((inputValue >> 20) << 4) + ((inputValue >> 16) & 7), axis, ret);
			fflush(stdout);
		}
	}

	return ret;
}
