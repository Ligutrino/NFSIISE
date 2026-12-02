// SPDX-License-Identifier: MIT

/*
 * Cockpit view for the OpenGL2/GLES2 renderer (included from "OpenGL2.c").
 *
 * The original 3D-accelerated game has a cockpit camera (view 0), but it always skips it
 * and it never draws the dashboard (only the software-rendered version did). The game code
 * (NFS_CPP) enables view 0 when "CockpitView=1" and loads "dashhud/pc/dshNN.qfs" of the
 * player's car. Here the dashboard and the steering wheel are drawn over the 3D scene.
 */

#ifndef G2H
	#define G2H(g) ((void *)(uintptr_t)(uint32_t)(g)) /* 32-bit build: game addresses are host addresses */
#endif

#include <math.h>

extern int32_t nfsCockpitView;
extern uint32_t nfsDashData;
extern int32_t nfsDashCar;
extern int32_t nfsCockpitActive; // cockpit camera in use (e.g. not in pause)
extern uint8_t *nfsCameraView;
extern uint32_t *nfsLookBack;
extern int32_t *nfsHudRpm, *nfsHudSpeed, *nfsHudSteering;

typedef struct
{
	GLuint id;
	int32_t x, y, w, h;
} CockpitSprite;

typedef struct
{
	float cx, cy;          // needle center
	int32_t count;         // number of calibration points
	float angle[16], len[16];
} CockpitGauge;

enum
{
	WheelCenter = 10,
	WheelFrames = 11,
};

/* Same order as in the software-rendered version: right (clockwise) 4..38, left 4..38, center */
static const char g_cockpitWheelNames[WheelFrames][5] = {
	"04cw", "12cw", "18cw", "27cw", "38cw",
	"04cc", "12cc", "18cc", "27cc", "38cc",
	"00cc",
};

static CockpitSprite g_cockpitDash, g_cockpitWheel[WheelFrames], g_cockpitCap[2], g_cockpitMirror, g_cockpitGlass;
static CockpitGauge g_cockpitTach, g_cockpitSpeedo;
static GLuint g_cockpitNeedleTex;
/* Mirror glass: horizontal extent of the glass in each row of the "mirr" shape (relative to the
 * glass bounding box) and the scene behind the bounding box saved before the mirror is drawn */
static int16_t g_cockpitGlassRows[256][2];
static GLuint g_cockpitBehindMirrorTex;
static BOOL g_cockpitBehindMirrorValid;
static uint32_t g_cockpitDashData;

static const uint8_t *cockpitFindShape(const uint8_t *shpi, const char name[4])
{
	const uint32_t count = *(const uint32_t *)(shpi + 8);
	uint32_t i;
	for (i = 0; i < count; ++i)
	{
		const uint8_t *entry = shpi + 16 + i * 8;
		if (memcmp(entry, name, 4) == 0)
			return shpi + *(const uint32_t *)(entry + 4);
	}
	return NULL;
}

static GLuint cockpitCreateTexture(int32_t w, int32_t h, const uint32_t *rgba)
{
	GLuint id = 0;
	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D, id);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	glBindTexture(GL_TEXTURE_2D, 0);
	return id;
}

static void cockpitLoadSpriteEx(CockpitSprite *sprite, const uint8_t *shpi, const char name[4], const uint8_t *palette, int32_t transparentIndex)
{
	const uint8_t *shape = cockpitFindShape(shpi, name);
	uint32_t *rgba;
	int32_t i, n;

	memset(sprite, 0, sizeof *sprite);

	if (!shape || shape[0] != 0x7B) // 8-bit palettized image
	{
		fprintf(stderr, "Cockpit: shape \"%.4s\" not found\n", name);
		return;
	}

	sprite->w = *(const uint16_t *)(shape + 4);
	sprite->h = *(const uint16_t *)(shape + 6);
	sprite->x = *(const uint16_t *)(shape + 12) & 0x3FF;
	sprite->y = *(const uint16_t *)(shape + 14) & 0x3FF;

	n = sprite->w * sprite->h;
	rgba = (uint32_t *)malloc(n * sizeof(uint32_t));
	if (!rgba)
		return;
	for (i = 0; i < n; ++i)
	{
		const uint8_t *bgra = palette + shape[16 + i] * 4;
		rgba[i] = bgra[2] | (bgra[1] << 8) | (bgra[0] << 16) | ((uint32_t)bgra[3] << 24);
		if (shape[16 + i] == transparentIndex)
			rgba[i] = 0;
	}
	sprite->id = cockpitCreateTexture(sprite->w, sprite->h, rgba);
	free(rgba);
}

