// SPDX-License-Identifier: MIT

#include "Wrapper.h"
#include "Version"
#include <SDL2/SDL.h>
#include <signal.h>
#include <sys/stat.h>
#ifdef WIN32
	#include <windows.h>
#else
	#include <sched.h>
#endif

static const char title[] = "Need For Speed II SE";

typedef void (*ProcedureType)(MAYBE_THIS_SINGLE);
static ProcedureType atExitProcedures[10];
static uint32_t atExitProcedureCount;
REALIGN STDCALL void WrapperAtExit(ProcedureType proc)
{
	if (atExitProcedureCount < 10)
		atExitProcedures[atExitProcedureCount++] = proc;
}

uint32_t watchdogTimer(uint32_t interval, void *param)
{
#ifdef __ANDROID__
	/* Don't run static destructors while game threads are still alive */
	fflush(stdout);
	fflush(stderr);
	_Exit(0);
#else
	exit(0);
#endif
}

SDL_Window *sdlWin = NULL;
float dpr = 1.0f;

#ifdef OPENGL1X
void SetBrightness(float val)
{
	SDL_SetWindowBrightness(sdlWin, val);
}
#endif

static char *settingsDir = NULL;

#ifndef WIN32
static
#endif
BOOL useOnlyOneCPU = false;

#ifndef WIN32
char *serialPort[4] = {NULL};
SDL_mutex *event_mutex;
SDL_cond *event_cond;
#endif
void exit_func(void)
{
	SDL_TimerID timerID;
	uint32_t i;

#ifndef WIN32
	signal(SIGINT, SIG_DFL);
	signal(SIGTERM, SIG_DFL);
#endif

	for (i = 0; i < atExitProcedureCount; ++i)
	{
		timerID = SDL_AddTimer(2500, watchdogTimer, NULL);
#ifdef NFS_CPP
		extern void *main_game_thread;
		CALL_GAME_FN(main_game_thread, atExitProcedures[i]);
#else
		atExitProcedures[i]();
#endif
		SDL_RemoveTimer(timerID);
	}
	atExitProcedureCount = 0;

#ifndef WIN32
	for (i = 0; i < 4; ++i)
	{
		free(serialPort[i]);
		serialPort[i] = NULL;
	}
#endif

	i = 250;
	while (sdlWin && i--)
		SDL_Delay(10);

#if !defined(WIN32) && 0 // Disabled, because currently causes deadlock on Linux
	SDL_DestroyCond(event_cond);
	event_cond = NULL;
	SDL_DestroyMutex(event_mutex);
	event_mutex = NULL;
#endif

	free(settingsDir);
	settingsDir = NULL;
}

#ifndef WIN32
	#include <sys/stat.h>
#endif
#include <unistd.h>
#include <fcntl.h>

static char *createSettingsDirPath(const char *subdir, const char *fn)
{
	char *pth = (char *)malloc(strlen(settingsDir) + strlen(subdir) + 1 + strlen(fn) + 1);
	sprintf(pth, "%s%s/%s", settingsDir, subdir, fn);
	return pth;
}
char *convertFilePath(const char *srcPth, BOOL convToLower)
{
	char *tmpFileName = NULL;
	uint32_t i;
	if (settingsDir)
	{
		if (!strncasecmp(srcPth, ".\\fedata\\pc\\config\\", 19))
			tmpFileName = createSettingsDirPath("config", srcPth + 19);
		else if (!strncasecmp(srcPth, ".\\fedata\\pc\\save\\", 17))
			tmpFileName = createSettingsDirPath("save", srcPth + 17);
		else if (!strncasecmp(srcPth, ".\\gamedata\\tmptrk\\", 18))
			tmpFileName = createSettingsDirPath("tmptrk", srcPth + 18);
		else if (!strcasecmp(srcPth, "replay.rpy"))
			tmpFileName = createSettingsDirPath("tmptrk", srcPth);
		else if (!strncasecmp(srcPth, ".\\fedata\\pc\\stats\\", 18))
		{
			i = strlen(srcPth) - 4;
			if (i > 0 && !strcasecmp(srcPth + i, ".stf"))
			{
				if (!strncasecmp(srcPth, ".\\fedata\\pc\\stats\\prh\\", 22))
					tmpFileName = createSettingsDirPath("stats/prh", srcPth + 22);
				else
					tmpFileName = createSettingsDirPath("stats", srcPth + 18);
			}
		}
	}
	if (!tmpFileName)
	{
		tmpFileName = strdup(srcPth);
#ifndef WIN32
		for (i = 0; tmpFileName[i]; ++i)
		{
			if (tmpFileName[i] == '\\')
				tmpFileName[i] = '/';
			else if (convToLower)
				tmpFileName[i] = tolower(tmpFileName[i]);
		}
#endif
	}
	return tmpFileName;
}

static inline void mkdir_wrap(const char *path, uint32_t mode)
{
#ifdef WIN32
	CreateDirectoryA(path, NULL);
#else
	mkdir(path, mode);
#endif
}

