/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "compound-storage.h"
void *WINAPI storage_task_alloc(SIZE_T size);
#define CoTaskMemAlloc storage_task_alloc
#include "wine-ole32-filelockbytes.inc"
