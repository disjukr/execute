/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Fixture-local guest ABI. Not a provider, public IPC or readiness API. */
#define LEASE_MAGIC 0x314c4746u
#define LEASE_MAX 8192u
#define LEASE_PATH L"C:\\FontJob\\FixtureLease"
#define LEASE_STARTED L"C:\\FontJob\\AppStarted"
#define LEASE_PROOF L"C:\\FontJob\\ConsumerProof"

struct fixture_lease {
    DWORD sid,pid,tid,size,digest;
};

static DWORD fixture_digest(const BYTE *bytes,DWORD count)
{
    DWORD hash=2166136261u;
    for (DWORD i=0;i<count;++i) hash=(hash^bytes[i])*16777619u;
    return hash;
}