static void checkGameDirs()
{
	struct stat st;
	uint32_t i;

	if (stat("gamedata", &st) != 0 || !S_ISDIR(st.st_mode) || stat("fedata/pc", &st) != 0 || !S_ISDIR(st.st_mode))
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title,
			"Can't find \"gamedata\" and/or \"fedata\" directories!"
#ifndef WIN32
			"\nMake sure that all files and directories have small letters!"
#endif
			, NULL
		);
		exit(-1);
	}

	const char *const files[] = {
		"install.win",
		"text.eng",
		"text.fre",
		"text.ger",
		"text.ita",
		"text.spa",
		"text.swe",
	};
	for (i = 0; i < sizeof(files) / sizeof(*files); ++i)
	{
		if (stat(files[i], &st) != 0 || !S_ISREG(st.st_mode))
		{
			char text[32];
			snprintf(text, sizeof(text), "Missing %s file!", files[i]);
			SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, text, NULL);
			exit(-1);
		}
	}
}

static void signal_handler(int sig)
{
#ifndef WIN32
	if (sig == SIGPIPE)
		return;
#endif

	if (sig == SIGINT || sig == SIGTERM)
	{
		exit_func();
		exit(0);
		return;
	}

	extern BOOL contextError;
#ifndef OPENGL1X
	extern BOOL shaderError;
	extern BOOL framebufferError;
#endif // OPENGL1X
	if (contextError)
	{
#ifndef WIN32
		SDL_SetWindowFullscreen(sdlWin, SDL_FALSE);
#endif
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, "Can't create context!", NULL);
	}
#ifndef OPENGL1X
	else if (shaderError)
	{
#ifndef WIN32
		SDL_SetWindowFullscreen(sdlWin, SDL_FALSE);
#endif
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, "Error loading shaders, see console output!", NULL);
	}
	else if (framebufferError)
	{
#ifndef WIN32
		SDL_SetWindowFullscreen(sdlWin, SDL_FALSE);
#endif
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, "Can't create framebuffer!", NULL);
	}
#endif // OPENGL1X
	else
	{
		fprintf(stderr, "Application closed with a signal: %d\n", sig);
		fflush(stderr);
	}

	signal(sig, SIG_DFL);
	raise(sig);
}

static BOOL startInFullScreen = true;

int32_t joystickAxes[2][12] = {{0, 1, 2, 3, 4, 5, 0, 0, 0, 0, 0, 0}, {0, 1, 2, 3, 4, 5, 0, 0, 0, 0, 0, 0}};
int32_t initialWinWidth = 640, initialWinHeight = 480, winWidth, winHeight, vSync = 1;
BOOL joystickApplyDeadzone = false, joystickDisableAxesInMenu = false;
int32_t joystickEscButton[2] = {-1, -1}, joystickResetButton[2] = {-1, -1}, joystickDPadButtons[2][4] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}};
BOOL linearSoundInterpolation = false, keepAspectRatio = true, linearFiltering = true;
uint32_t fullScreenFlag = SDL_WINDOW_FULLSCREEN_DESKTOP, broadcast = 0xFFFFFFFF;
uint16_t PORT1 = 1030, PORT2 = 1029;
#ifndef OPENGL1X
BOOL fixedFramebufferSize = false;
BOOL framebufferLinearFiltering = true;
#endif

#ifdef __ANDROID__
#include "TouchControls.h"
#include <android/log.h>
#include <pthread.h>
#include <unistd.h>
#include <dlfcn.h>
#include <unwind.h>
#include <ucontext.h>
#include <jni.h>

/*
 * stdout and stderr go to logcat (tag "NFSIISE") and to "nfs2se.log" in the
 * app's external files dir (Android/data/org.zaps166.NFSIISE/files).
 * The log of the previous session is kept as "nfs2se-anterior.log".
 */
static int g_logPipe[2];
static int g_logFd = -1;
static void *logcatThread(void *arg)
{
	char buf[1024];
	size_t len = 0;
	ssize_t r;
	(void)arg;
	while ((r = read(g_logPipe[0], buf + len, sizeof(buf) - 1 - len)) > 0)
	{
		char *line = buf, *nl;
		if (g_logFd >= 0)
			write(g_logFd, buf + len, r);
		len += r;
		buf[len] = '\0';
		while ((nl = strchr(line, '\n')))
		{
			*nl = '\0';
			__android_log_write(ANDROID_LOG_INFO, "NFSIISE", line);
			line = nl + 1;
		}
		len -= line - buf;
		memmove(buf, line, len);
		if (len == sizeof(buf) - 1)
		{
			buf[len] = '\0';
			__android_log_write(ANDROID_LOG_INFO, "NFSIISE", buf);
			len = 0;
		}
	}
	return NULL;
}
static void openLogFile()
{
	const char *dir = SDL_AndroidGetExternalStoragePath();
	char path[512], oldPath[512];
	if (!dir || !*dir)
		return;
	snprintf(path, sizeof path, "%s/nfs2se.log", dir);
	snprintf(oldPath, sizeof oldPath, "%s/nfs2se-anterior.log", dir);
	rename(path, oldPath);
	g_logFd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
}
static void redirectOutputToLogcat()
{
	pthread_t thr;
	openLogFile();
	setvbuf(stdout, NULL, _IOLBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);
	if (pipe(g_logPipe) != 0)
		return;
	dup2(g_logPipe[1], STDOUT_FILENO);
	dup2(g_logPipe[1], STDERR_FILENO);
	if (pthread_create(&thr, NULL, logcatThread, NULL) == 0)
		pthread_detach(thr);
}

