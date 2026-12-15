/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define DECLSPEC_HOTPATCH
#include <windows.h>
#include <xinput.h>
#define ERR(...) ((void)0)
#define TRACE(...) ((void)0)
static const GUID empty_guid;
#define GUID_NULL empty_guid
#include "wine-xinput9.inc"
