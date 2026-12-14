#define TRACE(...) ((void)0)
#define ERR(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define TRACE_ON(x) 0
#define WINE_DEFAULT_DEBUG_CHANNEL(x)
#define WINE_DECLARE_DEBUG_CHANNEL(x)
#define WINE_FIXME_ONCE(...) ((void)0)

#define wine_dbg_sprintf(...) ((const char *)0)
#define TRACE_(x) TRACE
#define FIXME_(x) FIXME
#define WARN_(x) WARN
#define ERR_(x) ERR