/* Crash report: signal, fault address and stack as "lib.so+0x..." */
static void crashWrite(const char *text)
{
	__android_log_write(ANDROID_LOG_FATAL, "NFSIISE", text);
	if (g_logFd >= 0)
	{
		write(g_logFd, text, strlen(text));
		write(g_logFd, "\n", 1);
	}
}
static void crashWriteAddr(const char *what, uintptr_t addr)
{
	char line[256];
	Dl_info info;
	if (addr && dladdr((void *)addr, &info) && info.dli_fname)
	{
		const char *lib = strrchr(info.dli_fname, '/');
		lib = lib ? lib + 1 : info.dli_fname;
		if (info.dli_sname)
			snprintf(line, sizeof line, "  %s %s+0x%lx (%s)", what, lib, (unsigned long)(addr - (uintptr_t)info.dli_fbase), info.dli_sname);
		else
			snprintf(line, sizeof line, "  %s %s+0x%lx", what, lib, (unsigned long)(addr - (uintptr_t)info.dli_fbase));
	}
	else
	{
		snprintf(line, sizeof line, "  %s 0x%lx", what, (unsigned long)addr);
	}
	crashWrite(line);
}
typedef struct
{
	uint32_t count;
} CrashUnwindState;
static _Unwind_Reason_Code crashUnwindCallback(struct _Unwind_Context *ctx, void *arg)
{
	CrashUnwindState *state = (CrashUnwindState *)arg;
	uintptr_t pc = _Unwind_GetIP(ctx);
	if (pc)
		crashWriteAddr("#", pc);
	if (++state->count >= 32)
		return _URC_END_OF_STACK;
	return _URC_NO_REASON;
}
static void signal_handler(int sig);
static void crashHandler(int sig, siginfo_t *info, void *ucontext)
{
	char line[128];
	ucontext_t *uc = (ucontext_t *)ucontext;
	uintptr_t pc = 0, lr = 0;
#if defined(__arm__)
	pc = uc->uc_mcontext.arm_pc;
	lr = uc->uc_mcontext.arm_lr;
#elif defined(__aarch64__)
	pc = uc->uc_mcontext.pc;
	lr = uc->uc_mcontext.regs[30];
#elif defined(__i386__)
	pc = uc->uc_mcontext.gregs[REG_EIP];
#elif defined(__x86_64__)
	pc = uc->uc_mcontext.gregs[REG_RIP];
#endif
	snprintf(line, sizeof line, "CRASH: signal %d (%s), code %d, fault address %p", sig, strsignal(sig), info ? info->si_code : 0, info ? info->si_addr : NULL);
	crashWrite(line);
	crashWriteAddr("pc", pc);
	crashWriteAddr("lr", lr);
	crashWrite("Stack:");
	CrashUnwindState state = {0};
	_Unwind_Backtrace(crashUnwindCallback, &state);
	if (g_logFd >= 0)
		fsync(g_logFd);
	signal_handler(sig);
}
static void installCrashHandler()
{
	static const int signals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
	static uint8_t altStack[65536];
	stack_t ss;
	struct sigaction sa;
	uint32_t i;

	ss.ss_sp = altStack;
	ss.ss_size = sizeof altStack;
	ss.ss_flags = 0;
	sigaltstack(&ss, NULL);

	memset(&sa, 0, sizeof sa);
	sa.sa_sigaction = crashHandler;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&sa.sa_mask);
	for (i = 0; i < sizeof signals / sizeof *signals; ++i)
		sigaction(signals[i], &sa, NULL);
}

/*
 * Exit requested by the game ("quit to system"): run the game's exit code,
 * ask Java to finishAndRemoveTask() (so it doesn't stay in Recents) and end
 * the process with _Exit(), without running static destructors while other
 * game threads are still alive. A 3 s timer ends the process if anything hangs.
 */
static volatile int g_taskRemoved;
JNIEXPORT void JNICALL Java_org_zaps166_NFSIISE_NFSIISE_nativeTaskRemoved(JNIEnv *env, jclass cls)
{
	g_taskRemoved = 1;
}
static uint32_t exitTimeoutCallback(uint32_t interval, void *param)
{
	fprintf(stderr, "Exit took more than 3 s, ending the process\n");
	fflush(stdout);
	fflush(stderr);
	_Exit(0);
	return 0;
}
static void requestFinishFromJava()
{
	JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
	jobject activity = (jobject)SDL_AndroidGetActivity();
	if (!env || !activity)
		return;
	jclass cls = (*env)->GetObjectClass(env, activity);
	jmethodID method = (*env)->GetMethodID(env, cls, "exitFromNative", "()V");
	if (method)
		(*env)->CallVoidMethod(env, activity, method);
	if ((*env)->ExceptionCheck(env))
		(*env)->ExceptionClear(env);
	(*env)->DeleteLocalRef(env, cls);
	(*env)->DeleteLocalRef(env, activity);
}
void androidExit(int exitCode)
{
	extern volatile BOOL appExiting;
	uint32_t i;

	appExiting = true;
	printf("Exit requested by the game (code %d)\n", exitCode);
	SDL_AddTimer(3000, exitTimeoutCallback, NULL);

	exit_func();

	requestFinishFromJava();
	for (i = 0; i < 100 && !g_taskRemoved; ++i)
		SDL_Delay(10);

	printf("Bye\n");
	fflush(stdout);
	fflush(stderr);
	SDL_Delay(20); /* Let the log thread write the last lines */
	_Exit(exitCode);
}
#endif