static void cockpitLoadSprite(CockpitSprite *sprite, const uint8_t *shpi, const char name[4], const uint8_t *palette)
{
	cockpitLoadSpriteEx(sprite, shpi, name, palette, -1);
}

/* Rear-view mirror frame of the dashboard. The glass is the most used color of the "mirr"
 * shape: it becomes transparent and the game mirror is drawn into its bounding box. */
static void cockpitLoadMirror(const uint8_t *shpi, const uint8_t *palette)
{
	const uint8_t *shape = cockpitFindShape(shpi, "mirr");
	uint32_t histogram[256] = {0};
	int32_t w, h, x, y, glass = 0, minX, minY, maxX, maxY;

	memset(&g_cockpitGlass, 0, sizeof g_cockpitGlass);
	memset(&g_cockpitMirror, 0, sizeof g_cockpitMirror);

	if (!shape || shape[0] != 0x7B)
		return;

	w = *(const uint16_t *)(shape + 4);
	h = *(const uint16_t *)(shape + 6);
	if (w < 16 || h < 16) // e.g. digital dashboard without mirror
		return;

	for (x = 0; x < w * h; ++x)
		++histogram[shape[16 + x]];
	for (x = 1; x < 256; ++x)
		if (histogram[x] > histogram[glass])
			glass = x;

	minX = w; minY = h; maxX = -1; maxY = -1;
	for (y = 0; y < h; ++y)
	{
		for (x = 0; x < w; ++x)
		{
			if (shape[16 + y * w + x] != glass)
				continue;
			if (x < minX) minX = x;
			if (x > maxX) maxX = x;
			if (y < minY) minY = y;
			if (y > maxY) maxY = y;
		}
	}

	cockpitLoadSpriteEx(&g_cockpitMirror, shpi, "mirr", palette, glass);
	if (g_cockpitMirror.id == 0 || maxX < minX)
		return;

	g_cockpitGlass.x = g_cockpitMirror.x + minX;
	g_cockpitGlass.y = g_cockpitMirror.y + minY;
	g_cockpitGlass.w = maxX - minX + 1;
	g_cockpitGlass.h = SDL_min(maxY - minY + 1, 256);

	for (y = 0; y < g_cockpitGlass.h; ++y)
	{
		int16_t *row = g_cockpitGlassRows[y];
		row[0] = g_cockpitGlass.w; // no glass in this row
		row[1] = -1;
		for (x = 0; x < g_cockpitGlass.w; ++x)
		{
			if (shape[16 + (minY + y) * w + minX + x] != glass)
				continue;
			if (x < row[0]) row[0] = x;
			if (x > row[1]) row[1] = x;
		}
	}
}

/* Gauge calibration points are stored in the data block attached to the "dash" shape:
 * point 0 is the tachometer center, points 1..11 its needle tips at 0, 1000, ..., 10000 RPM,
 * point 12 is the speedometer center, points 13..28 its needle tips (16 steps). */
static void cockpitLoadGauge(CockpitGauge *gauge, const int32_t *points, int32_t first, int32_t count)
{
	int32_t i;
	gauge->cx = points[first * 2 + 0];
	gauge->cy = points[first * 2 + 1];
	gauge->count = count;
	for (i = 0; i < count; ++i)
	{
		const float dx = points[(first + 1 + i) * 2 + 0] - gauge->cx;
		const float dy = points[(first + 1 + i) * 2 + 1] - gauge->cy;
		gauge->angle[i] = atan2f(dy, dx);
		gauge->len[i] = sqrtf(dx * dx + dy * dy);
	}
}

