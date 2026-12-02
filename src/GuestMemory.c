// SPDX-License-Identifier: MIT

#include "GuestMemory.h"

#ifdef NFS_GUEST_ARENA

#include <sys/mman.h>
#include <pthread.h>
#include <string.h>
#include <stdio.h>

#ifndef MAP_FIXED_NOREPLACE
	#define MAP_FIXED_NOREPLACE 0x100000
#endif
#ifndef MAP_NORESERVE
	#define MAP_NORESERVE 0
#endif

/*
 * A small boundary-tag allocator working inside the guest arena.
 *
 * Chunk layout: [prevSize][size | IN_USE][payload...]
 * Free chunks keep "next" and "prev" free-list links in their payload.
 */

#define ALIGNMENT 16u
#define HEADER_SIZE 16u
#define MIN_CHUNK 32u
#define IN_USE ((size_t)1)

typedef struct Chunk
{
	size_t prevSize;
	size_t size;
	struct Chunk *next; // only valid for free chunks
	struct Chunk *prev; // only valid for free chunks
} Chunk;

static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *g_arenaBegin, *g_arenaEnd;
static uint8_t *g_heapBegin, *g_top;
static Chunk *g_freeList;
static size_t g_topPrevSize; // Size of the chunk just below "g_top" (0 if none)

static inline size_t chunkSize(const Chunk *c)
{
	return c->size & ~IN_USE;
}
static inline Chunk *nextChunk(Chunk *c)
{
	return (Chunk *)((uint8_t *)c + chunkSize(c));
}
static inline Chunk *prevChunk(Chunk *c)
{
	return (Chunk *)((uint8_t *)c - c->prevSize);
}
static inline void *chunkToMem(Chunk *c)
{
	return (uint8_t *)c + HEADER_SIZE;
}
static inline Chunk *memToChunk(void *mem)
{
	return (Chunk *)((uint8_t *)mem - HEADER_SIZE);
}

static void freeListRemove(Chunk *c)
{
	if (c->prev)
		c->prev->next = c->next;
	else
		g_freeList = c->next;
	if (c->next)
		c->next->prev = c->prev;
}
static void freeListPush(Chunk *c)
{
	c->prev = NULL;
	c->next = g_freeList;
	if (g_freeList)
		g_freeList->prev = c;
	g_freeList = c;
}

static void setSize(Chunk *c, size_t size, size_t inUse)
{
	c->size = size | inUse;
	Chunk *n = (Chunk *)((uint8_t *)c + size);
	if ((uint8_t *)n < g_top)
		n->prevSize = size;
	else
		g_topPrevSize = size;
}

int nfs_guest_arena_init(uintptr_t base, uintptr_t size, uintptr_t heapOffset)
{
	void *addr = mmap((void *)base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
	if (addr == MAP_FAILED || (uintptr_t)addr != base)
	{
		fprintf(stderr, "Cannot map game memory at 0x%08lX (size 0x%08lX)\n", (unsigned long)base, (unsigned long)size);
		if (addr != MAP_FAILED)
			munmap(addr, size);
		return 0;
	}
	g_arenaBegin = (uint8_t *)base;
	g_arenaEnd = (uint8_t *)base + size;
	g_heapBegin = g_top = (uint8_t *)((base + heapOffset + ALIGNMENT - 1) & ~(uintptr_t)(ALIGNMENT - 1));
	g_freeList = NULL;
	g_topPrevSize = 0;
	return 1;
}

static void *guestMallocLocked(size_t size)
{
	size_t need = ((size + ALIGNMENT - 1) & ~(size_t)(ALIGNMENT - 1)) + HEADER_SIZE;
	if (need < MIN_CHUNK)
		need = MIN_CHUNK;
	if (need < size)
		return NULL;

	Chunk *c;
	for (c = g_freeList; c; c = c->next)
	{
		size_t cSize = chunkSize(c);
		if (cSize < need)
			continue;
		freeListRemove(c);
		if (cSize - need >= 2 * MIN_CHUNK)
		{
			setSize(c, need, IN_USE);
			Chunk *rest = nextChunk(c);
			rest->prevSize = need;
			setSize(rest, cSize - need, 0);
			freeListPush(rest);
		}
		else
		{
			setSize(c, cSize, IN_USE);
		}
		return chunkToMem(c);
	}

	if ((size_t)(g_arenaEnd - g_top) < need)
		return NULL;

	c = (Chunk *)g_top;
	c->prevSize = g_topPrevSize;
	g_top += need;
	c->size = need | IN_USE;
	g_topPrevSize = need;
	return chunkToMem(c);
}

static void guestFreeLocked(void *ptr)
{
	Chunk *c = memToChunk(ptr);
	size_t size = chunkSize(c);

	Chunk *n = nextChunk(c);
	if ((uint8_t *)n < g_top && !(n->size & IN_USE))
	{
		freeListRemove(n);
		size += chunkSize(n);
	}
	if ((uint8_t *)c > g_heapBegin)
	{
		Chunk *p = prevChunk(c);
		if (!(p->size & IN_USE))
		{
			freeListRemove(p);
			size += chunkSize(p);
			c = p;
		}
	}

	if ((uint8_t *)c + size == g_top)
	{
		g_top = (uint8_t *)c; // Give the memory back to the top
		g_topPrevSize = (uint8_t *)c > g_heapBegin ? c->prevSize : 0;
		return;
	}

	setSize(c, size, 0);
	freeListPush(c);
}

void *nfs_guest_malloc(size_t size)
{
	pthread_mutex_lock(&g_mutex);
	void *ptr = guestMallocLocked(size);
	pthread_mutex_unlock(&g_mutex);
	if (!ptr && size)
		fprintf(stderr, "Out of game memory (requested %lu bytes)\n", (unsigned long)size);
	return ptr;
}
void *nfs_guest_calloc(size_t num, size_t size)
{
	if (size && num > (size_t)-1 / size)
		return NULL;
	void *ptr = nfs_guest_malloc(num * size);
	if (ptr)
		memset(ptr, 0, num * size);
	return ptr;
}
void nfs_guest_free(void *ptr)
{
	if (!ptr)
		return;
	if (!nfs_is_guest_ptr(ptr))
	{
		fprintf(stderr, "nfs_guest_free: pointer %p is not in the game memory\n", ptr);
		abort();
	}
	pthread_mutex_lock(&g_mutex);
	guestFreeLocked(ptr);
	pthread_mutex_unlock(&g_mutex);
}
void *nfs_guest_realloc(void *ptr, size_t size)
{
	if (!ptr)
		return nfs_guest_malloc(size);
	if (!size)
	{
		nfs_guest_free(ptr);
		return NULL;
	}
	size_t oldSize = chunkSize(memToChunk(ptr)) - HEADER_SIZE;
	if (oldSize >= size)
		return ptr;
	void *newPtr = nfs_guest_malloc(size);
	if (newPtr)
	{
		memcpy(newPtr, ptr, oldSize);
		nfs_guest_free(ptr);
	}
	return newPtr;
}

int nfs_is_guest_ptr(const void *ptr)
{
	return (const uint8_t *)ptr >= g_arenaBegin && (const uint8_t *)ptr < g_arenaEnd;
}

gptr_t nfs_h2g(const void *ptr)
{
	if (ptr && !nfs_is_guest_ptr(ptr))
	{
		fprintf(stderr, "Host pointer %p is not visible to the game\n", ptr);
		abort();
	}
	return (gptr_t)(uintptr_t)ptr;
}

#endif // NFS_GUEST_ARENA
