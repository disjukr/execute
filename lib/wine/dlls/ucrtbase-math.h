struct _exception {
    int type;
    char *name;
    double arg1, arg2, retval;
};
enum { _DOMAIN = 1, _SING, _OVERFLOW, _UNDERFLOW };
typedef int (CDECL *MSVCRT_matherr_func)(struct _exception *);
static MSVCRT_matherr_func MSVCRT_default_matherr_func;
