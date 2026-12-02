// SPDX-License-Identifier: MIT

#ifndef TOUCHCONTROLS_H
#define TOUCHCONTROLS_H

#include "Wrapper.h"

#include <SDL2/SDL_events.h>

#define TOUCH_JOYSTICK_NAME "NFSIISE Touch Controls"

/* Configuration (nfs2se.conf) */
BOOL touchControlsParseConf(const char *line);
void touchControlsConfLoaded(void);
BOOL touchControlsEnabled(void);

/* Main (event) thread */
BOOL touchControlsHandleFinger(const SDL_Event *event);
void touchControlsKeyDown(const SDL_Event *event);

/* GL (game) thread, GLES2 only */
void touchControlsRender(int32_t width, int32_t height);
void touchControlsGlDestroy(void);

/* Implemented in DInput.c */
BOOL dinputRealJoystickOpen(void);
BOOL dinputInRaceOrControlAssign(void);
void dinputSetRenderThread(void);
int32_t dinputGamePollState(void); /* 1 - polled by the render thread, 2 - by another game thread, 4 - control assign */

#endif // TOUCHCONTROLS_H
