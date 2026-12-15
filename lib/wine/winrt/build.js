import {writeMaps} from "./map-build.js";
import {writeVectors} from "./vector-build.js";
import { copyFileSync, mkdtempSync, mkdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";
import { writeCompoundStorage, writeOleConversion } from "./compound-storage-build.js";
import { writePropertyValue } from "./property-value-build.js";
import { writeApiInformation } from "./api-information-build.js";
import { writeMemoryStream } from "./memory-stream-build.js";
import { writeApplicationLanguages } from "./application-languages-build.js";
import { writeCoreWindow } from "./core-window-build.js";
import { writeDesignMode } from "./design-mode-build.js";
import { writeUiSettings } from "./ui-settings-build.js";
import { writeDataExchange } from "./dataexchange-build.js";

const here=import.meta.dirname, tests=resolve(here,"../../tests/winrt");
const out=resolve(process.argv[2] ?? "./build/winrt");
const work=mkdtempSync(join(tmpdir(),"execute-winrt-")), zig=process.env.ZIG ?? "zig";
const run=(...args)=>runCommand([zig,...args],work);
const strings=["WindowsCreateString","WindowsCreateStringReference","WindowsDeleteString","WindowsDuplicateString",
  "WindowsPreallocateStringBuffer","WindowsDeleteStringBuffer","WindowsPromoteStringBuffer","WindowsGetStringLen",
  "WindowsGetStringRawBuffer","WindowsStringHasEmbeddedNull","WindowsIsStringEmpty",
  "WindowsSubstring","WindowsSubstringWithSpecifiedLength","WindowsConcatString",
  "WindowsCompareStringOrdinal","WindowsTrimStringStart","WindowsTrimStringEnd"];
const ro=["RoInitialize","RoUninitialize","RoGetActivationFactory","RoActivateInstance"];
const taskMem=["CoTaskMemAlloc","CoTaskMemFree","CoTaskMemRealloc"];
const guidText=["StringFromGUID2","StringFromCLSID","CLSIDFromString"];
const errorInfo=["CreateErrorInfo","GetErrorInfo","SetErrorInfo"];
const apartments=["CoInitializeEx","CoUninitialize","CoGetApartmentType"];
// These DLLs previously let LLD assign ordinals alphabetically. Preserve
// that mapping when appending APIs, including in the package fixture.
const legacyComExports=[...strings,...ro,...taskMem,...guidText];
const legacyOleExports=[...taskMem,...guidText];
function appendExports(legacy, extra, target) {
  return [...legacy.toSorted(), ...extra].map((name, index) =>
    `${target ? name+"="+target+"."+name : name} @${index+1}`);
}
function def(name, exports) {
  writeFileSync(join(work,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
}
function imports(name, exports) {
  def(name,exports);
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
function cc(src,obj,...flags) {
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-iquote",".",...flags,"-c",src,"-o",obj);
}
function dll(name,obj,...libs) {
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:"+name+".dll","/implib:"+name+".lib","/def:"+name+".def",obj,...libs);
}
try {
  build();
} finally { rmSync(work,{recursive:true,force:true}); }

function build() {
  mkdirSync(out,{recursive:true});
  writePropertyValue(work);
  writeApiInformation(work);
  writeApplicationLanguages(work);
  writeMemoryStream(work);
  writeCoreWindow(work);
  writeDesignMode(work);
  writeUiSettings(work);
  const app=readText(resolve(here,"../../../vendor/wine/dlls/twinapi.appcore/core_application.c"));
  const factory=app.slice(indexOf(app,"struct factory\n"),indexOf(app,"IActivationFactory *core_application_factory ="))
    .replaceAll(/\bfactory\b/g,"core_app_factory")
    .replaceAll("impl_from_IActivationFactory","core_app_from_factory")
    .replaceAll("activation_factory_","core_app_factory_")
    .replace("    if (IsEqualGUID( iid, &IID_IUnknown )",
      "    if (!out) return E_POINTER;\n" +
      "    if (IsEqualGUID(iid,&core_private2_iid)) { *out=&desktop_app; IActivationFactory_AddRef(iface); return S_OK; }\n" +
      "    if (IsEqualGUID(iid,&static_lifetime_iid) || IsEqualGUID(iid,&core_application_iid) || IsEqualGUID(iid,&core_application2_iid) || IsEqualGUID(iid,&immersive_iid)) {\n" +
      "        *out=IsEqualGUID(iid,&immersive_iid) ? &immersive_app : IsEqualGUID(iid,&core_application2_iid) ? &core_application2 : IsEqualGUID(iid,&core_application_iid) ? &core_application : &static_lifetime;\n" +
      "        IActivationFactory_AddRef(iface);\n        return S_OK;\n    }\n" +
      "    if (IsEqualGUID( iid, &IID_IUnknown )")
    .replace(/    FIXME\( "iface %p, iid_count .*\n    return E_NOTIMPL;/,
      "    if (!iid_count || !iids) return E_POINTER;\n    *iid_count=0;\n    *iids=CoTaskMemAlloc(4*sizeof(IID));\n" +
      "    if (!*iids) return E_OUTOFMEMORY;\n    (*iids)[0]=static_lifetime_iid;\n    (*iids)[1]=core_application_iid;\n    (*iids)[2]=core_application2_iid;\n    (*iids)[3]=immersive_iid;\n    *iid_count=4;\n    return S_OK;")
    .replace(/    FIXME\( "iface %p, class_name .*\n    return E_NOTIMPL;/,
      "    return WindowsCreateString(core_app_name,ARRAYSIZE(core_app_name)-1,class_name);")
    .replace(/    FIXME\( "iface %p, trust_level .*\n    return E_NOTIMPL;/,
      "    if (!trust_level) return E_POINTER;\n    *trust_level=BaseTrust;\n    return S_OK;")
    .replace(/    FIXME\( "iface %p, instance .*/, "    if (!instance) return E_POINTER;\n    *instance=NULL;");
  writeFileSync(join(work,"wine-core-application.inc"),app.slice(0,indexOf(app,"#include"))+factory);
  const handlers=readText(resolve(here,"../../../vendor/wine/dlls/windows.devices.enumeration/event_handlers.c"));
  const events=handlers.slice(indexOf(handlers,"static EventRegistrationToken next_token"),
    indexOf(handlers,"HRESULT typed_event_handlers_clear"));
  copyFileSync(resolve(here,"../../../vendor/wine/include/wine/list.h"),join(work,"wine-list.h"));
  const git=readText(resolve(here,"../../../vendor/wine/dlls/ole32/git.c"));
  const gitEnd=indexOf(git,"\n}",indexOf(git,"HRESULT WINAPI GlobalInterfaceTable_CreateInstance"))+2;
  writeFileSync(join(work,"wine-global-interface-table.inc"),git.slice(0,indexOf(git,"#include"))+
    git.slice(indexOf(git,"typedef struct StdGITEntry"),indexOf(git,"static CRITICAL_SECTION git_section;"))
      .replace("  DWORD cookie;", "  DWORD cookie;\n  IUnknown *local;\n  UINT64 apartment;\n  LONG refs;")+
    'static SRWLOCK git_section=SRWLOCK_INIT;\n#include "git-local.h"\n'+
    git.slice(indexOf(git,"static inline StdGlobalInterfaceTableImpl"),gitEnd)
      .replaceAll("EnterCriticalSection","AcquireSRWLockExclusive")
      .replaceAll("LeaveCriticalSection","ReleaseSRWLockExclusive")
      .replaceAll("IsEqualIID(","agile_same_guid(")
      .replaceAll("IID_IUnknown","agile_unknown")
      .replaceAll("IID_IGlobalInterfaceTable","guest_git_iid")
      // Stream marshaling remains Wine's default. For a non-agile object
      // without a proxy, keep a strong reference usable only in its owner
      // apartment. Never invoke guest IUnknown methods under the GIT lock.
      .replace("  IStream* stream = NULL;", `  IStream* stream = NULL;
  IUnknown *local = NULL;
  UINT64 apartment = 0;`)
      .replace("  if (hres != S_OK)\n  {\n    IStream_Release(stream);\n    return hres;\n  }\n\n  zero.QuadPart = 0;\n  IStream_Seek(stream, zero, STREAM_SEEK_SET, NULL);",
        `  if (hres == E_NOTIMPL) {
    IStream_Release(stream);
    stream = NULL;
    hres = RoGetApartmentIdentifier(&apartment);
    if (FAILED(hres)) return hres;
    hres = IUnknown_QueryInterface(pUnk,riid,(void **)&local);
    if (hres != S_OK) return hres;
  } else {
    if (hres != S_OK) {
      IStream_Release(stream);
      return hres;
    }
    zero.QuadPart = 0;
    IStream_Seek(stream, zero, STREAM_SEEK_SET, NULL);
  }`)
      .replace("      CoReleaseMarshalData(stream);", `      if (local) {
        IUnknown_Release(local);
        return E_OUTOFMEMORY;
      }
      CoReleaseMarshalData(stream);`)
      .replace("  entry->stream = stream;", `  entry->stream = stream;
  entry->local = local;
  entry->apartment = apartment;
  entry->refs = 1;`)
      .replace("  list_remove(&entry->entry);",
        "  if (entry->local) return git_access_local(entry,TRUE,NULL,NULL);\n$&")
      .replace("  hres = IStream_Clone(entry->stream, &stream);",
        "  if (entry->local) return git_access_local(entry,FALSE,riid,ppv);\n$&")
      .replace("if (pUnk == NULL)", "if (!pdwCookie || !riid || !pUnk)"));
  writeFileSync(join(work,"wine-lifetime-events.inc"),handlers.slice(0,indexOf(handlers,"#include"))+
    events.replaceAll("ITypedEventHandler_IInspectable_IInspectable","IUnknown")
      .replace("IUnknown_Invoke( entry->handler, sender, args );",
        "((HRESULT (WINAPI **)(IUnknown *,IInspectable *,IInspectable *))entry->handler->lpVtbl)[3](entry->handler,sender,args);")
      .replaceAll("EventRegistrationToken","struct lifetime_token")
      .replaceAll("EnterCriticalSection","AcquireSRWLockExclusive")
      .replaceAll("LeaveCriticalSection","ReleaseSRWLockExclusive")
      .replace("!memcmp( &entry->token, token, sizeof(*token) )","entry->token.value == token->value")
      .replace("    *token = entry->token = next_token;", `    if (next_token.value == INT64_MAX)
    {
        ReleaseSRWLockExclusive( &handlers_cs );
        IUnknown_Release( entry->handler );
        free( entry );
        return E_OUTOFMEMORY;
    }
    *token = entry->token = next_token;`)
      .replaceAll("HRESULT typed_event_handlers_", "static HRESULT typed_event_handlers_"));
  const wintypes=readText(resolve(here,"../../../vendor/wine/dlls/wintypes/main.c"));
  const parseTypeStart=indexOf(wintypes,"struct parse_type_context\n");
  const parseTypeEnd=indexOf(wintypes,"\n}",indexOf(wintypes,"HRESULT WINAPI RoParseTypeName("))+2;
  writeFileSync(join(work,"wine-ro-parse-type-name.inc"),
    wintypes.slice(0,indexOf(wintypes,"#include"))+wintypes.slice(parseTypeStart,parseTypeEnd)
      .replace("        new_parts_count =", "        if (context->allocated_parts_count > MAXDWORD / 2) return E_OUTOFMEMORY;\n"+
        "        new_parts_count =")
      .replace("while (end - 1 >= start", "while (end > start")
      .replace("unsigned int length)\n{\n    unsigned int i, parameter_count",
        "unsigned int length, unsigned int depth)\n{\n    unsigned int i, parameter_count")
      .replace("    ptr = start;", "    ptr = start;\n    if (depth >= 128) return RO_E_METADATA_INVALID_TYPE_FORMAT;")
      .replace("                    if (i == parameter_count - 1 && nested_level == 1)",
        "                    if (nested_level == 1 && i != parameter_count - 1)\n"+
        "                        return RO_E_METADATA_INVALID_TYPE_FORMAT;\n"+
        "                    if (nested_level == 1)")
      .replaceAll("parse_type(context, part_start, ptr - part_start)", "parse_type(context, part_start, ptr - part_start, depth + 1)")
      .replace("    /* Empty string */\n    if (!WindowsGetStringLen(type_name))",[
        "    if (!parts_count || !parts) return E_INVALIDARG;",
        "    *parts_count = 0;",
        "    *parts = NULL;",
        "    UINT32 length;",
        "    input = WindowsGetStringRawBuffer(type_name, &length);",
        "    /* Empty string */",
        "    if (!length)",
      ].join("\n"))
      .replace("    input = WindowsGetStringRawBuffer(type_name, NULL);",
        "    for (i = 0; i < length; ++i) if (!input[i]) return E_INVALIDARG;")
      .replace("    *parts_count = 0;\n    *parts = NULL;\n    if (FAILED(hr = parse_type(&context, input, wcslen(input))))",
        "    if (FAILED(hr = parse_type(&context, input, length, 0)))"));
  const wine=readText(resolve(here,"../../../vendor/wine/dlls/combase/string.c"));
  function guard(source, phrase, replacement) {
    const start=indexOf(source,phrase);
    return source.slice(0,start)+replacement+source.slice(start+phrase.length);
  }
  const copy=(name)=>{
    const m=new RegExp("^\\w+ WINAPI "+name+"\\(","m").exec(wine);
    if (!m) throw new Error("Missing pinned Wine function "+name);
    const source=wine.slice(m.index,indexOf(wine,"\n}",m.index)+2);
    if (name==="WindowsConcatString")
      return guard(source,"    if (!alloc_string(priv1->header.length + priv2->header.length, out))",
        "    if (UINT32_MAX - priv1->header.length < priv2->header.length) return E_OUTOFMEMORY;\n"+
        "    if (!alloc_string(priv1->header.length + priv2->header.length, out))");
    if (name==="WindowsCompareStringOrdinal")
      return guard(source,"    *res = CompareStringOrdinal(buf1, len1, buf2, len2, FALSE) - CSTR_EQUAL;",
        "    if (len1 > INT_MAX || len2 > INT_MAX) return E_INVALIDARG;\n"+
        "    *res = CompareStringOrdinal(buf1, len1, buf2, len2, FALSE) - CSTR_EQUAL;");
    return source;
  };
  const start=indexOf(wine,"#define HSTRING_REFERENCE_FLAG");
  const prefix=guard(wine.slice(start,indexOf(wine,"/********",start)),
    "offsetof(struct hstring_private, buffer[len+1])",
    "offsetof(struct hstring_private, buffer) + ((SIZE_T)len + 1) * sizeof(WCHAR)");
  writeFileSync(join(work,"wine-winstring.inc"),wine.slice(0,indexOf(wine,"#include"))+prefix+strings.map(copy).join("\n\n"));
  const guid=readText(resolve(here,"../../../vendor/wine/dlls/combase/combase.c"));
  const spyFunction=name=>{
    const start=indexOf(guid,name);
    return guid.slice(start,indexOf(guid,"\n}",start)+2);
  };
  writeFileSync(join(work,"wine-initialize-spy.inc"),guid.slice(0,indexOf(guid,"#include"))+
    [spyFunction("static struct init_spy *get_spy_entry("),spyFunction("HRESULT WINAPI CoRegisterInitializeSpy("),
     spyFunction("HRESULT WINAPI CoRevokeInitializeSpy(")].join("\n")
      .replaceAll("struct tlsdata","struct spy_state").replaceAll("com_get_tlsdata","get_spy_state")
      .replaceAll("IID_IInitializeSpy","guest_spy_iid").replaceAll("cookie->u.","cookie->").replaceAll("cookie.u.","cookie.")
      .replace("    IInitializeSpy_Release(spy->spy);","    IInitializeSpy *revoked=spy->spy;")
      .replace("        free(spy);\n    }","        free(spy);\n    }\n    discard_empty_spies(tlsdata);\n    IInitializeSpy_Release(revoked);"));
  const guidStart=indexOf(guid,"static inline BOOL is_valid_hex(WCHAR c)");
  const guidEnd=indexOf(guid,"\nstatic HRESULT clsid_from_string_reg",guidStart);
  writeFileSync(join(work,"wine-combase-guid.inc"),guid.slice(0,indexOf(guid,"#include"))+guid.slice(guidStart,guidEnd));
  const propvarStart=indexOf(guid,"HRESULT WINAPI FreePropVariantArray(");
  const propvarEnd=indexOf(guid,"\n}",indexOf(guid,"HRESULT WINAPI PropVariantCopy("))+2;
  const iidStart=indexOf(guid,"HRESULT WINAPI IIDFromString(");
  writeFileSync(join(work,"wine-iid.inc"),guid.slice(iidStart,indexOf(guid,"\n}",iidStart)+2));
  writeFileSync(join(work,"wine-propvariant-clear.inc"),
    guid.slice(0,indexOf(guid,"#include"))+guid.slice(propvarStart,propvarEnd));
  const wire=readText(resolve(here,"../../../vendor/wine/dlls/combase/usrmarshal.c"));
  const clip=indexOf(wire,"ULONG __RPC_USER CLIPFORMAT_UserSize(");
  const clipEnd=indexOf(wire,"\n}",indexOf(wire,"void __RPC_USER CLIPFORMAT_UserFree("))+2;
  writeFileSync(join(work,"wine-user-marshal.inc"),[
    wire.slice(0,indexOf(wire,"#define COBJMACROS")),
    wire.slice(indexOf(wire,"#define ALIGNED_LENGTH"),indexOf(wire,"static const char* debugstr_user_flags")),
    wire.slice(indexOf(wire,"static ULONG handle_UserSize"),indexOf(wire,"IMPL_WIREM_HANDLE(HACCEL)")),
    "IMPL_WIREM_HANDLE(HICON)",
    wire.slice(clip,clipEnd).replace("if (((WCHAR *)pBuffer)[len - 1]", "if (!len || ((WCHAR *)pBuffer)[len - 1]"),
  ].join("\n"));
  const createGuidStart=indexOf(guid,"HRESULT WINAPI CoCreateGuid(");
  const createGuidEnd=indexOf(guid,"\n}",createGuidStart)+2;
  writeFileSync(join(work,"wine-com-create-guid.inc"),guid.slice(createGuidStart,createGuidEnd));
  const impersonateStart=indexOf(guid,"HRESULT WINAPI CoImpersonateClient(void)");
  const revertStart=indexOf(guid,"HRESULT WINAPI CoRevertToSelf(void)");
  writeFileSync(join(work,"wine-com-call-security.inc"),
    guid.slice(0,indexOf(guid,"#include"))+guid.slice(impersonateStart,indexOf(guid,"\n}",revertStart)+2)+
    ["CoDisableCallCancellation","CoEnableCallCancellation"].map(name=>{
      const start=indexOf(guid,"HRESULT WINAPI "+name+"(");
      return "\n"+guid.slice(start,indexOf(guid,"\n}",start)+2);
    }).join(""));
  const roapi=readText(resolve(here,"../../../vendor/wine/dlls/combase/roapi.c"));
  const fastFailStart=indexOf(roapi,"void WINAPI RoFailFastWithErrorContext(");
  const fastFailEnd=indexOf(roapi,"\n}",fastFailStart)+2;
  const stowedStart=indexOf(roapi,"void WINAPI RoFailFastWithErrorContextInternal2(");
  const stowedEnd=indexOf(roapi,"\n}",stowedStart)+2;
  writeFileSync(join(work,"wine-ro-fail-fast.inc"),[
    roapi.slice(fastFailStart,fastFailEnd)
      .replace("    RaiseFailFastException(", "    report_captured_error(hr);\n    RaiseFailFastException("),
    roapi.slice(stowedStart,stowedEnd)
      .replace("/* PSTOWED_EXCEPTION_INFORMATION_V2 */void *information","const void *const *information")
      .replace("    RaiseFailFastException(", "    report_stowed_error(error,exception_count,information,WINRT_STOWED_READER);\n    RaiseFailFastException("),
  ].join("\n\n"));
  const marshal=readText(resolve(here,"../../../vendor/wine/dlls/combase/marshal.c"));
  const streamStart=indexOf(marshal,"HRESULT WINAPI CoGetInterfaceAndReleaseStream(");
  const streamEnd=indexOf(marshal,"\n}",indexOf(marshal,"HRESULT WINAPI CoMarshalInterThreadInterfaceInStream("))+2;
  writeFileSync(join(work,"wine-marshal-stream.inc"),marshal.slice(0,indexOf(marshal,"#include"))+
    marshal.slice(streamStart,streamEnd).replace("memset(&seekto, 0, sizeof(seekto));","seekto.QuadPart = 0;"));
  const ftTypes=indexOf(marshal,"struct ftmarshaler\n");
  const ftTypesEnd=indexOf(marshal,"/*******",ftTypes);
  const ftMethods=indexOf(marshal,"static HRESULT WINAPI ftmarshaler_inner_QueryInterface(");
  const ftEnd=indexOf(marshal,"\n}",indexOf(marshal,"HRESULT WINAPI CoCreateFreeThreadedMarshaler("))+2;
  let ft=marshal.slice(ftMethods,ftEnd);
  for (const [name,body] of [
    ["ftmarshaler_MarshalInterface","return ft_marshal_payload(stream,riid,pv,dest_context,mshlflags);"],
    ["ftmarshaler_UnmarshalInterface","return ft_read_payload(stream,riid,ppv,FALSE);"],
    ["ftmarshaler_ReleaseMarshalData","return ft_read_payload(stream,NULL,NULL,TRUE);"],
  ]) {
    const begin=indexOf(ft,"\n{",indexOf(ft,"WINAPI "+name+"("));
    const end=indexOf(ft,"\n}",begin)+2;
    ft=ft.slice(0,begin)+"\n{\n    "+body+"\n}"+ft.slice(end);
  }
  ft=ft
    .replace(/    IMarshal \*marshal = NULL;\n    HRESULT hr;\n/g,"")
    .replace(/    \/\* Use the standard marshal[l]?er to handle all other cases \*\/\n[^}]+returns? hr;/g,
      "    return E_NOTIMPL;")
    .replace("        *size = sizeof(mshlflags)", "        if (mshlflags & ~(MSHLFLAGS_TABLESTRONG | MSHLFLAGS_NOPING)) return E_NOTIMPL;\n        *size = sizeof(mshlflags)")
    .replace("    object = malloc(sizeof(*object));", "    if (!marshaler) return E_INVALIDARG;\n    *marshaler = NULL;\n    object = malloc(sizeof(*object));");
  if (ft.includes("CoGetStandardMarshal(")) throw new Error("Unexpected Wine free-threaded marshal fallback");
  writeFileSync(join(work,"wine-free-threaded-marshaler.inc"),
    marshal.slice(0,indexOf(marshal,"#include"))+marshal.slice(ftTypes,ftTypesEnd)+ft);
  const errorSource=readText(resolve(here,"../../../vendor/wine/dlls/combase/errorinfo.c"));
  const errorStart=indexOf(errorSource,"struct error_info\n");
  const errorEnd=indexOf(errorSource,"\n}",indexOf(errorSource,"HRESULT WINAPI CreateErrorInfo("))+2;
  const errorBody=errorSource.slice(errorStart,errorEnd);
  writeFileSync(join(work,"wine-errorinfo.inc"),
    errorSource.slice(0,indexOf(errorSource,"#define COBJMACROS"))+errorBody+"\n");
  let lockbytes=readText(resolve(here,"../../../vendor/wine/dlls/coml2/memlockbytes.c"));
  const lockbytesCode=indexOf(lockbytes,"struct HGLOBALLockBytesImpl\n");
  lockbytes=lockbytes.slice(0,indexOf(lockbytes,"#include"))+lockbytes.slice(lockbytesCode);
  lockbytes=guard(lockbytes,"  lockbytes = HeapAlloc", "  if (!ret) return E_INVALIDARG;\n  *ret = NULL;\n  lockbytes = HeapAlloc");
  // The guest's movable HGLOBALs cannot be discarded without a caller resize.
  lockbytes=guard(lockbytes,"GMEM_MOVEABLE | GMEM_NODISCARD","GMEM_MOVEABLE");
  lockbytes=guard(lockbytes,"  /*\n   * Initialize the size of the array",
    "  if (!lockbytes->supportHandle)\n  {\n    HeapFree(GetProcessHeap(), 0, lockbytes);\n    return E_OUTOFMEMORY;\n  }\n\n" +
    "  /*\n   * Initialize the size of the array");
  lockbytes=guard(lockbytes,"  if (ulOffset.LowPart > This->byteArraySize.LowPart)",
    "  *pcbRead = 0;\n  if (ulOffset.HighPart || ulOffset.LowPart > This->byteArraySize.LowPart)");
  lockbytes=guard(lockbytes,"  supportBuffer = GlobalLock(This->supportHandle);\n\n  memcpy(pv,",
    "  if (!bytesToReadFromBuffer) return cb ? STG_E_READFAULT : S_OK;\n" +
    "  supportBuffer = GlobalLock(This->supportHandle);\n  if (!supportBuffer) return STG_E_READFAULT;\n\n  memcpy(pv,");
  lockbytes=guard(lockbytes,"  if (cb == 0)","  *pcbWritten = 0;\n  if (ulOffset.HighPart || cb > MAXDWORD - ulOffset.LowPart) return STG_E_MEDIUMFULL;\n  if (cb == 0)");
  lockbytes=guard(lockbytes,"  supportBuffer = GlobalLock(This->supportHandle);\n\n  memcpy((char *)",
    "  supportBuffer = GlobalLock(This->supportHandle);\n  if (!supportBuffer) return STG_E_WRITEFAULT;\n\n  memcpy((char *)");
  writeFileSync(join(work,"wine-lockbytes.inc"),lockbytes);
  const streamSource=readText(resolve(here,"../../../vendor/wine/dlls/combase/hglobalstream.c"));
  let stream=streamSource.slice(indexOf(streamSource,"struct handle_wrapper\n"));
  stream=guard(stream,"GMEM_MOVEABLE | GMEM_NODISCARD | GMEM_SHARE","GMEM_MOVEABLE");
  stream=guard(stream,"    size.LowPart = stream->position.LowPart + cb;",
    "    if (cb > MAXDWORD - stream->position.LowPart) return STG_E_MEDIUMFULL;\n"+
    "    size.LowPart = stream->position.LowPart + cb;");
  writeFileSync(join(work,"wine-hglobal-stream.inc"),stream);
  const oleSource=readText(resolve(here,"../../../vendor/wine/dlls/ole32/ole2.c"));
  const mediumStart=indexOf(oleSource,"void WINAPI ReleaseStgMedium(");
  let medium=oleSource.slice(mediumStart,indexOf(oleSource,"\n}",mediumStart)+2);
  medium=guard(medium,"  if (!pmedium) return;",
    "  if (!pmedium) return;\n"+
    "  BOOL (WINAPI *release_gdi)(HANDLE)=NULL;\n"+
    "  if (!pmedium->pUnkForRelease) {\n"+
    "    if (pmedium->tymed==TYMED_GDI && pmedium->hBitmap) release_gdi=medium_gdi(\"DeleteObject\");\n"+
    "    else if (pmedium->tymed==TYMED_MFPICT && pmedium->hMetaFilePict) release_gdi=medium_gdi(\"DeleteMetaFile\");\n"+
    "    else if (pmedium->tymed==TYMED_ENHMF && pmedium->hEnhMetaFile) release_gdi=medium_gdi(\"DeleteEnhMetaFile\");\n"+
    "    else goto available;\n"+
    "    if (!release_gdi) { SetLastError(ERROR_NOT_SUPPORTED); return; }\n"+
    "  }\n"+
    "available:");
  medium=medium.replace("DeleteObject(pmedium->hBitmap)","release_gdi(pmedium->hBitmap)")
    .replace("DeleteMetaFile(pMP->hMF)","if (pMP) release_gdi(pMP->hMF)")
    .replace("DeleteEnhMetaFile(pmedium->hEnhMetaFile)","release_gdi(pmedium->hEnhMetaFile)");
  writeFileSync(join(work,"wine-release-medium.inc"),medium);
  const agileStart=indexOf(roapi,"static inline struct agile_reference *impl_from_IAgileReference");
  const agileResolveStart=indexOf(roapi,"static HRESULT WINAPI agile_ref_Resolve(",agileStart);
  const agileVtableStart=indexOf(roapi,"static const IAgileReferenceVtbl agile_ref_vtbl",agileResolveStart);
  const agileEnd=indexOf(roapi,"\n/***********************************************************************\n *      RoGetAgileReference",agileVtableStart);
  let agile=roapi.slice(agileStart,indexOf(roapi,"struct marshal_context_params",agileStart));
  agile=agile.slice(0,indexOf(agile,"        if (impl->marshal_stream)"))+
    "        free(impl);\n    }\n    return ref;\n}\n";
  writeFileSync(join(work,"wine-agile-reference.inc"),agile+
    roapi.slice(agileResolveStart,indexOf(roapi,"    LARGE_INTEGER zero",agileResolveStart))+
    "    return resolve_local_reference(impl,riid,obj);\n}\n"+roapi.slice(agileVtableStart,agileEnd));
  imports("kernel32",["TlsAlloc","TlsFree","TlsGetValue","TlsSetValue","GetProcessHeap","HeapAlloc","HeapFree",
    "FlsAlloc","FlsFree","FlsGetValue","FlsSetValue","RaiseException",
    "AcquireSRWLockShared","ReleaseSRWLockShared","AcquireSRWLockExclusive","ReleaseSRWLockExclusive",
    "GetCurrentPackageFullName","GetUserDefaultLocaleName",
    "EnterCriticalSection","LeaveCriticalSection","OutputDebugStringW",
    "HeapReAlloc","HeapSize","HeapValidate","SetLastError","GetCurrentThreadId","GetCurrentProcessId",
    "GlobalAlloc","GlobalFree","GlobalLock","GlobalUnlock","GlobalSize",
    "LoadLibraryW","FreeLibrary","GetModuleFileNameW","GetLastError","GetModuleHandleW","GetProcAddress","GetCommandLineW",
    "ExpandEnvironmentStringsW","ExitProcess","TerminateProcess","GetCurrentProcess","CreateThread",
    "WaitForSingleObject","WaitForSingleObjectEx","WaitForMultipleObjectsEx","GetExitCodeThread","CloseHandle","CreateFileW","ReadFile","CreateEventW","GetTickCount"]);
  imports("kernelbase",["GetCurrentApplicationUserModelId","CompareStringOrdinal","GlobalReAlloc","FormatMessageW","DeleteFileW","GetLocaleInfoEx","RegGetValueW",
    "GetUserDefaultLCID"]);
  imports("ntdll",["RtlFindActivationContextSectionString","RtlReleaseActivationContext","RtlCreateActivationContext",
    "RtlActivateActivationContext","RtlDeactivateActivationContext","RtlUpcaseUnicodeChar","RtlCaptureStackBackTrace"]);
  const errorExports=[...errorInfo,...errorInfo.map(name=>"Co"+name+"="+name)];
  def("combase",appendExports(legacyComExports,[...errorExports,"PropVariantClear","FreePropVariantArray",
    "CoInitializeEx","CoUninitialize","CoCreateGuid","CoWaitForMultipleHandles","CoCreateFreeThreadedMarshaler",
    "CoCreateInstance","RoFailFastWithErrorContext","SetRestrictedErrorInfo","GetRestrictedErrorInfo","RoOriginateError",
    "RoOriginateErrorW","RoGetMatchingRestrictedErrorInfo","CreateStreamOnHGlobal","GetHGlobalFromStream","CoGetApartmentType",
    "RoTransformError","RoOriginateLanguageException","RoGetAgileReference","CoGetObjectContext","CoRegisterMessageFilter",
    "OleInitialize","OleUninitialize","OleGetClipboard","RegisterDragDrop","RevokeDragDrop",
    "CoGetCallContext","CoSwitchCallContext","CoImpersonateClient","CoRevertToSelf",
    "CoMarshalInterface","CoReleaseMarshalData","CoUnmarshalInterface","RoCaptureErrorContext",
    "CoIncrementMTAUsage","CoDecrementMTAUsage",
    "RoGetErrorReportingFlags","RoSetErrorReportingFlags","RoReportUnhandledError","RoFailFastWithErrorContextInternal2",
    "IIDFromString","PropVariantCopy",
    ...["HICON","CLIPFORMAT","HBITMAP","HPALETTE"].flatMap(type=>
      ["Size","Marshal","Unmarshal","Free"].map(op=>type+"_User"+op)),
    "CoLockObjectExternal","ObjectStublessClient3","ObjectStublessClient4",
    "CoGetInterfaceAndReleaseStream","CoMarshalInterThreadInterfaceInStream",
    "CoEnableCallCancellation","CoDisableCallCancellation","CoCancelCall",
    "IsErrorPropagationEnabled","RoReportFailedDelegate",
    "CoGetContextToken","CoCreateInstanceFromApp","CoGetMarshalSizeMax",
    "RoRegisterActivationFactories","RoRevokeActivationFactories",
    "CoAddRefServerProcess","CoReleaseServerProcess"])
    // Windows.UI.Xaml imports the system design-mode queries by ordinal.
    // Move the colliding synthetic marshal ordinal, preserving named imports.
    .map(entry => entry.replace(/ @(69|86|87|88|90|95|110)$/, (_, n) => " @" + (1000 + Number(n))))
    .concat("CoRegisterClassObject @1123","CoRevokeClassObject @1124",
            "CoResumeClassObjects @1125","CoSuspendClassObjects @1126",
            "CoRegisterInitializeSpy @1121","CoRevokeInitializeSpy @1122","CoGetMalloc @1120","CoBeginProcessEvents @86 NONAME","CoMsgWaitInProcessEvents @87 NONAME","CoEndProcessEvents @88 NONAME",
            "CoHandlePriorityEventsFromMessagePump @111 NONAME","RoIsASTAWorkScheduledAtPriorityOrHigher @133 NONAME",
            "CoSetMessageDispatcher @110 NONAME","CoRegisterServerShutdownDelay @69 NONAME","CoSignalPendingGitRegistrationWaits @95 NONAME",
            "RoRegisterForApartmentShutdown @120","RoUnregisterForApartmentShutdown @121",
            "RoGetApartmentIdentifier @122","RoGetDesignMode @90 NONAME","RoGetDesignModeV2=RoGetDesignMode @157 NONAME"));
  cc(join(here,"error-info.c"),"error-info.obj");
  const gates=process.argv[3]==="--runtime-only" && process.argv[4];
  if (gates) writeDataExchange(work);
  const combase = gates && process.argv[5]==="--calculator-model-test"
    ? join(tests,"calculator-model.c") : join(here,"combase.c");
  cc(combase,"combase.obj","-iquote",here,...(gates ? ["-DEXECUTE_WINRT_RUNTIME_CATALOG"] : []));
  cc(join(here,"free-threaded-marshaler.c"),"free-threaded-marshaler.obj");
  cc(join(here,"marshal-interface.c"),"marshal-interface.obj");
  cc(join(here,"user-marshal.c"),"user-marshal.obj");
  cc(join(here,"hglobal-stream.c"),"hglobal-stream.obj");
  dll("combase","combase.obj","error-info.obj","free-threaded-marshaler.obj","marshal-interface.obj","hglobal-stream.obj","user-marshal.obj",
    "kernel32.lib","kernelbase.lib","ntdll.lib",...(gates ? [resolve(gates)] : []));
  def("wintypes",["RoParseTypeName @10","DllGetActivationFactory @11"]);
  writeVectors(work);
  writeMaps(work);
  cc(join(here,"wintypes.c"),"wintypes.obj");
  dll("wintypes","wintypes.obj","combase.lib","kernel32.lib");
  imports("api-ms-win-core-com-l1-1-0",["CoInitializeEx","CoTaskMemRealloc","CoTaskMemFree","StringFromGUID2"]);
  const ole32Exports=appendExports(legacyOleExports,errorInfo,"combase");
  ole32Exports.push("CreateILockBytesOnHGlobal @10","GetHGlobalFromILockBytes @11","StgCreateDocfileOnILockBytes @12");
  ole32Exports.push("PropVariantClear=combase.PropVariantClear @13","FreePropVariantArray=combase.FreePropVariantArray @14");
  ole32Exports.push("CoInitializeEx=combase.CoInitializeEx @15","CoUninitialize=combase.CoUninitialize @16");
  ole32Exports.push("CoCreateGuid=combase.CoCreateGuid @17");
  ole32Exports.push("CoWaitForMultipleHandles=combase.CoWaitForMultipleHandles @18");
  ole32Exports.push("CoCreateFreeThreadedMarshaler=combase.CoCreateFreeThreadedMarshaler @19");
  ole32Exports.push("CoCreateInstance=combase.CoCreateInstance @20");
  ole32Exports.push("CreateStreamOnHGlobal=combase.CreateStreamOnHGlobal @21");
  ole32Exports.push("GetHGlobalFromStream=combase.GetHGlobalFromStream @22");
  ole32Exports.push("CoGetApartmentType=combase.CoGetApartmentType @23");
  ole32Exports.push("ReleaseStgMedium @24");
  ole32Exports.push("RoGetAgileReference=combase.RoGetAgileReference @25");
  ole32Exports.push("CoGetObjectContext=combase.CoGetObjectContext @26");
  ole32Exports.push("CoRegisterMessageFilter=combase.CoRegisterMessageFilter @27");
  ole32Exports.push("OleInitialize=combase.OleInitialize @28");
  ole32Exports.push("OleUninitialize=combase.OleUninitialize @29");
  ole32Exports.push("OleGetClipboard=combase.OleGetClipboard @30");
  ole32Exports.push("RegisterDragDrop=combase.RegisterDragDrop @31");
  ole32Exports.push("RevokeDragDrop=combase.RevokeDragDrop @32");
  ole32Exports.push("OleConvertOLESTREAMToIStorage @33");
  ole32Exports.push("CoGetCallContext=combase.CoGetCallContext @34","CoSwitchCallContext=combase.CoSwitchCallContext @35",
    "CoImpersonateClient=combase.CoImpersonateClient @36","CoRevertToSelf=combase.CoRevertToSelf @37");
  ole32Exports.push("CoMarshalInterface=combase.CoMarshalInterface @38",
    "CoReleaseMarshalData=combase.CoReleaseMarshalData @39","CoUnmarshalInterface=combase.CoUnmarshalInterface @40");
  ole32Exports.push("CoIncrementMTAUsage=combase.CoIncrementMTAUsage @41",
    "CoDecrementMTAUsage=combase.CoDecrementMTAUsage @42");
  ole32Exports.push("CreateBindCtx @43");
  ole32Exports.push("CoGetInterfaceAndReleaseStream=combase.CoGetInterfaceAndReleaseStream @44",
    "CoMarshalInterThreadInterfaceInStream=combase.CoMarshalInterThreadInterfaceInStream @45");
  ole32Exports.push("CoEnableCallCancellation=combase.CoEnableCallCancellation @46",
    "CoDisableCallCancellation=combase.CoDisableCallCancellation @47","CoCancelCall=combase.CoCancelCall @48");
  ole32Exports.push("IIDFromString=combase.IIDFromString @49");
  ole32Exports.push("CoRegisterClassObject=combase.CoRegisterClassObject @50",
    "CoRevokeClassObject=combase.CoRevokeClassObject @51",
    "CoResumeClassObjects=combase.CoResumeClassObjects @52",
    "CoSuspendClassObjects=combase.CoSuspendClassObjects @53");
  ole32Exports.push("CoInitialize @54");
  ole32Exports.push("CoGetContextToken=combase.CoGetContextToken @55");
  ole32Exports.push("CoGetMarshalSizeMax=combase.CoGetMarshalSizeMax @56");
  ole32Exports.push("CoRegisterInitializeSpy=combase.CoRegisterInitializeSpy @57");
  ole32Exports.push("CoRevokeInitializeSpy=combase.CoRevokeInitializeSpy @58");
  ole32Exports.push("CoCreateInstanceFromApp=combase.CoCreateInstanceFromApp @59");
  def("ole32",ole32Exports);
  writeFileSync(join(work,"ole32-fixture.c"),"void execute_forward_fixture_anchor(void) {}\n");
  cc("ole32-fixture.c","ole32-fixture.obj");
  cc(join(here,"lockbytes.c"),"lockbytes.obj");
  cc(join(here,"release-medium.c"),"release-medium.obj");
  const winePath = resolve(here, "../../../vendor/wine");
  const ole=readText(join(winePath,"dlls/ole32/compobj.c"));
  const init=indexOf(ole,"HRESULT WINAPI CoInitialize(LPVOID lpReserved)");
  writeFileSync(join(work,"wine-ole-init.c"),ole.slice(0,indexOf(ole,"#include"))+
    '#define _OLE32_\n#include <windows.h>\n#include <ole2.h>\n'+ole.slice(init,indexOf(ole,"\n}",init)+2));
  cc("wine-ole-init.c","wine-ole-init.obj");
  writeCompoundStorage(winePath, work);
  writeOleConversion(winePath, work);
  const bindContext = readText(join(winePath, "dlls/ole32/bindctx.c"));
  const bindStart = indexOf(bindContext, "#define  BINDCTX_FIRST_TABLE_SIZE");
  const bindEnd = indexOf(bindContext, "\n}", indexOf(bindContext, "HRESULT WINAPI CreateBindCtx(")) + 2;
  const growStart = indexOf(bindContext, "static HRESULT BindCtxImpl_ExpandTable(BindCtxImpl *This)\n", bindStart);
  const growEnd = indexOf(bindContext, "\n}", growStart) + 2;
  writeFileSync(join(work, "wine-bind-context.inc"),
    bindContext.slice(0, indexOf(bindContext, "#include")) + bindContext.slice(bindStart, growStart) +
    "#include \"bind-context-grow.h\"\n" + bindContext.slice(growEnd, bindEnd));
  // The AMD64 interpreter maps its guest stacks up front.
  const storageFlags = ["-mno-stack-arg-probe", "-ffunction-sections", "-fdata-sections",
    "-idirafter", join(winePath, "include"), "-iquote", join(winePath, "dlls/ole32")];
  cc(join(here, "compound-storage.c"), "compound-storage.obj", ...storageFlags);
  // Keep Wine's aligned memset out of the storage compiler's alias analysis.
  cc(join(here, "compound-storage-crt.c"), "compound-storage-crt.obj", ...storageFlags);
  cc(join(here, "compound-storage-stream.c"), "compound-storage-stream.obj", ...storageFlags);
  cc(join(here, "bind-context.c"), "bind-context.obj", ...storageFlags, "-iquote", here);
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
    "/out:ole32.dll","/implib:ole32.lib","/def:ole32.def","wine-ole-init.obj","lockbytes.obj","compound-storage.obj",
    "compound-storage-stream.obj","compound-storage-crt.obj","release-medium.obj","bind-context.obj",
    "kernel32.lib","kernelbase.lib","ntdll.lib","api-ms-win-core-com-l1-1-0.lib");
  if (process.argv.includes("--runtime-only")) {
    copyFileSync(join(work,"combase.dll"),join(out,"combase.dll"));
    copyFileSync(join(work,"wintypes.dll"),join(out,"wintypes.dll"));
    copyFileSync(join(work,"ole32.dll"),join(out,"ole32.dll"));
    return;
  }
  imports("api-ms-win-core-winrt-l1-1-0",ro);
  imports("api-ms-win-core-winrt-string-l1-1-0",strings);
  def("execute-winrt-fixture",["DllGetActivationFactory","ExecuteFixtureGetLiveCount"]);
  cc(join(tests,"server.c"),"server.obj");
  dll("execute-winrt-fixture","server.obj","kernel32.lib","api-ms-win-core-winrt-string-l1-1-0.lib");
  def("execute-winrt-no-factory",["ExecuteFixtureGetLiveCount"]);
  dll("execute-winrt-no-factory","server.obj","kernel32.lib","api-ms-win-core-winrt-string-l1-1-0.lib");
  copyFileSync(join(tests,"activate.manifest"),join(work,"activate.manifest"));
  writeFileSync(join(work,"activate.rc"),'2 24 "activate.manifest"\n');
  run("rc","/fo","activate.res","activate.rc");
  cc(join(tests,"fixture.c"),"fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/manifest:no",
    "/out:winrt-activate.exe","fixture.obj","activate.res","kernel32.lib","ntdll.lib",
    "api-ms-win-core-winrt-l1-1-0.lib","api-ms-win-core-winrt-string-l1-1-0.lib",
    "api-ms-win-core-com-l1-1-0.lib","ole32.lib");
  def("combase",appendExports([...legacyComExports,"ExecuteInstallWinRtPackageCatalog"],errorExports));
  cc(join(here,"combase.c"),"combase-package.obj","-DEXECUTE_WINRT_PACKAGE_CATALOG");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:combase-package.dll","/implib:combase-package.lib","/def:combase.def",
    "combase-package.obj","error-info.obj","kernel32.lib","kernelbase.lib","ntdll.lib");
  cc(join(tests,"package-fixture.c"),"package-fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/manifest:no",
    "/out:winrt-package-fixture.exe","package-fixture.obj","activate.res","kernel32.lib","ntdll.lib",
    "combase-package.lib","api-ms-win-core-winrt-l1-1-0.lib","api-ms-win-core-winrt-string-l1-1-0.lib");
  // A different private DLL name ensures the single-participant lab cannot
  // be selected as the ordinary COMBASE or package activation capsule.
  def("combase-apartment-fixture",[...apartments,"RoInitialize","RoUninitialize","ExecuteClaimComApartmentFixture"]);
  cc(join(here,"combase.c"),"combase-apartment.obj","-DEXECUTE_WINRT_APARTMENT_FIXTURE");
  dll("combase-apartment-fixture","combase-apartment.obj","kernel32.lib","kernelbase.lib","ntdll.lib");
  // The explicit claim and Ro methods import the laboratory DLL; the
  // ordinary COM/OLE imports below use fixture-only ABI-matched forwards;
  // the COM API-set still resolves its real COMBASE name per guest schema.
  def("ole32",["CoInitializeEx=combase-apartment-fixture.CoInitializeEx",
    "CoUninitialize=combase-apartment-fixture.CoUninitialize"]);
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
    "/out:ole32-apartment.dll","/implib:ole32-apartment.lib","/def:ole32.def","ole32-fixture.obj");
  def("combase",["CoGetApartmentType=combase-apartment-fixture.CoGetApartmentType"]);
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
    "/out:combase-apartment-forward.dll","/def:combase.def","ole32-fixture.obj");
  imports("api-ms-win-core-com-l1-1-0",["CoGetApartmentType"]);
  cc(join(tests,"apartment-fixture.c"),"apartment-fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/manifest:no",
    "/out:winrt-apartment-fixture.exe","apartment-fixture.obj","kernel32.lib","ole32-apartment.lib",
    "api-ms-win-core-com-l1-1-0.lib","combase-apartment-fixture.lib");
  for (const name of ["combase-apartment-fixture.dll","combase-apartment-forward.dll","ole32-apartment.dll","winrt-apartment-fixture.exe","combase-package.dll","winrt-package-fixture.exe","ole32.dll","combase.dll","wintypes.dll","execute-winrt-fixture.dll","execute-winrt-no-factory.dll","winrt-activate.exe"])
    copyFileSync(join(work,name),join(out,name));
}