static void initializeSDL2()
{
#ifdef __ANDROID__
	redirectOutputToLogcat();
#endif
#ifdef NFS_CPP
	extern const char *binaryGameVersion;
	#define binaryGameVersion (*binaryGameVersion)
#else
	extern const char binaryGameVersion;
#endif
#ifdef ANDROID_BUILD_NUMBER
	printf("%s\n  Wrapper v%s-android.%d\n  Game    v%s\n  OpenGL  ", title, WRAPPER_VERSION, ANDROID_BUILD_NUMBER, &binaryGameVersion);
#else
	printf("%s\n  Wrapper v%s\n  Game    v%s\n  OpenGL  ", title, WRAPPER_VERSION, &binaryGameVersion);
#endif
#if defined(OPENGL1X)
	puts("1");
#elif defined(GLES2)
	puts("ES 2");
#else
	puts("2");
#endif
	fflush(stdout);

#ifdef WIN32
	SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
#endif
#ifdef __ANDROID__
	SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft");
	SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
	SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0");
	SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
	SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE_PAUSEAUDIO, "0");
#endif
	SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");

	if (SDL_Init(SDL_INIT_TIMER | SDL_INIT_AUDIO | SDL_INIT_VIDEO | SDL_INIT_EVENTS) < 0)
		fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
}

#ifdef SWAP_WINDOW_AND_GL_THREAD
REALIGN
#endif
void WrapperInit(void)
{
#ifndef SWAP_WINDOW_AND_GL_THREAD
	initializeSDL2();
#endif

#ifdef OPENGL1X
	uint32_t msaa = 0;
#endif
	FILE *f = NULL;

	SDL_JoystickEventState(SDL_IGNORE);
	SDL_ShowCursor(false);

#ifdef __ANDROID__
	if (!SDL_AndroidRequestPermission("android.permission.READ_EXTERNAL_STORAGE"))
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, "No permissions to read the external storage.", NULL);
		exit(-1);
	}
	chdir("/sdcard/NFSIISE");
#endif

#if defined(WIN32)
	const char *homeDir = getenv("AppData");
#elif defined(__ANDROID__)
	const char *homeDir = SDL_AndroidGetInternalStoragePath();
#else
	const char *homeDir = getenv("HOME");
#endif
	if (homeDir && *homeDir)
	{
		static const char subdirsToCreate[5][10] = {
			"config",
			"save",
			"stats",
			"stats/prh",
			"tmptrk"
		};
		char *buffer = malloc(strlen(homeDir) + 100);
		uint32_t pos, i;

		/* Creating ~/.nfs2se directory and subdirectories */
		strcpy(buffer, homeDir);
#ifdef __APPLE__
		strcat(buffer, "/Library/Application Support/nfs2se/");
#else
		strcat(buffer, "/.nfs2se/");
#endif

		mkdir_wrap(buffer, 0755);
		pos = strlen(buffer);
		for (i = 0; i < 5; ++i)
		{
			strcpy(buffer + pos, subdirsToCreate[i]);
			mkdir_wrap(buffer, 0755);
		}

#ifdef __ANDROID__
		buffer[pos] = '\0';
		settingsDir = buffer;
#else
		/* Checking for nfs2se.conf and copying it at first time to home dir */
		strcpy(buffer + pos, "nfs2se.conf");
		FILE *fSrc = fopen("nfs2se.conf.template", "r");
		if (fSrc)
		{
			FILE *fDst = fopen(buffer, "r");
			if (!fDst && (fDst = fopen(buffer, "w")))
			{
				char *buffer2 = (char *)malloc(1024);
				uint32_t bread;
				do
				{
					bread = fread(buffer2, 1, 1024, fSrc);
					fwrite(buffer2, 1, bread, fDst);
				} while (bread == 1024);
				free(buffer2);
			}
			fclose(fDst);
			fclose(fSrc);
		}

		/* Open the config file */
		if ((f = fopen(buffer, "r")))
		{
			buffer[pos] = '\0';
			settingsDir = buffer;
		}
		else
		{
			free(buffer);
		}
#endif
	}

#ifndef WIN32
	event_mutex = SDL_CreateMutex();
	event_cond = SDL_CreateCond();

	signal(SIGILL, signal_handler);
	signal(SIGBUS, signal_handler);
	signal(SIGFPE, signal_handler);
	signal(SIGUSR1, signal_handler);
	signal(SIGSEGV, signal_handler);
	signal(SIGUSR2, signal_handler);
	signal(SIGPIPE, signal_handler);
	signal(SIGALRM, signal_handler);
