// The Win32 ABI substitutes for the POSIX services used by kwvk.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <malloc.h>
#define VKAPI_ATTR
#define VK_NO_PROTOTYPES
#include "kw-vulkan.h"

typedef uintptr_t VK_LOADER_DATA;
#define set_loader_magic_value(p) ((p)->loader = 0x01cdc0de)
typedef SRWLOCK pthread_mutex_t;
typedef CONDITION_VARIABLE pthread_cond_t;
#define PTHREAD_MUTEX_INITIALIZER SRWLOCK_INIT
#define PTHREAD_COND_INITIALIZER CONDITION_VARIABLE_INIT
#define pthread_mutex_init(m,a) InitializeSRWLock(m)
#define pthread_mutex_destroy(m) ((void)(m))
#define pthread_mutex_lock AcquireSRWLockExclusive
#define pthread_mutex_unlock ReleaseSRWLockExclusive
#define pthread_cond_init(c,a) InitializeConditionVariable(c)
#define pthread_cond_broadcast WakeAllConditionVariable
#define strncasecmp _strnicmp
#define atoll(s) strtoll(s, NULL, 10)
#define strdup kw_strdup
static inline char *kw_strdup(const char *s)
{
    size_t len = strlen(s) + 1;
    char *p = malloc(len);
    return p ? memcpy(p, s, len) : NULL;
}
#define vsnprintf kw_vsnprintf
#define snprintf kw_snprintf
int kw_vsnprintf(char *, size_t, const char *, va_list);
int kw_snprintf(char *, size_t, const char *, ...);
uint64_t kw_physical_memory(void);
struct kw_link;
struct jb;
uint32_t kw_submit_now(struct kw_link *, struct jb *, const struct jb *, int);
void *memmem(const void *, size_t, const void *, size_t);
static inline int posix_memalign(void **p, size_t align, size_t n)
{
    *p = _aligned_malloc(n, align);
    return !*p;
}
static inline DWORD kw_millis(int64_t ns)
{
    if (ns <= 0) return 0;
    return ns / 1000000 >= INFINITE - 1 ? INFINITE - 1 : (DWORD)((ns + 999999) / 1000000);
}
