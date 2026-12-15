/* Shared C/UTF-8 locale selection for the PE32 and PE32+ runtimes.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define LOCALE_THREAD 0x2
static LONG global_utf8_locale;
static BOOL using_utf8_locale(void)
{
    thread_data_t *data=msvcrt_get_thread_data();
    return (data->locale_flags & LOCALE_THREAD) ? data->utf8_locale :
        InterlockedCompareExchange(&global_utf8_locale,0,0);
}

char *CDECL setlocale(int category,const char *locale)
{
    static char c_name[]="C";
    if (category<LC_MIN || category>LC_MAX) return NULL;
    static char utf8_name[]="en-US.UTF8";
    if (!locale) return using_utf8_locale() ? utf8_name : c_name;
    BOOL utf8=!(locale[0]=='C' && !locale[1]);
    if (utf8 && *locale && _stricmp(locale,"en-US.UTF8") && _stricmp(locale,"en-US.UTF-8") &&
        _stricmp(locale,".UTF8") && _stricmp(locale,".UTF-8")) return NULL;
    if (category!=LC_ALL && utf8!=using_utf8_locale()) return NULL;
    thread_data_t *data=msvcrt_get_thread_data();
    if (data->locale_flags & LOCALE_THREAD) data->utf8_locale=utf8;
    else InterlockedExchange(&global_utf8_locale,utf8);
    return utf8 ? utf8_name : c_name;
}
