/* SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#define REQUIRE(condition, code) do { if (!(condition)) ExitProcess(code); } while (0)

static BOOL matches_hex(const UCHAR *digest, ULONG size, const char *expected)
{
    static const char hex[] = "0123456789abcdef";
    for (ULONG i = 0; i < size; i++)
    {
        if (*expected++ != hex[digest[i] >> 4] || *expected++ != hex[digest[i] & 15])
            return FALSE;
    }
    return !*expected;
}

static const struct {
    const WCHAR *algorithm;
    ULONG size;
    const char *digest;
} vectors[] = {
    {BCRYPT_MD2_ALGORITHM, 16, "da853b0d3f88d99b30283a69e6ded6bb"},
    {BCRYPT_MD4_ALGORITHM, 16, "a448017aaf21d8525fc10ae87aa6729d"},
    {BCRYPT_MD5_ALGORITHM, 16, "900150983cd24fb0d6963f7d28e17f72"},
    {BCRYPT_SHA1_ALGORITHM, 20, "a9993e364706816aba3e25717850c26c9cd0d89d"},
    {BCRYPT_SHA256_ALGORITHM, 32, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
    {BCRYPT_SHA384_ALGORITHM, 48, "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed"
                               "8086072ba1e7cc2358baeca134c825a7"},
    {BCRYPT_SHA512_ALGORITHM, 64, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                               "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"},
};

void start(void)
{
    UCHAR abc[] = "abc", digest[64], key[] = "key";
    UCHAR message[] = "The quick brown fox jumps over the lazy dog";
    BCRYPT_ALG_HANDLE algorithm;
    BCRYPT_HASH_HANDLE hash;

    for (unsigned int i = 0; i < sizeof(vectors) / sizeof(vectors[0]); i++)
    {
        unsigned int code = 10 * (i + 1);
        REQUIRE(!BCryptOpenAlgorithmProvider(&algorithm, vectors[i].algorithm, NULL, 0), code + 1);
        REQUIRE(!BCryptCreateHash(algorithm, &hash, NULL, 0, NULL, 0, BCRYPT_HASH_REUSABLE_FLAG), code + 2);
        REQUIRE(!BCryptCloseAlgorithmProvider(algorithm, 0), code + 3);
        for (unsigned int run = 0; run < 2; run++)
        {
            REQUIRE(!BCryptHashData(hash, abc, 1, 0) && !BCryptHashData(hash, abc + 1, 2, 0), code + 4);
            REQUIRE(!BCryptFinishHash(hash, digest, vectors[i].size, 0)
                    && matches_hex(digest, vectors[i].size, vectors[i].digest), code + 5);
        }
        REQUIRE(!BCryptDestroyHash(hash), code + 6);
    }
    REQUIRE(!BCryptCreateHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, &hash, NULL, 0, key, sizeof(key) - 1, 0), 81);
    REQUIRE(!BCryptHashData(hash, message, sizeof(message) - 1, 0), 82);
    REQUIRE(!BCryptFinishHash(hash, digest, 32, 0) &&
            matches_hex(digest, 32, "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8"), 83);
    REQUIRE(!BCryptDestroyHash(hash), 84);
    REQUIRE((ULONG)BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_AES_ALGORITHM, NULL, 0) == 0xc0000002, 85);
    ExitProcess(99);
}