#endif

	signal(SIGINT, signal_handler);
	signal(SIGABRT, signal_handler);
	signal(SIGTERM, signal_handler);
#ifdef __ANDROID__
	installCrashHandler();
#endif

	if (!f)
		f = fopen("nfs2se.conf", "r");
#ifdef __ANDROID__
	if (!f) /* First run: the template copied as it is into the game folder */
		f = fopen("nfs2se.conf.template", "r");
#endif
	if (!f)
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, title, "Cannot open configuration file \"nfs2se.conf\"\n", NULL);
	}
	else
	{
		BOOL canParseNextLine = true;
		char line[128];
		while (fgets(line, sizeof line, f))
		{
			uint32_t nPos = strlen(line) - 1;
			if (line[nPos] != '\n')
			{
				canParseNextLine = false;
				continue;
			}
			if (line[0] == '\0' || line[0] == ' ' || line[0] == '#')
				continue;
			if (!canParseNextLine)
			{
				canParseNextLine = true;
				continue;
			}
			line[nPos] = '\0';
			if (!strncasecmp("UseOnlyOneCPU=", line, 14))
				useOnlyOneCPU = !!atoi(line + 14);
			else if (!strncasecmp("StartInFullScreen=", line, 18))
				startInFullScreen = !!atoi(line + 18);
			else if (!strncasecmp("VSync=", line, 6))
				vSync = atoi(line + 6);
#ifdef OPENGL1X
			else if (!strncasecmp("MSAA=", line, 5))
			{
				msaa = atoi(line + 5);
				if (msaa > 16 || (msaa & (msaa - 1)))
					msaa = 0;
			}
#endif
			else if (!strncasecmp("FixedRenderingSize=", line, 19))
			{
				int val = atoi(line + 19);
				if (val == 1 || val == 2)
				{
#ifdef OPENGL1X
					fullScreenFlag = SDL_WINDOW_FULLSCREEN;
#else
					fixedFramebufferSize = true;
					if (val == 2)
						framebufferLinearFiltering = false;
#endif
				}
			}
			else if (!strncasecmp("WindowSize=", line, 11))
				sscanf(line + 11, "%dx%d", &initialWinWidth, &initialWinHeight);
			else if (!strncasecmp("KeepAspectRatio=", line, 16))
				sscanf(line + 16, "%d", &keepAspectRatio);
			else if (!strncasecmp("LinearTextureFiltering=", line, 23))
				sscanf(line + 23, "%d", &linearFiltering);
			else if (!strncasecmp("JoystickApplyDeadzone=", line, 22))
				joystickApplyDeadzone = !!atoi(line + 22);
			else if (!strncasecmp("JoystickDisableAxesInMenu=", line, 26))
				joystickDisableAxesInMenu = !!atoi(line + 26);
			else if (!strncasecmp("Joystick0Axes2=", line, 15))
				sscanf(line + 15, "%d,%d,%d,%d,%d,%d:%d,%d,%d,%d,%d,%d", joystickAxes[0]+0, joystickAxes[0]+1, joystickAxes[0]+2, joystickAxes[0]+3, joystickAxes[0]+4, joystickAxes[0]+5, joystickAxes[0]+6, joystickAxes[0]+7, joystickAxes[0]+8, joystickAxes[0]+9, joystickAxes[0]+10, joystickAxes[0]+11);
			else if (!strncasecmp("Joystick1Axes2=", line, 15))
				sscanf(line + 15, "%d,%d,%d,%d,%d,%d:%d,%d,%d,%d,%d,%d", joystickAxes[1]+0, joystickAxes[1]+1, joystickAxes[1]+2, joystickAxes[1]+3, joystickAxes[1]+4, joystickAxes[1]+5, joystickAxes[1]+6, joystickAxes[1]+7, joystickAxes[1]+8, joystickAxes[1]+9, joystickAxes[1]+10, joystickAxes[1]+11);
			else if (!strncasecmp("Joystick0EscButton=", line, 19))
				sscanf(line + 19, "%d", &joystickEscButton[0]);
			else if (!strncasecmp("Joystick1EscButton=", line, 19))
				sscanf(line + 19, "%d", &joystickEscButton[1]);
			else if (!strncasecmp("Joystick0ResetButton=", line, 21))
				sscanf(line + 21, "%d", &joystickResetButton[0]);
			else if (!strncasecmp("Joystick1ResetButton=", line, 21))
				sscanf(line + 21, "%d", &joystickResetButton[1]);
			else if (!strncasecmp("Joystick0DPadButtons=", line, 21))
				sscanf(line + 21, "%d,%d,%d,%d", &joystickDPadButtons[0][0], &joystickDPadButtons[0][1], &joystickDPadButtons[0][2], &joystickDPadButtons[0][3]);
			else if (!strncasecmp("Joystick1DPadButtons=", line, 21))
				sscanf(line + 21, "%d,%d,%d,%d", &joystickDPadButtons[1][0], &joystickDPadButtons[1][1], &joystickDPadButtons[1][2], &joystickDPadButtons[1][3]);
			else if (!strncasecmp("LinearSoundInterpolation=", line, 25))
				linearSoundInterpolation = !!atoi(line + 25);
			else if (!strncasecmp("Port1=", line, 6))
				PORT1 = atoi(line + 6);
			else if (!strncasecmp("Port2=", line, 6))
				PORT2 = atoi(line + 6);
			else if (!strncasecmp("Bcast=", line, 6))
			{
				uint32_t a, b, c, d;
				if (sscanf(line + 6, "%d.%d.%d.%d", &a, &b, &c, &d) && a <= 0xFF && b <= 0xFF && c <= 0xFF && d <= 0xFF)
					broadcast = d << 24 | c << 16 | b << 8 | a;
			}
#ifndef WIN32
			else if (!strncasecmp("LinuxCOM1=", line, 10))
				serialPort[0] = strdup(line + 10);
			else if (!strncasecmp("LinuxCOM2=", line, 10))
				serialPort[1] = strdup(line + 10);
			else if (!strncasecmp("LinuxCOM3=", line, 10))
				serialPort[2] = strdup(line + 10);
			else if (!strncasecmp("LinuxCOM4=", line, 10))
				serialPort[3] = strdup(line + 10);
#endif
#ifndef WIN32
			else if (!strncasecmp("JoystickDebug=", line, 14))
				setenv("NFS_JOY_DEBUG", line + 14, 1); /* Same as NFS_JOY_DEBUG=1, for Android */
#endif
#if defined(NFS_CPP) && !defined(OPENGL1X)
			else if (!strncasecmp("CockpitView=", line, 12))
			{
				extern int32_t nfsCockpitView;
				nfsCockpitView = atoi(line + 12);
			}
#endif
#ifdef __ANDROID__
			else if (!strncasecmp("AccelerometerAsJoystick=", line, 24))
				SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, line + 24);
			else if (touchControlsParseConf(line))
				continue;
#endif
		}
		fclose(f);
	}
