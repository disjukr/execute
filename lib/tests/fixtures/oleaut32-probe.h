#include <oleauto.h>
#include <rpcndr.h>
#include "oleaut-decimal.h"

/* NDR32 and NDR64 layouts observed with AMD64 Windows OleAut32,
 * starting one byte into an aligned buffer. The wire size counts WCHARs,
 * but an odd byte length and a null BSTR must survive a round trip. */
static void check_bstr_rpc(HMODULE oleaut)
{
    BSTR (WINAPI *alloc)(LPCSTR,UINT)=(void *)required(oleaut,"SysAllocStringByteLen");
    UINT (WINAPI *length)(BSTR)=(void *)required(oleaut,"SysStringByteLen");
    const char bytes[]={'A',0,0,0,'B',0};
    for (unsigned wide=0;wide<2;wide++) {
        ULONG (WINAPI *size)(ULONG *,ULONG,BSTR *)=
            (void *)required(oleaut,wide?"BSTR_UserSize64":MAKEINTRESOURCEA(283));
        BYTE *(WINAPI *marshal)(ULONG *,BYTE *,BSTR *)=
            (void *)required(oleaut,wide?"BSTR_UserMarshal64":MAKEINTRESOURCEA(284));
        BYTE *(WINAPI *unmarshal)(ULONG *,BYTE *,BSTR *)=
            (void *)required(oleaut,wide?"BSTR_UserUnmarshal64":MAKEINTRESOURCEA(285));
        void (WINAPI *release)(ULONG *,BSTR *)=
            (void *)required(oleaut,wide?"BSTR_UserFree64":MAKEINTRESOURCEA(286));
        for (int n=-1;n<=6;n++) {
            DWORD buffer[12];
            for (unsigned j=0;j<ARRAYSIZE(buffer);++j) buffer[j]=0xcccccccc;
            BYTE *data=(BYTE *)buffer;
            MIDL_STUB_MESSAGE stub={0};
            USER_MARSHAL_CB cb={0};
            cb.Flags=MAKELONG(MSHCTX_LOCAL,NDR_LOCAL_DATA_REPRESENTATION);
            cb.Signature=USER_MARSHAL_CB_SIGNATURE;
            cb.pStubMsg=&stub;
            BSTR value=n<0 ? NULL : alloc(bytes,n), result=alloc("xy",2);
            unsigned int count=(n+1)/2, header=wide ? 24 : 16, end=header+count*2;
            if ((n>=0 && !value) || !result || size(&cb.Flags,1,&value)!=end) ExitProcess(2319);
            stub.Buffer=stub.BufferStart=data;
            stub.BufferEnd=data+end;
            cb.CBType=USER_MARSHAL_CB_MARSHALL;
            if (marshal(&cb.Flags,data+1,&value)!=data+end || data[0]!=0xcc || data[end]!=0xcc ||
                buffer[wide ? 2 : 1]!=count || (wide && buffer[3]) ||
                buffer[header/4-2]!=(DWORD)n || buffer[header/4-1]!=count) ExitProcess(2320);
            for (unsigned j=1;j<(wide ? 8 : 4);j++) if (data[j]) ExitProcess(2321);
            for (unsigned j=0;j<count*2;j++) if (data[header+j]!=(BYTE)bytes[j]) ExitProcess(2321);
            cb.CBType=USER_MARSHAL_CB_UNMARSHALL;
            if (unmarshal(&cb.Flags,data+1,&result)!=data+end ||
                (n<0 ? result!=NULL : !result || length(result)!=(UINT)n)) ExitProcess(2322);
            for (int j=0;j<n;j++) if (((char *)result)[j]!=bytes[j]) ExitProcess(2323);
            cb.CBType=USER_MARSHAL_CB_FREE;
            release(&cb.Flags,&value);
            release(&cb.Flags,&result);
            if (value || result) ExitProcess(2324);
        }
    }
}