static void cockpitLoadGauges(const uint8_t *shpi)
{
	const uint8_t *shape = cockpitFindShape(shpi, "dash");
	uint32_t next;

	memset(&g_cockpitTach, 0, sizeof g_cockpitTach);
	memset(&g_cockpitSpeedo, 0, sizeof g_cockpitSpeedo);

	if (!shape)
		return;

	next = shape[1] | (shape[2] << 8) | (shape[3] << 16);
	while (next != 0)
	{
		shape += next;
		if (shape[0] == 0x7C)
		{
			const uint32_t count = *(const uint32_t *)(shape + 4);
			if (count >= 29)
			{
				const int32_t *points = (const int32_t *)(shape + 8);
				cockpitLoadGauge(&g_cockpitTach, points, 0, 11);
				cockpitLoadGauge(&g_cockpitSpeedo, points, 12, 16);
			}
			return;
		}
		next = shape[1] | (shape[2] << 8) | (shape[3] << 16);
	}
}

static void cockpitFreeSprite(CockpitSprite *sprite)
{
	if (sprite->id != 0)
		glDeleteTextures(1, &sprite->id);
	memset(sprite, 0, sizeof *sprite);
}

static void cockpitFreeAll()
{
	int32_t i;
	cockpitFreeSprite(&g_cockpitDash);
	for (i = 0; i < WheelFrames; ++i)
		cockpitFreeSprite(&g_cockpitWheel[i]);
	cockpitFreeSprite(&g_cockpitCap[0]);
	cockpitFreeSprite(&g_cockpitCap[1]);
	cockpitFreeSprite(&g_cockpitMirror);
	memset(&g_cockpitGlass, 0, sizeof g_cockpitGlass);
	memset(&g_cockpitTach, 0, sizeof g_cockpitTach);
	memset(&g_cockpitSpeedo, 0, sizeof g_cockpitSpeedo);
}

/* Called when the GL context is destroyed: textures are gone */
static void cockpitForgetTextures()
{
	memset(&g_cockpitDash, 0, sizeof g_cockpitDash);
	memset(g_cockpitWheel, 0, sizeof g_cockpitWheel);
	memset(g_cockpitCap, 0, sizeof g_cockpitCap);
	memset(&g_cockpitMirror, 0, sizeof g_cockpitMirror);
	memset(&g_cockpitGlass, 0, sizeof g_cockpitGlass);
	g_cockpitNeedleTex = 0;
	g_cockpitBehindMirrorTex = 0;
	g_cockpitBehindMirrorValid = false;
	g_cockpitDashData = 0;
}

static void cockpitUpdateTextures()
{
	const uint8_t *shpi, *palette;
	int32_t i;

	if (g_cockpitNeedleTex == 0)
	{
		const uint32_t needleColor = 0xFF1428F0; // ABGR: orange-red
		g_cockpitNeedleTex = cockpitCreateTexture(1, 1, &needleColor);
	}

	if (g_cockpitDashData == nfsDashData)
		return;

	cockpitFreeAll();
	g_cockpitDashData = nfsDashData;

	if (nfsDashData == 0)
		return;

	shpi = (const uint8_t *)G2H(nfsDashData);
	if (memcmp(shpi, "SHPI", 4) != 0)
	{
		fprintf(stderr, "Cockpit: dashboard data is not a SHPI file\n");
		return;
	}

	palette = cockpitFindShape(shpi, "!pal");
	if (!palette || palette[0] != 0x2A) // 256 x BGRA
	{
		fprintf(stderr, "Cockpit: dashboard palette not found\n");
		return;
	}
	palette += 16;

	cockpitLoadSprite(&g_cockpitDash, shpi, "dash", palette);
	for (i = 0; i < WheelFrames; ++i)
		cockpitLoadSprite(&g_cockpitWheel[i], shpi, g_cockpitWheelNames[i], palette);
	cockpitLoadSprite(&g_cockpitCap[0], shpi, "bit1", palette);
	cockpitLoadSprite(&g_cockpitCap[1], shpi, "bit2", palette);
	cockpitLoadMirror(shpi, palette);
	cockpitLoadGauges(shpi);

	fprintf(stderr, "Cockpit: dashboard %d loaded\n", nfsDashCar);
}