#ifdef __ANDROID__
	touchControlsConfLoaded();
#endif

#ifndef OPENGL1X
# ifdef GLES2
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
# endif
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
	if (msaa)
	{
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, msaa == 1 ? 0 : 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, msaa);
	}
#endif
#ifndef WIN32
	uint32_t i;
	for (i = 0; i < 4; ++i)
	{
		if (!serialPort[i])
		{
			char tmp[11];
			sprintf(tmp, "/dev/ttyS%d", i);
			serialPort[i] = strdup(tmp);
		}
	}
#endif

	if (useOnlyOneCPU)
	{
#if defined WIN32
		SetThreadAffinityMask(GetCurrentThread(), 1);
#elif !defined(linux)
		#warning "TODO: thread affinity"
#else
		cpu_set_t set;
		CPU_ZERO(&set);
		CPU_SET(0, &set);
		if (sched_setaffinity(0, sizeof set, &set))
			perror("sched_setaffinity");
#endif
	}
}

#ifdef SWAP_WINDOW_AND_GL_THREAD
REALIGN STDCALL void WrapperStartInThread(SDL_ThreadFunction mainCodeInSeparateThread)
{
	initializeSDL2();
	SDL_DetachThread(SDL_CreateThread(mainCodeInSeparateThread, NULL, NULL));
}
#endif

extern WindowProc wndProc;

