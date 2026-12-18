/* Execute has a single Windows service session. Its ID is independent
 * of the interactive session in the caller's PEB. */
ULONG WINAPI RtlGetCurrentServiceSessionId(void)
{
    return 0;
}
