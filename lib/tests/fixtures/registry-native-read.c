#include <stdint.h>
#include <stddef.h>

typedef struct { uint16_t length, capacity; const wchar_t *text; } UnicodeString;
typedef struct {
    unsigned length;
    void *root;
    const UnicodeString *name;
    unsigned attributes;
    void *descriptor, *quality;
} ObjectAttributes;

__declspec(dllimport) unsigned ZwOpenKey(void **, unsigned, const ObjectAttributes *);
__declspec(dllimport) unsigned ZwQueryValueKey(void *, const UnicodeString *, unsigned, void *, unsigned, unsigned *);
__declspec(dllimport) unsigned ZwEnumerateKey(void *, unsigned, unsigned, void *, unsigned, unsigned *);
__declspec(dllimport) unsigned ZwClose(void *);
__declspec(dllimport) unsigned ZwQuerySystemInformation(unsigned, void *, unsigned, unsigned *);
__declspec(dllimport) unsigned RtlGetNativeSystemInformation(unsigned, void *, unsigned, unsigned *);
__declspec(dllimport) void ExitProcess(unsigned);

static int test(void)
{
    static const wchar_t key_path[] = L"\\Registry\\Machine\\Software\\ExecuteRegistryReadFixture";
    static const wchar_t value_name[] = L"Value";
    UnicodeString key_name = {sizeof(key_path) - 2, sizeof(key_path), key_path};
    UnicodeString value = {sizeof(value_name) - 2, sizeof(value_name), value_name};
    ObjectAttributes attributes = {sizeof(attributes), 0, &key_name, 0x40, 0, 0};
    unsigned data[32], length;
    unsigned char *bytes = (unsigned char *)data;
    void *key = 0;
    if (ZwOpenKey(&key, 9, &attributes) || !key) return 1;
    if (ZwQueryValueKey(key, &value, 2, 0, 0, &length) != 0xc0000023 || length != 16) return 2;
    if (ZwQueryValueKey(key, &value, 2, data, 14, &length) != 0x80000005 ||
        length != 16 || bytes[12] != 0x21 || bytes[13] != 0x43) return 3;
    if (ZwQueryValueKey(key, &value, 2, data, sizeof(data), &length) || length != 16 ||
        data[1] != 4 || data[2] != 4 || data[3] != 0x87654321) return 4;
    if (ZwQueryValueKey(key, &value, 0, data, sizeof(data), &length) || length != 22 ||
        data[1] != 4 || data[2] != 10 || bytes[12] != 'V') return 5;
    if (ZwQueryValueKey(key, &value, 1, data, sizeof(data), &length) || length != 34 ||
        data[1] != 4 || data[2] != 30 || data[3] != 4 || data[4] != 10 ||
        bytes[20] != 'V' || bytes[30] != 0x21) return 6;
    if (ZwQueryValueKey(key, &value, 4, data, sizeof(data), &length) || length != 12 ||
        data[0] != 4 || data[1] != 4 || data[2] != 0x87654321) return 7;
    if (ZwEnumerateKey(key, 0, 0, data, sizeof(data), &length) || length != 26 ||
        data[3] != 10 || bytes[16] != 'C') return 8;
    if (ZwEnumerateKey(key, 1, 0, data, sizeof(data), &length) != 0x8000001a) return 9;
    if (ZwClose(key) || ZwQueryValueKey(key,&value,2,data,sizeof(data),&length) != 0xc0000008) return 10;
    if (ZwQuerySystemInformation(0, 0, 0, &length) != 0xc0000004 || !length)
        return 11;
    unsigned capacity = length;
    if (RtlGetNativeSystemInformation(0, data, capacity-1, &length) != 0xc0000004 || length != capacity)
        return 12;
    if (RtlGetNativeSystemInformation(0, data, capacity, &length) || length != capacity) return 13;
    return 42;
}

void start(void) { ExitProcess(test()); }