REALIGN STDCALL SDL_Window *WrapperCreateWindow(WindowProc windowProc)
{
#ifndef __ANDROID__
	static const uint32_t palette[8] = {0xFF000000, 0xFF000080, 0xFF0000FF, 0xFFC0C0C0, 0xFF00FFFF, 0xFFFFFFFF, 0x00000000, 0xFF008080};
	static const uint8_t compressed_icon[372] =
	{
		0x90, 0x00, 0x12, 0x22, 0x33, 0x83, 0x34, 0x86, 0x44, 0x45, 0x82, 0x55,
		0x51, 0x83, 0x00, 0x11, 0x83, 0x22, 0x24, 0x42, 0x01, 0x12, 0x82, 0x22,
		0x12, 0x44, 0x10, 0x82, 0x66, 0x60, 0x12, 0x83, 0x22, 0x24, 0x41, 0x01,
		0x84, 0x22, 0x44, 0x06, 0x82, 0x66, 0x60, 0x12, 0x83, 0x22, 0x24, 0x31,
		0x01, 0x84, 0x22, 0x43, 0x06, 0x82, 0x66, 0x60, 0x84, 0x22, 0x34, 0x20,
		0x02, 0x83, 0x22, 0x23, 0x42, 0x06, 0x82, 0x66, 0x60, 0x84, 0x22, 0x34,
		0x10, 0x02, 0x83, 0x22, 0x23, 0x41, 0x83, 0x66, 0x01, 0x84, 0x22, 0x44,
		0x10, 0x12, 0x83, 0x22, 0x24, 0x40, 0x83, 0x66, 0x01, 0x84, 0x22, 0x43,
		0x00, 0x12, 0x83, 0x22, 0x24, 0x20, 0x83, 0x66, 0x84, 0x00, 0x22, 0x42,
		0x88, 0x00, 0x66, 0x00, 0x73, 0x82, 0x55, 0x43, 0x70, 0x21, 0x00, 0x74,
		0x44, 0x45, 0x83, 0x55, 0x47, 0x60, 0x73, 0x84, 0x44, 0x53, 0x70, 0x00,
		0x74, 0x85, 0x44, 0x70, 0x07, 0x82, 0x44, 0x30, 0x00, 0x34, 0x44, 0x47,
		0x00, 0x34, 0x44, 0x84, 0x33, 0x06, 0x07, 0x44, 0x43, 0x82, 0x00, 0x07,
		0x82, 0x44, 0x07, 0x34, 0x44, 0x70, 0x83, 0x00, 0x66, 0x07, 0x34, 0x44,
		0x43, 0x37, 0x83, 0x00, 0x07, 0x82, 0x44, 0x84, 0x00, 0x06, 0x60, 0x73,
		0x34, 0x82, 0x44, 0x43, 0x70, 0x00, 0x07, 0x44, 0x45, 0x83, 0x55, 0x44,
		0x30, 0x66, 0x07, 0x77, 0x33, 0x82, 0x44, 0x43, 0x00, 0x03, 0x85, 0x44,
		0x43, 0x06, 0x84, 0x00, 0x07, 0x34, 0x44, 0x30, 0x73, 0x44, 0x43, 0x84,
		0x00, 0x66, 0x34, 0x44, 0x47, 0x82, 0x00, 0x03, 0x44, 0x30, 0x74, 0x44,
		0x40, 0x84, 0x00, 0x66, 0x74, 0x82, 0x44, 0x37, 0x77, 0x34, 0x44, 0x70,
		0x34, 0x85, 0x44, 0x43, 0x06, 0x07, 0x34, 0x84, 0x44, 0x43, 0x07, 0x34,
		0x85, 0x44, 0x30, 0x66, 0x60, 0x77, 0x34, 0x82, 0x44, 0x33, 0x70, 0x07,
		0x86, 0x33, 0x70, 0x82, 0x66, 0x85, 0x00, 0x01, 0x87, 0x00, 0x06, 0x82,
		0x66, 0x02, 0x84, 0x22, 0x42, 0x00, 0x84, 0x22, 0x24, 0x20, 0x83, 0x66,
		0x02, 0x84, 0x22, 0x42, 0x01, 0x84, 0x22, 0x24, 0x10, 0x82, 0x66, 0x60,
		0x12, 0x83, 0x22, 0x23, 0x41, 0x01, 0x84, 0x22, 0x34, 0x06, 0x82, 0x66,
		0x60, 0x84, 0x22, 0x23, 0x41, 0x02, 0x84, 0x22, 0x34, 0x06, 0x82, 0x66,
		0x60, 0x84, 0x22, 0x24, 0x30, 0x02, 0x84, 0x22, 0x43, 0x06, 0x82, 0x66,
		0x60, 0x84, 0x22, 0x24, 0x20, 0x02, 0x84, 0x22, 0x42, 0x06, 0x82, 0x66,
		0x01, 0x84, 0x22, 0x24, 0x10, 0x01, 0x84, 0x22, 0x41, 0x83, 0x00, 0x14,
		0x82, 0x54, 0x85, 0x44, 0x84, 0x43, 0x33, 0x82, 0x22, 0x20, 0x90, 0x00
	};

	uint32_t *icon, i, j;
#endif

	checkGameDirs();

	int windowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI | (startInFullScreen ? fullScreenFlag : 0);
	if (fullScreenFlag == SDL_WINDOW_FULLSCREEN_DESKTOP)
		windowFlags |= SDL_WINDOW_RESIZABLE;
	sdlWin = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, initialWinWidth, initialWinHeight, windowFlags);
	if (!sdlWin)
	{
		const char errorText[] = "Cannot create window: %s\nCheck the OpenGL drivers and the game settings!";
		const char *error = SDL_GetError();
		size_t bufferSize = strlen(error) + sizeof(errorText) - 2;
		char *buffer = (char *)malloc(bufferSize);
		snprintf(buffer, bufferSize, errorText, error);
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, buffer, NULL);
		free(buffer);
		exit(-1);
	}

	SDL_GetWindowSize(sdlWin, &winWidth, &winHeight);

#ifndef __ANDROID__
	icon = (uint32_t *)malloc(32 * 32 * 4);
	for (i = 0, j = 0; i < sizeof compressed_icon; ++i)
	{
		uint32_t c;
		if (compressed_icon[i] & 0x80)
			c = compressed_icon[i++] & 0x7F;
		else
			c = 1;
		while (c--)
		{
			icon[j++] = palette[compressed_icon[i] >> 4];
			icon[j++] = palette[compressed_icon[i] & 0x0F];
		}
	}
	SDL_Surface *icon_surface = SDL_CreateRGBSurfaceFrom(icon, 32, 32, 32, 128, 0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000);
	SDL_SetWindowIcon(sdlWin, icon_surface);
	SDL_FreeSurface(icon_surface);

	free(icon);
#endif

	wndProc = windowProc;

