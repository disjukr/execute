/* SPDX-License-Identifier: LGPL-2.1-or-later */
typedef struct DateTime { INT64 UniversalTime; } DateTime;
typedef struct TimeSpan { INT64 Duration; } TimeSpan;
typedef struct Point { FLOAT X,Y; } Point;
typedef struct Size { FLOAT Width,Height; } Size;
typedef struct Rect { FLOAT X,Y,Width,Height; } Rect;
static const IID property_inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
static const IID property_factory={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};

static void *property_calloc(SIZE_T count,SIZE_T size)
{
    if (size && count>SIZE_MAX/size) return NULL;
    return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,count*size);
}

#define IID_IInspectable property_inspectable
#define IID_IActivationFactory property_factory
#define IID_IUnknown agile_unknown
#define IID_IAgileObject agile_marker
#define IsEqualGUID agile_same_guid
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define WARN(...) ((void)0)
#define memcpy string_copy
#define malloc string_alloc
#define calloc property_calloc
#define free string_free
#include "wine-property-value.inc"
#undef free
#undef calloc
#undef malloc
#undef memcpy
#undef WARN
#undef FIXME
#undef TRACE
#undef IsEqualGUID
#undef IID_IAgileObject
#undef IID_IUnknown
#undef IID_IActivationFactory
#undef IID_IInspectable
#undef DEFINE_IINSPECTABLE_
#undef DEFINE_IINSPECTABLE
