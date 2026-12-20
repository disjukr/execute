#include "crt-multibyte-state.h"
typedef void (CDECL *terminate_function)(void);
typedef struct {
    int thread_errno;
    ULONG thread_doserrno;
    HANDLE handle;
    unsigned int random_seed;
    EXCEPTION_RECORD *exc_record;
    CONTEXT *ctx_record;
    void *xcptinfo;
    int processing_throw;
    unsigned int locale_flags;
    _invalid_parameter_handler invalid_parameter_handler;
    terminate_function terminate_handler;
    struct _frame_info *frame_info_head;
    void (CDECL *se_translator)(unsigned int, EXCEPTION_POINTERS *);
    char *strerror_buffer;
    struct tm *time_buffer;
    int handler4_try_level;
    int utf8_locale;
    crt_mbstate mbrtowc_state, mbrlen_state, mbsrtowcs_state;
} thread_data_t;

thread_data_t *msvcrt_get_thread_data(void);
