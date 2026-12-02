// SPDX-License-Identifier: MIT

#ifndef KERNEL32_H
#define KERNEL32_H

#include "Wrapper.h"

#ifdef WIN32
	#include <windows.h>
#else
	#include <SDL2/SDL_thread.h>
	#include <SDL2/SDL_mutex.h>

	#include <dirent.h>

	typedef uint32_t (STDCALL *THREAD_START_ROUTINE)(void *);

	enum {GENERIC_WRITE = 0x40000000, GENERIC_READ = 0x80000000};

	typedef struct
	{
		uint32_t length;
		uint32_t memoryLoad;
		uint32_t totalPhys;
		uint32_t availPhys;
		uint32_t totalPageFile;
		uint32_t availPageFile;
		uint32_t totalVirtual;
		uint32_t availVirtual;
	} MEMORYSTATUS;

	typedef struct
	{
		union
		{
			uint32_t oemId;
			struct
			{
				uint16_t processorArchitecture;
				uint16_t reserved;
			};
		};
		uint32_t pageSize;
		gptr_t minimumApplicationAddress;
		gptr_t maximumApplicationAddress;
		uint32_t activeProcessorMask;
		uint32_t numberOfProcessors;
		uint32_t processorType;
		uint32_t allocationGranularity;
		uint16_t processorLevel;
		uint16_t processorRevision;
	} SYSTEM_INFO;

#ifdef NFS_GUEST_ARENA
	typedef struct __attribute__((packed))
	{
		SDL_mutex *mutex; // 64-bit pointer, the structure has 24 bytes like in Win32
		uint32_t reserved[4];
	} CRITICAL_SECTION;
#else
	typedef struct
	{
		void *reserved1, *reserved2, *reserved3;
		SDL_mutex *mutex;
		void *reserved4, *reserved5;
	} CRITICAL_SECTION;
#endif

	typedef struct
	{
		uint32_t Internal;
		uint32_t InternalHigh;
		union
		{
			struct
			{
				uint32_t Offset;
				uint32_t OffsetHigh;
			};
			gptr_t Pointer;
		};
		gptr_t hEvent;
	} OVERLAPPED;

	typedef struct
	{
		uint32_t ReadIntervalTimeout;
		uint32_t ReadTotalTimeoutMultiplier;
		uint32_t ReadTotalTimeoutConstant;
		uint32_t WriteTotalTimeoutMultiplier;
		uint32_t WriteTotalTimeoutConstant;
	} COMMTIMEOUTS;

	typedef struct
	{
		uint32_t lowDateTime;
		uint32_t highDateTime;
	} FILETIME;
	typedef struct
	{
		uint32_t fileAttributes;
		FILETIME ftCreationTime;
		FILETIME ftLastAccessTime;
		FILETIME ftLastWriteTime;
		uint32_t fileSizeHigh;
		uint32_t fileSizeLow;
		uint32_t reserved[2];
		char fileName[MAX_PATH];
		char alternateFileName[14];
	} WIN32_FIND_DATA;

	typedef void SECURITY_ATTRIBUTES;
	typedef void COMMPROP;
	typedef void DCB;

	typedef enum {HandleThread = 1, HandleFile, HandleFileMapping, HandleEvent} HandleType;
	typedef struct
	{
		HandleType handleType;
#ifdef NFS_CPP
		int (*function)(void *);
		void *arg;
#else
		int (*threadParameter)();
#endif
		SDL_sem *sem;
	} Thread;
	typedef struct
	{
		HandleType handleType;
		int fd;
		/* ASync */
		BOOL async, pending;
		uint32_t toRead, readSoFar;
		uint8_t *asyncReadBuffer;
		OVERLAPPED *readOverlapped;
		SDL_mutex *mutex;
		uint32_t us_timeout;
	} File;
	typedef struct
	{
		HandleType handleType;
		int fd;
	} FileMapping;
	typedef struct
	{
		HandleType handleType;
		BOOL manualReset, is_set;
	} Event;

	typedef struct
	{
		DIR *dir;
		char *filter;
	} FindFile;
#endif

#endif // KERNEL32_H
