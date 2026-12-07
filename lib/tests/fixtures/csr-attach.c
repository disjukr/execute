#ifdef BUILD_CSR_ATTACH_DLL
__declspec(dllimport) unsigned CsrClientConnectToServer(
    const void *directory, unsigned id, void *input, unsigned length, unsigned char *is_server);
__declspec(dllimport) unsigned short *GetCommandLineW(void);

int DllMain(void *instance, unsigned reason, void *reserved)
{
    if (reason != 1) return 1;
    unsigned short mode = *GetCommandLineW();
    if (mode == 'F') return 0;
    if (CsrClientConnectToServer(0,3,0,0,0) != 0xc00000bb) return 0;
    return mode == 'T';
}

__declspec(dllexport) unsigned probe_ready(void) { return 42; }
#else
__declspec(dllimport) unsigned probe_ready(void);
__declspec(dllimport) __declspec(noreturn) void ExitProcess(unsigned);
void start(void) { ExitProcess(probe_ready()); }
#endif