/* The packaged AMD64 Notepad modules import Automation by ordinal. */
static void check_oleaut32(void)
{
    HMODULE oleaut = LoadLibraryW(L"oleaut32.dll");
    if (!oleaut) ExitProcess(70);
    check_automation_decimal(oleaut);
    check_bstr_rpc(oleaut);
    BSTR (WINAPI *alloc)(LPCOLESTR) = (void *)required(oleaut, MAKEINTRESOURCEA(2));
    void (WINAPI *init)(VARIANTARG *) = (void *)required(oleaut, MAKEINTRESOURCEA(8));
    HRESULT (WINAPI *destroy)(SAFEARRAY *) = (void *)required(oleaut, MAKEINTRESOURCEA(16));
    HRESULT (WINAPI *put)(SAFEARRAY *, LONG *, void *) = (void *)required(oleaut, MAKEINTRESOURCEA(26));
    SAFEARRAY *(WINAPI *vector)(VARTYPE, LONG, ULONG) = (void *)required(oleaut, MAKEINTRESOURCEA(411));
    HRESULT (WINAPI *get)(SAFEARRAY *, LONG *, void *) = (void *)required(oleaut, "SafeArrayGetElement");
    HRESULT (WINAPI *clear)(VARIANTARG *) = (void *)required(oleaut, "VariantClear");
    UINT (WINAPI *length)(BSTR) = (void *)required(oleaut, "SysStringLen");
    HRESULT (WINAPI *parse_ui4)(LPCOLESTR, LCID, ULONG, ULONG *) =
        (void *)required(oleaut, MAKEINTRESOURCEA(277));
    HRESULT (WINAPI *change_type)(VARIANTARG *, const VARIANTARG *, USHORT, VARTYPE) =
        (void *)required(oleaut, MAKEINTRESOURCEA(12));
    ULONG numeric;

    VARIANT value, copy;
    V_VT(&value) = VT_I8;
    V_I8(&value) = 1234;
    init(&value);
    if (V_VT(&value) != VT_EMPTY || V_I8(&value)) ExitProcess(71);
    init(&copy);
    V_VT(&value) = VT_BSTR;
    V_BSTR(&value) = alloc(L"test");
    if (!V_BSTR(&value) || length(V_BSTR(&value)) != 4) ExitProcess(72);
    SAFEARRAY *array = vector(VT_VARIANT, -1, 1);
    LONG index = -1;
    if (!array || put(array, &index, &value) != S_OK || clear(&value) != S_OK)
        ExitProcess(73);
    if (get(array, &index, &copy) != S_OK || destroy(array) != S_OK)
        ExitProcess(74);
    if (V_VT(&copy) != VT_BSTR || length(V_BSTR(&copy)) != 4 ||
        V_BSTR(&copy)[0] != L't' || V_BSTR(&copy)[4] || clear(&copy) != S_OK)
        ExitProcess(75);

    if (parse_ui4(L"42.5", 0x409, 0, &numeric) != S_OK || numeric != 42 ||
        parse_ui4(L"4294967296", 0x409, 0, &numeric) != DISP_E_OVERFLOW || numeric != 42)
        ExitProcess(430);
    V_VT(&value) = VT_R8;
    V_R8(&value) = -42.5;
    if (change_type(&value, &value, 0, VT_I4) != S_OK ||
        V_VT(&value) != VT_I4 || V_I4(&value) != -42)
        ExitProcess(431);
    if (change_type(&copy, &value, 0, VT_BSTR) != S_OK || V_VT(&copy) != VT_BSTR ||
        length(V_BSTR(&copy)) != 3 || V_BSTR(&copy)[0] != L'-' ||
        V_BSTR(&copy)[1] != L'4' || V_BSTR(&copy)[2] != L'2' || clear(&copy) != S_OK)
        ExitProcess(432);
}

static DWORD WINAPI check_error_slot_isolation(void *arg)
{
    HRESULT (WINAPI *get_error)(ULONG, IErrorInfo **) = arg;
    IErrorInfo *info;
    return get_error(0, &info) == S_FALSE && !info ? 0 : 1;
}

static void check_com_error_info(void)
{
    HMODULE oleaut = GetModuleHandleW(L"oleaut32.dll");
    HRESULT (WINAPI *get_error)(ULONG, IErrorInfo **) = (void *)required(oleaut, MAKEINTRESOURCEA(200));
    HRESULT (WINAPI *set_error)(ULONG, IErrorInfo *) = (void *)required(oleaut, MAKEINTRESOURCEA(201));
    HRESULT (WINAPI *create_error)(ICreateErrorInfo **) = (void *)required(oleaut, MAKEINTRESOURCEA(202));
    void (WINAPI *free_string)(BSTR) = (void *)required(oleaut, "SysFreeString");
    const IID iid_error_info = {0x1cf2b120, 0x547d, 0x101b, {0x8e, 0x65, 0x08, 0x00, 0x2b, 0x2b, 0xd1, 0x19}};

    IErrorInfo *info;
    if (get_error(0, &info) != S_FALSE || info) ExitProcess(76);
    ICreateErrorInfo *creation;
    if (create_error(&creation) != S_OK ||
        ICreateErrorInfo_SetDescription(creation, L"sample error") != S_OK ||
        ICreateErrorInfo_QueryInterface(creation, &iid_error_info, (void **)&info) != S_OK)
        ExitProcess(77);
    ICreateErrorInfo_Release(creation);
    if (set_error(0, info) != S_OK) ExitProcess(78);
    IErrorInfo_Release(info);

    DWORD status;
    HANDLE thread = CreateThread(NULL, 0, check_error_slot_isolation, get_error, 0, NULL);
    if (!thread || WaitForSingleObject(thread, INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread, &status) || status)
        ExitProcess(79);
    CloseHandle(thread);

    BSTR description;
    if (get_error(0, &info) != S_OK ||
        IErrorInfo_GetDescription(info, &description) != S_OK ||
        !description || description[0] != L's' || description[12])
        ExitProcess(80);
    free_string(description);
    IErrorInfo_Release(info);
    if (get_error(0, &info) != S_FALSE || info) ExitProcess(81);
}
