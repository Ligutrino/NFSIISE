// SPDX-License-Identifier: MIT

#include "User32.h"
#ifdef __ANDROID__
#include "TouchControls.h"
#endif

#include <SDL2/SDL_messagebox.h>
#include <SDL2/SDL_events.h>
#include <SDL2/SDL_video.h>
#include <SDL2/SDL_timer.h>
#include <SDL2/SDL_keyboard.h>
#include <SDL2/SDL_atomic.h>

#include <stdio.h>

static const uint8_t sdl_to_windows_scancode_table[100] =
{
	0x00, 0x00, 0x00, 0x00, 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21,
	0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19,
	0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,
	0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
	0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B,
	0x00, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3A, 0x3B, 0x3C,
	0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,
	0x37, 0x46, 0x59, 0x52, 0x47, 0x49, 0x53, 0x4F, 0x51, 0x4D,
	0x4B, 0x50, 0x48, 0x45, 0x35, 0x37, 0x4A, 0x4E, 0x1C, 0x4F,
	0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49, 0x52, 0x53
};

/*
 * Text entry (player name after a race, network names): the game calls
 * nfsTextInputBegin()/nfsTextInputEnd() around its text edit loops. On Android this
 * shows the system keyboard; its letters come back as SDL_TEXTINPUT (WM_CHAR) and
 * Backspace/Enter as key presses. Called from the game thread, applied by the window
 * thread in GetMessageA_wrap().
 */
#ifdef __ANDROID__
#include <jni.h>
#include <SDL2/SDL_system.h>

static SDL_atomic_t textInputWanted;
static int textInputShown;
static void showSystemKeyboard(int show)
{
	/* NFSIISE.java shows a plain keyboard (no word predictions) for the game */
	JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
	jobject activity = (jobject)SDL_AndroidGetActivity();
	if (!env || !activity)
		return;
	jclass cls = (*env)->GetObjectClass(env, activity);
	jmethodID method = (*env)->GetStaticMethodID(env, cls, "showGameKeyboard", "(Z)V");
	if (method)
		(*env)->CallStaticVoidMethod(env, cls, method, (jboolean)(show != 0));
	if ((*env)->ExceptionCheck(env))
		(*env)->ExceptionClear(env);
	(*env)->DeleteLocalRef(env, cls);
	(*env)->DeleteLocalRef(env, activity);
}
static void updateTextInput(void)
{
	const int wanted = SDL_AtomicGet(&textInputWanted) > 0;
	if (wanted == textInputShown)
		return;
	textInputShown = wanted;
	showSystemKeyboard(wanted);
	fprintf(stderr, "Text input: system keyboard %s\n", wanted ? "shown" : "hidden");
}
/* A character typed on the system keyboard, as the game's WM_CHAR (Latin-1) */
JNIEXPORT void JNICALL Java_org_zaps166_NFSIISE_NFSIISE_nativeTypeChar(JNIEnv *env, jclass cls, jint c)
{
	(void)env;
	(void)cls;
	SDL_Event event;
	SDL_zero(event);
	event.type = WM_CHR_SDL;
	event.user.data1 = (void *)(uintptr_t)(c & 0xFF);
	event.user.data2 = (void *)(uintptr_t)1; // Repeat count 1
	SDL_PushEvent(&event);
}
void nfsTextInputBegin(void)
{
	SDL_AtomicAdd(&textInputWanted, 1);
}
void nfsTextInputEnd(void)
{
	SDL_AtomicAdd(&textInputWanted, -1);
}
#else
void nfsTextInputBegin(void)
{
}
void nfsTextInputEnd(void)
{
}
#endif

extern int32_t winWidth, winHeight;
extern uint32_t fullScreenFlag;
extern SDL_Window *sdlWin;
extern float dpr;

BOOL needRecreateGl = false;
BOOL windowResized = false;

WindowProc wndProc;

