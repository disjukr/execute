#include <windows.h>
#include <bcrypt.h>

/* Use the same system RNG and Web Crypto chunking as the guest CNG API. */
#undef RtlGenRandom
#define RtlGenRandom(data, len) (BCryptGenRandom(NULL, data, len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0)
#include "wine-functions.inc"
