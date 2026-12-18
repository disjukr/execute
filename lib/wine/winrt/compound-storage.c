/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define STORAGE_DEFINE_GUIDS
#include "compound-storage.h"
#include <assert.h>
#undef assert
#define assert(condition) do { if (!(condition)) __builtin_trap(); } while (0)
#define TASK_MEMORY_HELPERS_ONLY
#define CoTaskMemAlloc storage_task_alloc
#define CoTaskMemFree storage_task_free
#define CoTaskMemRealloc storage_task_realloc
#include "task-memory.h"
#include "wine-ole32-storage.inc"
#include "ole-convert.h"