#ifdef NFS_GUEST_ARENA
	return (SDL_Window *)1; // The game only needs a non-NULL window handle (it must fit in 32 bits)
#else
	return sdlWin;
#endif
}

REALIGN int32_t SDL_NumJoysticks_wrap(void)
{
	return 2;
}

#ifdef NFS_CPP
int main(int argc, char *argv[])
{
	void nfs2seEntrypoint();
#ifdef NFS_GUEST_ARENA
	if (!nfs_guest_arena_ok())
	{
		fprintf(stderr, "Cannot map game memory below 4 GiB\n");
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "NFSIISE", "Cannot map game memory below 4 GiB.", NULL);
		return 1;
	}
#endif
	nfs2seEntrypoint();
	return 0;
}
#endif

/* Wrapper for functions called from Assembly code for stack realignment */

#include <stdarg.h>
#include <time.h>

REALIGN uint32_t SDL_GetTicks_wrap(void)
{
#ifdef __ANDROID__
	/* Doesn't advance while the app is in the background */
	uint32_t gameTicks(void);
	return gameTicks();
#else
	return SDL_GetTicks();
#endif
}
REALIGN void SDL_Delay_wrap(uint32_t ms)
{
	SDL_Delay(ms);
}

#ifdef NFS_GUEST_ARENA
/* The game passes "va_list" as a pointer to 32-bit arguments on its stack */
REALIGN int32_t vsprintf_wrap(char *s, const char *fmt, gptr_t arg)
{
	const uint8_t *args = (const uint8_t *)G2H(arg);
	char spec[32];
	char *out = s;
	while (*fmt)
	{
		if (*fmt != '%')
		{
			*out++ = *fmt++;
			continue;
		}
		if (fmt[1] == '%')
		{
			*out++ = '%';
			fmt += 2;
			continue;
		}

		// Copy one conversion specification
		size_t len = 1;
		BOOL isLong = false, isDouble = false, isString = false, isPtr = false;
		BOOL done = false;
		spec[0] = '%';
		++fmt;
		while (*fmt && !done && len < sizeof spec - 2)
		{
			const char c = *fmt++;
			switch (c)
			{
				case '*':
				{
					int32_t v;
					memcpy(&v, args, 4);
					args += 4;
					len += snprintf(spec + len, sizeof spec - len, "%d", v);
					continue;
				}
				case 'l':
					isLong = true;
					continue; // "long" is 32-bit in the game
				case 'h':
				case 'L':
				case 'q':
				case 'j':
				case 'z':
				case 't':
					if (c == 'L' || c == 'q')
						isLong = true;
					if (c == 'h')
						spec[len++] = c;
					continue;
				case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
					isDouble = true;
					done = true;
					break;
				case 's':
					isString = true;
					done = true;
					break;
				case 'p': case 'n':
					isPtr = true;
					done = true;
					break;
				case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'c':
					done = true;
					break;
			}
			spec[len++] = c;
		}
		spec[len] = '\0';

		if (isDouble)
		{
			double v;
			memcpy(&v, args, 8);
			args += 8;
			out += sprintf(out, spec, v);
		}
		else if (isString)
		{
			gptr_t v;
			memcpy(&v, args, 4);
			args += 4;
			out += sprintf(out, spec, (const char *)G2H(v));
		}
		else if (isPtr)
		{
			uint32_t v;
			memcpy(&v, args, 4);
			args += 4;
			spec[len - 1] = 'X';
			out += sprintf(out, spec, v);
		}
		else
		{
			int32_t v;
			memcpy(&v, args, 4);
			args += 4;
			(void)isLong;
			out += sprintf(out, spec, v);
		}
	}
	*out = '\0';
	return out - s;
}
#else
REALIGN int32_t vsprintf_wrap(char *s, const char *fmt, va_list arg)
{
	return vsprintf(s, fmt, arg);
}
#endif
#ifdef NFS_GUEST_ARENA
	/* FILE pointers are kept in small boxes in game memory, so the game can store them */
	#define GAME_FILE(f) (*(FILE **)(f))
#else
	#define GAME_FILE(f) ((FILE *)(f))
#endif
REALIGN int32_t fscanf_wrap(void *f, const char *fmt, ...)
{
	int ret;
	va_list arg;
	va_start(arg, fmt);
	ret = vfscanf(GAME_FILE(f), fmt, arg);
	va_end(arg);
	return ret;
}
REALIGN int32_t fclose_wrap(void *f)
{
	int ret = fclose(GAME_FILE(f));
#ifdef NFS_GUEST_ARENA
	gfree(f);
#endif
	return ret;
}
REALIGN void *calloc_wrap(size_t num, size_t size)
{
	return gcalloc((uint32_t)num, (uint32_t)size);
}
REALIGN void *malloc_wrap(size_t num)
{
	return gmalloc((uint32_t)num);
}
REALIGN void free_wrap(void *ptr)
{
	gfree(ptr);
}
REALIGN int32_t time_wrap(int32_t *timer)
{
	const int32_t t = (int32_t)time(NULL); // The game uses 32-bit "time_t"
	if (timer)
		*timer = t;
	return t;
}