/* Steering wheel frame for the steering angle, as in the software-rendered version */
static int32_t cockpitWheelFrame(int32_t steering)
{
	int32_t base = 0;
	if (steering < 0)
	{
		steering = -steering;
		base = 5;
	}
	if (steering < 3)
		return WheelCenter;
	if (steering < 10)
		return base + 0;
	if (steering < 40)
		return base + 1;
	if (steering < 60)
		return base + 2;
	if (steering < 90)
		return base + 3;
	return base + 4;
}

static void cockpitDrawQuad(GLuint texture, const float vertices[4][2], const float texCoords[4][2])
{
	glVertexAttribPointer(g_aPositionLocDisp, 2, GL_FLOAT, GL_FALSE, 0, vertices);
	glVertexAttribPointer(g_aTexCoordLocDisp, 2, GL_FLOAT, GL_FALSE, 0, texCoords);
	glBindTexture(GL_TEXTURE_2D, texture);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* "value" is in calibration steps (e.g. 2.5 = halfway between the 3rd and the 4th point) */
static void cockpitDrawNeedle(const CockpitGauge *gauge, float value)
{
	static const float texCoords[4][2] = {{0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}};
	const float halfWidth = 1.2f;
	float vertices[4][2];
	float angle, len, dx, dy, nx, ny;
	int32_t i;

	if (gauge->count < 2)
		return;

	if (value < 0.0f)
		value = 0.0f;
	if (value >= gauge->count - 1)
	{
		angle = gauge->angle[gauge->count - 1];
		len = gauge->len[gauge->count - 1];
	}
	else
	{
		float a0, a1;
		const float frac = value - (int32_t)value;
		i = (int32_t)value;
		a0 = gauge->angle[i];
		a1 = gauge->angle[i + 1];
		// Shortest direction
		if (a1 - a0 > (float)M_PI)
			a1 -= 2.0f * (float)M_PI;
		else if (a0 - a1 > (float)M_PI)
			a1 += 2.0f * (float)M_PI;
		angle = a0 + (a1 - a0) * frac;
		len = gauge->len[i] + (gauge->len[i + 1] - gauge->len[i]) * frac;
	}

	dx = cosf(angle);
	dy = sinf(angle);
	nx = -dy * halfWidth;
	ny = dx * halfWidth;

	#define TO_NDC_X(x) ((x) / 320.0f - 1.0f)
	#define TO_NDC_Y(y) (1.0f - (y) / 240.0f)
	vertices[0][0] = TO_NDC_X(gauge->cx + nx);           vertices[0][1] = TO_NDC_Y(gauge->cy + ny);
	vertices[1][0] = TO_NDC_X(gauge->cx - nx);           vertices[1][1] = TO_NDC_Y(gauge->cy - ny);
	vertices[2][0] = TO_NDC_X(gauge->cx + dx * len + nx); vertices[2][1] = TO_NDC_Y(gauge->cy + dy * len + ny);
	vertices[3][0] = TO_NDC_X(gauge->cx + dx * len - nx); vertices[3][1] = TO_NDC_Y(gauge->cy + dy * len - ny);
	#undef TO_NDC_X
	#undef TO_NDC_Y

	cockpitDrawQuad(g_cockpitNeedleTex, vertices, texCoords);
}

static void cockpitDrawSprite(const CockpitSprite *sprite)
{
	static const float texCoords[4][2] = {
		{0.0f, 0.0f},
		{0.0f, 1.0f},
		{1.0f, 0.0f},
		{1.0f, 1.0f},
	};
	float vertices[4][2];
	const float x0 = sprite->x / 320.0f - 1.0f;
	const float x1 = (sprite->x + sprite->w) / 320.0f - 1.0f;
	const float y0 = 1.0f - sprite->y / 240.0f;
	const float y1 = 1.0f - (sprite->y + sprite->h) / 240.0f;

	if (sprite->id == 0)
		return;

	vertices[0][0] = x0; vertices[0][1] = y0;
	vertices[1][0] = x0; vertices[1][1] = y1;
	vertices[2][0] = x1; vertices[2][1] = y0;
	vertices[3][0] = x1; vertices[3][1] = y1;

	cockpitDrawQuad(sprite->id, vertices, texCoords);
}

/* Puts back the scene where the mirror was drawn outside of the glass */
static void cockpitRestoreBehindMirror()
{
	const CockpitSprite *g = &g_cockpitGlass;
	int32_t y;

	if (!g_cockpitBehindMirrorValid || g->w <= 0)
		return;
	g_cockpitBehindMirrorValid = false;

	for (y = 0; y < g->h; ++y)
	{
		const int16_t *row = g_cockpitGlassRows[y];
		const float t0 = 1.0f - (float)y / g->h, t1 = 1.0f - (float)(y + 1) / g->h; // copied bottom-up
		const float y0 = 1.0f - (g->y + y) / 240.0f, y1 = 1.0f - (g->y + y + 1) / 240.0f;
		int32_t spans[2][2], i;

		spans[0][0] = 0;
		spans[0][1] = row[0]; // left of the glass (whole row if no glass)
		spans[1][0] = row[1] + 1;
		spans[1][1] = g->w; // right of the glass

		for (i = 0; i < 2; ++i)
		{
			float vertices[4][2], texCoords[4][2];
			const float s0 = (float)spans[i][0] / g->w, s1 = (float)spans[i][1] / g->w;
			const float x0 = (g->x + spans[i][0]) / 320.0f - 1.0f, x1 = (g->x + spans[i][1]) / 320.0f - 1.0f;

			if (spans[i][1] <= spans[i][0])
				continue;

			vertices[0][0] = x0; vertices[0][1] = y0; texCoords[0][0] = s0; texCoords[0][1] = t0;
			vertices[1][0] = x0; vertices[1][1] = y1; texCoords[1][0] = s0; texCoords[1][1] = t1;
			vertices[2][0] = x1; vertices[2][1] = y0; texCoords[2][0] = s1; texCoords[2][1] = t0;
			vertices[3][0] = x1; vertices[3][1] = y1; texCoords[3][0] = s1; texCoords[3][1] = t1;
			cockpitDrawQuad(g_cockpitBehindMirrorTex, vertices, texCoords);
		}
	}
}

static BOOL cockpitIsVisible()
{
	return nfsCockpitView && nfsCockpitActive && g_cockpitDash.id != 0 && *nfsCameraView == 0 && nfsLookBack[0] == 0;
}

/* The game draws the rear-view mirror in a fixed place (HUD mirror). In the cockpit view it is
 * moved into the glass of the dashboard mirror frame, keeping the aspect ratio (sides are cut). */
static BOOL cockpitRemapClipWindow(uint32_t minX, uint32_t minY, uint32_t maxX, uint32_t maxY, float ratio)
{
	static const int32_t hudMirrorMinX = 486, hudMirrorMinY = 40, hudMirrorMaxX = 636, hudMirrorMaxY = 110;
	float srcW, srcH, srcX0, srcY0;
	int32_t dstX0, dstY0, dstX1, dstY1;

	if (minX != hudMirrorMinX || minY != hudMirrorMinY || maxX != hudMirrorMaxX || maxY != hudMirrorMaxY)
		return false;
	if (g_cockpitGlass.w <= 0 || !cockpitIsVisible())
		return false;

	srcW = hudMirrorMaxX - hudMirrorMinX;
	srcH = hudMirrorMaxY - hudMirrorMinY;
	if (srcW / srcH > (float)g_cockpitGlass.w / g_cockpitGlass.h)
		srcW = srcH * g_cockpitGlass.w / g_cockpitGlass.h;
	else
		srcH = srcW * g_cockpitGlass.h / g_cockpitGlass.w;
	srcX0 = (hudMirrorMinX + hudMirrorMaxX - srcW) / 2.0f;
	srcY0 = (hudMirrorMinY + hudMirrorMaxY - srcH) / 2.0f;

	dstX0 = g_cockpitGlass.x * ratio;
	dstY0 = g_cockpitGlass.y * ratio;
	dstX1 = (g_cockpitGlass.x + g_cockpitGlass.w) * ratio + 0.5f;
	dstY1 = (g_cockpitGlass.y + g_cockpitGlass.h) * ratio + 0.5f;

	/* Save the scene behind the glass bounding box: the mirror is drawn into the whole box,
	 * but the glass doesn't have to be rectangular */
	{
		GLint boundTexture = 0;
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundTexture);
		if (g_cockpitBehindMirrorTex == 0)
		{
			glGenTextures(1, &g_cockpitBehindMirrorTex);
			glBindTexture(GL_TEXTURE_2D, g_cockpitBehindMirrorTex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		}
		else
		{
			glBindTexture(GL_TEXTURE_2D, g_cockpitBehindMirrorTex);
		}
		glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, dstX0, g_framebufferHeight - dstY1, dstX1 - dstX0, dstY1 - dstY0, 0);
		glBindTexture(GL_TEXTURE_2D, boundTexture);
		g_cockpitBehindMirrorValid = true;
	}

	glViewport(dstX0, g_framebufferHeight - dstY1, dstX1 - dstX0, dstY1 - dstY0);
	glScissor (dstX0, g_framebufferHeight - dstY1, dstX1 - dstX0, dstY1 - dstY0);

	matrixLoadIdentity();
	matrixOrtho(srcX0 * ratio, (srcX0 + srcW) * ratio, (srcY0 + srcH) * ratio, srcY0 * ratio, Near, Far);
	matrixScale2(ratio, ratio);
	glUniformMatrix4fv(g_uMatrixLoc, 1, GL_FALSE, g_matrix);
	return true;
}

