typedef unsigned ULONG;
typedef unsigned long long U64;
ULONG walk_mode;
extern ULONG collect_frames(ULONG skip_or_flags, ULONG count, void **frames, ULONG *hash);
extern void outer_return(void), middle_return(void), inner_return(void), direct_return(void);
__declspec(dllimport) void __stdcall ExitProcess(ULONG);

void start(void)
{
    void *frames[8] = {0};
    ULONG hash = 0;
    ULONG count = collect_frames(0, 3, frames, &hash);
    if (count != 3 || frames[0] != (void *)inner_return ||
        frames[1] != (void *)middle_return || frames[2] != (void *)outer_return ||
        frames[3]) ExitProcess(1);
    if (hash != (ULONG)((U64)inner_return + (U64)middle_return + (U64)outer_return))
        ExitProcess(2);
    count = collect_frames(1, 2, frames, &hash);
    if (count != 2 || frames[0] != (void *)middle_return || frames[1] != (void *)outer_return ||
        hash != (ULONG)((U64)middle_return + (U64)outer_return)) ExitProcess(3);

    walk_mode = 1;
    count = collect_frames(0, 2, frames, 0);
    if (count != 2 || frames[0] != (void *)direct_return || frames[1] != (void *)middle_return)
        ExitProcess(4);
    count = collect_frames(1 << 8, 2, frames, 0);
    if (count != 1 || frames[0] != (void *)middle_return) ExitProcess(5);

    walk_mode = 2;
    frames[1] = 0;
    count = collect_frames(0, 3, frames, &hash);
    if (count != 1 || frames[0] != (void *)inner_return || frames[1] ||
        hash != (ULONG)(U64)inner_return) ExitProcess(6);
    count = collect_frames(1, 3, frames, &hash);
    if (count || hash) ExitProcess(7);
    walk_mode = 0;
    hash = 17;
    if (collect_frames(0x00ffffff, 3, frames, &hash) || hash) ExitProcess(8);
    hash = 17;
    if (collect_frames(0, 0xffffffff, frames, &hash) || hash) ExitProcess(9);
    ExitProcess(42);
}
