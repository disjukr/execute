static void check_d3dkmt_share_capability(void)
{
    struct shared_request {
        UINT global_share;
        HANDLE nt_handle;
        LUID adapter;
    } shared={.adapter={0x12,0x34}};
    HMODULE gdi=LoadLibraryW(L"gdi32.dll");
    LONG (WINAPI *get_luid)(struct shared_request *)=
        (void *)GetProcAddress(gdi,"D3DKMTGetSharedResourceAdapterLuid");
    LONG (WINAPI *set_stereo)(const void *)=(void *)GetProcAddress(gdi,"D3DKMTSetStereoEnabled");
    if (!get_luid || !set_stereo) ExitProcess(556);
    if (get_luid(NULL)!=(LONG)0xc000000d || get_luid(&shared)!=(LONG)0xc000000d)
        ExitProcess(557);
    shared.global_share=1;
    if (get_luid(&shared)!=(LONG)0xc0000008 || shared.adapter.LowPart!=0x12 || shared.adapter.HighPart!=0x34)
        ExitProcess(558);
    BOOL enabled=TRUE;
    if (set_stereo(NULL)!=(LONG)0xc000000d || set_stereo(&enabled)!=(LONG)0xc00000bb)
        ExitProcess(559);
}