SDL_TouchID touchId = 0;
float touchDX = 0.0f, touchDY = 0.0f;
static float touchDXY = 0.0f;
static uint32_t touchTimeStamp = 0;
static SDL_TimerID tapEnterTimerId = 0;
static uint32_t tapEnterTimerCallback(uint32_t interval, void *param)
{
	SDL_Event event;
	memset(&event, 0, sizeof event);
	event.key.keysym.sym = SDLK_RETURN;
	event.key.keysym.scancode = SDL_SCANCODE_RETURN;
	if (interval == 1)
	{
		event.type = SDL_KEYDOWN;
		SDL_PushEvent(&event);
		return 100;
	}
	event.type = SDL_KEYUP;
	SDL_PushEvent(&event);
	tapEnterTimerId = 0;
	return 0;
}

#ifdef NFS_CPP
	void wrap_stdcall4(void *this, void *func, void *arg0, int32_t arg1, int32_t arg2, int32_t arg3);

	#define wndProc(a,b,c,d) \
		wrap_stdcall4(this, wndProc, GAME_HWND(a), b, c, d);
	#ifdef NFS_GUEST_ARENA
		#define GAME_HWND(a) ((void *)1)
	#else
		#define GAME_HWND(a) (a)
	#endif
#endif

static SDL_TimerID timerID;
uint32_t watchdogTimer(uint32_t interval, void *param);

#ifdef __ANDROID__
/*
 * Android Back arrives as a key press and release a few milliseconds apart
 * (with gesture navigation both come at once). During a race the game samples
 * whether Escape is held on its own timer, so such a short press is lost.
 * Keep Escape held for a while before releasing it.
 */
#define BACK_HOLD_MS 100
static uint32_t backDownTicks;
static uint32_t backReleaseTimerCallback(uint32_t interval, void *param)
{
	SDL_Event event;
	memset(&event, 0, sizeof event);
	event.type = SDL_KEYUP;
	event.key.state = SDL_RELEASED;
	event.key.keysym.sym = SDLK_ESCAPE;
	event.key.keysym.scancode = SDL_SCANCODE_ESCAPE;
	SDL_PushEvent(&event);
	return 0;
}

/*
 * Freeze the game while the app is in the background: the game thread waits
 * in grBufferSwap() and the game clock (SDL_GetTicks_wrap) does not advance.
 */
static SDL_mutex *bgMutex;
static SDL_cond *bgCond;
static volatile BOOL inBackground;
static uint32_t bgStartTicks, bgPausedTicks;
volatile BOOL appExiting;

static void setInBackground(BOOL background)
{
	if (!bgMutex)
	{
		bgMutex = SDL_CreateMutex();
		bgCond = SDL_CreateCond();
	}
	SDL_LockMutex(bgMutex);
	if (background && !inBackground)
	{
		bgStartTicks = SDL_GetTicks();
		inBackground = true;
		printf("App in background: game frozen\n");
	}
	else if (!background && inBackground)
	{
		uint32_t paused = SDL_GetTicks() - bgStartTicks;
		bgPausedTicks += paused;
		inBackground = false;
		printf("App in foreground after %u ms\n", paused);
		SDL_CondBroadcast(bgCond);
	}
	SDL_UnlockMutex(bgMutex);
}

void waitWhileInBackground(void)
{
	if (!bgMutex || !inBackground)
		return;
	SDL_LockMutex(bgMutex);
	while (inBackground && !appExiting)
		SDL_CondWaitTimeout(bgCond, bgMutex, 500);
	SDL_UnlockMutex(bgMutex);
}

uint32_t gameTicks(void)
{
	uint32_t now = SDL_GetTicks();
	uint32_t paused = bgPausedTicks;
	if (inBackground)
		paused += now - bgStartTicks;
	return now - paused;
}
#endif

