/* Pinned Wine US tables are its fallback when the host keyboard driver does
 * not provide a layout descriptor. Browser text input can still use its
 * normal Unicode character and IME routes independently of these queries. */
#include "wine-user32-kbd.h"
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define TRACE_(channel) TRACE
#define FIXME_(channel) TRACE
#include "wine-user32-keyboard.inc"
#undef FIXME_
#undef TRACE_
#undef ARRAY_SIZE