/* Draws the dashboard into the game framebuffer, called from "grBufferSwap()" */
static void cockpitDraw()
{
	GLint viewportSize[4], scissorBox[4];

	if (!nfsCockpitView)
		return;

	cockpitUpdateTextures();

	if (!cockpitIsVisible())
		return;

	glGetIntegerv(GL_VIEWPORT, viewportSize);
	glGetIntegerv(GL_SCISSOR_BOX, scissorBox);

	glViewport(0, 0, g_framebufferHeight * 4 / 3, g_framebufferHeight);
	glScissor(0, 0, g_framebufferHeight * 4 / 3, g_framebufferHeight);

	glDisable(GL_DEPTH_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	glDisableVertexAttribArray(g_aPositionLoc);
	glDisableVertexAttribArray(g_aTexCoordLoc);
	glDisableVertexAttribArray(g_aColorLoc);
	glDisableVertexAttribArray(g_aFogLoc);

	glUseProgram(g_shaderProgramDisp);
	glUniform1f(g_uGammaLocDisp, 1.0f); // gamma is applied when the framebuffer is displayed

	glEnableVertexAttribArray(g_aPositionLocDisp);
	glEnableVertexAttribArray(g_aTexCoordLocDisp);

	cockpitRestoreBehindMirror();
	cockpitDrawSprite(&g_cockpitDash);
	cockpitDrawSprite(&g_cockpitMirror);
	{
		/* Values computed by the game for the HUD (same as the software-rendered dashboard) */
		const int32_t rpm = *nfsHudRpm;
		const int32_t steering = *nfsHudSteering;
		int32_t speed = *nfsHudSpeed; // m/s, 16.16 fixed point
		if (speed < 0)
			speed = -speed;
		cockpitDrawNeedle(&g_cockpitTach, rpm * 65.0f / 65536.0f);
		cockpitDrawNeedle(&g_cockpitSpeedo, (speed / 65536.0f) * (0x1EB8 / 65536.0f));
		cockpitDrawSprite(&g_cockpitCap[0]);
		cockpitDrawSprite(&g_cockpitCap[1]);
		cockpitDrawSprite(&g_cockpitWheel[cockpitWheelFrame(steering)]);
	}

	glBindTexture(GL_TEXTURE_2D, 0);

	glUniform1f(g_uGammaLocDisp, g_gammaValue);
	glBlendFunc(GL_SRC_ALPHA, g_blendFuncDFactor);

	useGameProgram(true);

	glViewport(viewportSize[0], viewportSize[1], viewportSize[2], viewportSize[3]);
	glScissor(scissorBox[0], scissorBox[1], scissorBox[2], scissorBox[3]);
}
