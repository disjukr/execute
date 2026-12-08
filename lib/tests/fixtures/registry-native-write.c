#include <stddef.h>
typedef struct { unsigned short length, capacity; const wchar_t *text; } UnicodeString;
typedef struct {
    unsigned length;
    void *root;
    const UnicodeString *name;
    unsigned attributes;
    void *descriptor, *quality;
} ObjectAttributes;

__declspec(dllimport) unsigned NtOpenKey(void **key, unsigned access, const ObjectAttributes *);
__declspec(dllimport) unsigned NtSetValueKey(void *key, const UnicodeString *, unsigned title,
                                           unsigned type, const void *data, unsigned size);
__declspec(dllimport) unsigned NtClose(void *key);
__declspec(dllimport) void ExitProcess(unsigned);

void start(void)
{
    const wchar_t key_path[] = L"\\Registry\\Machine\\Software\\ExecuteRegistryNativeFixture";
    const wchar_t value_name[] = L"NativeValue";
    UnicodeString key_name = {sizeof(key_path) - 2, sizeof(key_path), key_path};
    UnicodeString value = {sizeof(value_name) - 2, sizeof(value_name), value_name};
    ObjectAttributes attributes = {sizeof(attributes), 0, &key_name, 0x40, 0, 0};
    unsigned char bytes[] = {0, 255, 28, 0};
    void *key = 0;
    if (NtSetValueKey((void *)1, &value, 0, 3, bytes, sizeof(bytes)) != 0xc0000008) ExitProcess(1);
    if (NtOpenKey(&key, 2, &attributes) || !key) ExitProcess(2);
    if (NtSetValueKey(key, &value, 0, 3, bytes, sizeof(bytes))) ExitProcess(3);
    if (NtClose(key)) ExitProcess(4);
    ExitProcess(42);
}