REALIGN STDCALL uint32_t DefWindowProcA_wrap(void *hWnd, uint32_t uMsg, uint32_t wParam, uint32_t lParam)
{
	if (uMsg == WM_DESTROY)
	{
		SDL_DestroyWindow(sdlWin);
		sdlWin = NULL;
	}
	return 0;
}
REALIGN STDCALL BOOL DestroyWindow_wrap(void *hWnd)
{
	SDL_Event event;
	event.type = WM_DESTROY;
	if (timerID)
	{
		SDL_RemoveTimer(timerID);
		timerID = 0;
	}
	return SDL_PushEvent(&event) == 1;
}

REALIGN STDCALL BOOL PostMessageA_wrap(void *hWnd, uint32_t uMsg, uint32_t wParam, uint32_t lParam)
{
	if (uMsg >= WM_USER && uMsg < WM_USER_END)
	{
		SDL_Event event;
		event.type = uMsg + SDL_USEREVENT - WM_USER;
		event.user.code = lParam;
		return SDL_PushEvent(&event) == 1;
	}
	return false;
}
REALIGN STDCALL BOOL GetMessageA_wrap(MSG *msg, void *hWnd, uint32_t wMsgFilterMin, uint32_t wMsgFilterMax)
{
	static uint32_t lastLParam;
	BOOL br;
	SDL_Event event;
	memset(msg, 0, sizeof(MSG));
	do
	{
		br = true;
#ifdef __ANDROID__
		updateTextInput();
#endif
		if (SDL_WaitEventTimeout(&event, 1))
		{
			switch (event.type)
			{
				case SDL_APP_WILLENTERBACKGROUND:
					msg->uMsg = WM_KILLFOCUS;
					break;
				case SDL_APP_DIDENTERFOREGROUND:
					msg->uMsg = WM_SETFOCUS;
					needRecreateGl = true;
#ifdef __ANDROID__
					/* The game thread is waiting in grBufferSwap() and will recreate the GL context */
					setInBackground(false);
#endif
					break;
				case SDL_WINDOWEVENT:
					switch (event.window.event)
					{
						case SDL_WINDOWEVENT_RESIZED:
							winWidth  = event.window.data1 * dpr;
							winHeight = event.window.data2 * dpr;
							windowResized = true;
							br = false;
							break;
					}
					break;
				case WM_DESTROY:
					msg->uMsg = event.type;
					break;
				case SDL_QUIT:
					timerID = SDL_AddTimer(2500, watchdogTimer, NULL);
					return 0;
				case SDL_KEYDOWN:
#ifdef __ANDROID__
					touchControlsKeyDown(&event);
#endif
					if (event.key.keysym.sym == SDLK_RETURN && (event.key.keysym.mod & KMOD_LALT))
					{
						if (!event.key.repeat)
							SDL_SetWindowFullscreen(sdlWin, (SDL_GetWindowFlags(sdlWin) & fullScreenFlag) ? SDL_FALSE : fullScreenFlag);
						br = false;
						break;
					}
					//no break
				case SDL_KEYUP:
				{
					SDL_Scancode scancode = event.key.keysym.scancode;
					SDL_Keycode sym = event.key.keysym.sym;

#ifdef __ANDROID__
					if (sym == SDLK_AC_BACK)
					{
						if (event.type == SDL_KEYDOWN)
						{
							if (!event.key.repeat)
								backDownTicks = SDL_GetTicks();
						}
						else
						{
							uint32_t held = SDL_GetTicks() - backDownTicks;
							if (held < BACK_HOLD_MS)
							{
								/* Release Escape later, see backReleaseTimerCallback() */
								SDL_AddTimer(BACK_HOLD_MS - held, backReleaseTimerCallback, NULL);
								br = false;
								break;
							}
						}
						sym = SDLK_ESCAPE;
						scancode = SDL_SCANCODE_ESCAPE;
					}
#endif

					BOOL isWMChar = false;

					msg->lParam = 1;

					switch (sym)
					{
						case SDLK_LSHIFT:
						case SDLK_RSHIFT:
							msg->wParam = 0x10;
							break;
						case SDLK_PAGEDOWN:
							msg->wParam = 0x21;
							break;
						case SDLK_PAGEUP:
							msg->wParam = 0x22;
							break;
						case SDLK_END:
							msg->wParam = 0x23;
							break;
						case SDLK_HOME:
							msg->wParam = 0x24;
							break;
						case SDLK_LEFT:
							msg->wParam = 0x25;
							break;
						case SDLK_UP:
							msg->wParam = 0x26;
							break;
						case SDLK_RIGHT:
							msg->wParam = 0x27;
							break;
						case SDLK_DOWN:
							msg->wParam = 0x28;
							break;
						case SDLK_INSERT:
							msg->wParam = 0x2D;
							break;
						case SDLK_DELETE:
							msg->wParam = 0x2E;
							break;
						case SDLK_KP_0:
							msg->wParam = 0x60;
							break;
						case SDLK_KP_1:
							msg->wParam = 0x61;
							break;
						case SDLK_KP_2:
							msg->wParam = 0x62;
							break;
						case SDLK_KP_3:
							msg->wParam = 0x63;
							break;
						case SDLK_KP_4:
							msg->wParam = 0x64;
							break;
						case SDLK_KP_5:
							msg->wParam = 0x65;
							break;
						case SDLK_KP_6:
							msg->wParam = 0x66;
							break;
						case SDLK_KP_7:
							msg->wParam = 0x67;
							break;
						case SDLK_KP_8:
							msg->wParam = 0x68;
							break;
						case SDLK_KP_9:
							msg->wParam = 0x69;
							break;
						case SDLK_KP_MULTIPLY:
							msg->wParam = 0x6A;
							break;
						case SDLK_KP_PLUS:
							msg->wParam = 0x6B;
							break;
						case SDLK_KP_MINUS:
							msg->wParam = 0x6D;
							break;
						case SDLK_KP_PERIOD:
							msg->wParam = 0x6E;
							break;
						case SDLK_KP_DIVIDE:
							msg->wParam = 0x6F;
							break;
						case SDLK_EQUALS:
							msg->wParam = 0xBB;
							break;
						case SDLK_MINUS:
							msg->wParam = 0xBD;
							break;
						case SDLK_PERIOD:
							msg->wParam = 0xBE;
							break;
						case SDLK_BACKQUOTE:
							msg->wParam = 0xC0;
							break;
						case SDLK_QUOTE:
							msg->wParam = 0xDE;
							break;
						case SDLK_KP_ENTER:
							sym = SDLK_RETURN;
						default:
							if (!(sym & 0x40000000))
							{
								isWMChar = sym >= SDLK_BACKSPACE && sym < SDLK_SPACE;
								msg->wParam = sym;
							}
					}

					if (msg->lParam == 1 && scancode < 100)
						msg->lParam |= sdl_to_windows_scancode_table[scancode] << 16;
					lastLParam = msg->lParam;

					SDL_Event event2;
					event2.type = WM_CHR_SDL;
					if (event.type == SDL_KEYUP)
						msg->uMsg = WM_KEYUP;
					else if (event.type == SDL_KEYDOWN)
					{
						msg->uMsg = WM_KEYDOWN;
						if (isWMChar)
						{
							event2.user.data1 = (void *)(uintptr_t)msg->wParam;
							event2.user.data2 = (void *)(uintptr_t)msg->lParam;
							SDL_PushEvent(&event2);
						}
					}

					if (sym >= SDLK_a && sym <= SDLK_z)
						msg->wParam = sym & ~0x20;
				} break;
				case SDL_TEXTINPUT:
				{
					msg->uMsg = WM_CHAR;
					msg->wParam = event.text.text[0];
					msg->lParam = lastLParam;
				} break;
				case WM_CHR_SDL:
					msg->uMsg = WM_CHAR;
					msg->wParam = (uint32_t)(uintptr_t)event.user.data1;
					msg->lParam = (uint32_t)(uintptr_t)event.user.data2;
					break;
				case SDL_FINGERDOWN:
				{
#ifdef __ANDROID__
					if (touchControlsHandleFinger(&event))
						break;
#endif
					SDL_TouchFingerEvent *fingerEvent = ((SDL_TouchFingerEvent *)&event);
					if (touchId == 0 && fingerEvent->pressure > 0.0f && SDL_GetTouchDeviceType(fingerEvent->touchId) == SDL_TOUCH_DEVICE_DIRECT)
					{
						touchId = fingerEvent->touchId;
						touchTimeStamp = SDL_GetTicks();
					}
				} break;
				case SDL_FINGERUP:
				{
#ifdef __ANDROID__
					if (touchControlsHandleFinger(&event))
						break;
#endif
					SDL_TouchFingerEvent *fingerEvent = ((SDL_TouchFingerEvent *)&event);
					if (touchId == fingerEvent->touchId)
					{
						if (touchTimeStamp > 0 && tapEnterTimerId == 0 && SDL_GetTicks() - touchTimeStamp < 250)
						{
#ifdef __ANDROID__
							if (textInputShown)
							{
								/* Typing: a tap shows the keyboard again instead of pressing Enter */
								showSystemKeyboard(1);
							}
							else
#endif
							tapEnterTimerId = SDL_AddTimer(1, tapEnterTimerCallback, NULL);
						}
						touchId = 0;
						touchDX = 0.0f;
						touchDY = 0.0f;
						touchDXY = 0.0f;
						touchTimeStamp = 0;
					}
				} break;
				case SDL_FINGERMOTION:
				{
#ifdef __ANDROID__
					if (touchControlsHandleFinger(&event))
						break;
#endif
					SDL_TouchFingerEvent *fingerEvent = ((SDL_TouchFingerEvent *)&event);
					if (touchId == fingerEvent->touchId)
					{
						touchDX += fingerEvent->dx;
						touchDY += fingerEvent->dy;
						if (touchTimeStamp > 0)
						{
							touchDXY += SDL_fabsf(fingerEvent->dx) + SDL_fabsf(fingerEvent->dy);
							if (touchDXY >= 0.01f)
							{
								/* Don't simulate key press on finger up after small motion */
								touchTimeStamp = 0;
							}
						}
					}
				} break;
				default:
					if (event.type >= SDL_USEREVENT)
					{
						msg->uMsg = event.type + WM_USER - SDL_USEREVENT;
						msg->lParam = event.user.code;
						break;
					}
					br = false;
			}
			if (br)
				return 1;
		}
		else
		{
			br = false;
		}
	} while (!br);
	return -1;
}
REALIGN STDCALL uint32_t DispatchMessageA_wrap(MAYBE_THIS const MSG *msg)
{
	wndProc(sdlWin, msg->uMsg, msg->wParam, msg->lParam);
#ifdef __ANDROID__
	/* Freeze only after the game has handled the focus loss (it stops its sound there) */
	if (msg->uMsg == WM_KILLFOCUS)
		setInBackground(true);
#endif
	return 0;
}

REALIGN STDCALL int GetKeyboardType_wrap(int typeFlag)
{
	return 0;
}

REALIGN STDCALL int MessageBoxA_wrap(void *hWnd, const char *text, const char *caption, uint32_t type)
{
	SDL_MessageBoxButtonData buttons[] = {{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "OK"}, {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 2, "Cancel"}};
	SDL_MessageBoxData msgb = {SDL_MESSAGEBOX_WARNING, NULL, caption, text, (int32_t)(type & 0x1) + 1, buttons, NULL};
	int buttonID;
	if (!SDL_ShowMessageBox(&msgb, &buttonID))
		return buttonID;
	return 1;
}
