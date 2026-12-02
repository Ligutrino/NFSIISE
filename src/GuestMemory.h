// SPDX-License-Identifier: MIT

#ifndef GUESTMEMORY_H
#define GUESTMEMORY_H

/*
 * Memory shared with the game code.
 *
 * The game was written for a 32-bit CPU and keeps addresses in 32-bit registers and
 * 32-bit memory slots. On 64-bit hosts (e.g. arm64 Android) everything the game can
 * see must live below 4 GiB, so it is allocated from a "guest arena" mapped at a fixed
 * low address. Code addresses seen by the game are 32-bit function IDs.
 *
 * On 32-bit hosts all of this maps to the plain C library and raw pointers.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>

#if UINTPTR_MAX > 0xFFFFFFFFu
	#define NFS_GUEST_ARENA
#endif

#ifdef NFS_GUEST_ARENA
	typedef uint32_t gptr_t;

	uintptr_t nfs_guest_arena_reserve(uintptr_t preferredBase);
	int nfs_guest_arena_init(uintptr_t heapOffset);
	int nfs_guest_arena_ok(void);
	void *nfs_guest_malloc(size_t size);
	void *nfs_guest_calloc(size_t num, size_t size);
	void *nfs_guest_realloc(void *ptr, size_t size);
	void nfs_guest_free(void *ptr);
	int nfs_is_guest_ptr(const void *ptr);
	gptr_t nfs_h2g(const void *ptr);

	/* Function IDs (implemented in the generated game code) */
	uint32_t nfsHostFnId(void *fn);
	void nfsCallFn(void *game, uint32_t fnId);

	#define G2H(g) ((void *)(uintptr_t)(uint32_t)(g))
	#define H2G(p) nfs_h2g(p)

	#define gmalloc  nfs_guest_malloc
	#define gcalloc  nfs_guest_calloc
	#define grealloc nfs_guest_realloc
	#define gfree    nfs_guest_free

	#define GAME_FN_ID(fn) nfsHostFnId((void *)(fn))
	#define CALL_GAME_FN(game, fn) nfsCallFn((game), (uint32_t)(uintptr_t)(fn))
#else
	typedef void *gptr_t;

	#define G2H(g) ((void *)(g))
	#define H2G(p) ((void *)(p))

	#define gmalloc  malloc
	#define gcalloc  calloc
	#define grealloc realloc
	#define gfree    free

	#define GAME_FN_ID(fn) ((void *)(fn))
	#define CALL_GAME_FN(game, fn) ((void (*)(void *))(fn))(game)
#endif

#endif // GUESTMEMORY_H
