// A real PE dependency. Its initialized pointer forces a DIR64 base relocation.
__declspec(dllimport) unsigned short *GetCommandLineW(void);

__declspec(dllimport) __declspec(noreturn) void ExitProcess(unsigned);
static int attached;
static unsigned thread_attaches, thread_detaches;
static int *volatile relocated = &attached;
int DllMain(void *instance, unsigned reason, void *reserved) {
    if (reason == 1) {
        if (!instance || !reserved || !*GetCommandLineW() || relocated != &attached) return 0;
        if (*GetCommandLineW() == '@') ExitProcess(17);
        if (*GetCommandLineW() == '>') __asm__ volatile("int3");
        *relocated = 42;
    }
    if (reason == 2) ++thread_attaches;
    if (reason == 3) ++thread_detaches;
    return 1;
}
__declspec(dllexport) int runtime_ready(void) { return *relocated; }
__declspec(dllexport) unsigned thread_notifications(unsigned attach) { return attach ? thread_attaches : thread_detaches; }
