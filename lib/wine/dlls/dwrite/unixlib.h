#define WINE_UNIX_CALL(n,p) backend(n,p)
#define __wine_init_unix_call() 0
NTSTATUS backend(unsigned,void *);
