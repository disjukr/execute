#include <windows.h>
#define ELSCOREAPI
#include <elscore.h>
#include <elssrvc.h>

struct feature { DWORD pair; WORD offset, count; };
struct score { WORD language, weight; };
#include "language-profiles.inc"

NTSYSAPI WCHAR NTAPI RtlDowncaseUnicodeChar(WCHAR);
static WCHAR plain[]=L"text/plain", category[]=L"Language Detection";
static WCHAR *types[]={plain};
static BYTE service_tag, bag_tag;

static BOOL matches(const WCHAR *filter, const WCHAR *value)
{
    return !filter || CompareStringOrdinal(filter,-1,value,-1,TRUE)==CSTR_EQUAL;
}

HRESULT WINAPI MappingGetServices(MAPPING_ENUM_OPTIONS *options, MAPPING_SERVICE_INFO **out, DWORD *count)
{
    if (!out || !count || (options && options->Size!=sizeof(*options))) return E_INVALIDARG;
    *out=NULL;
    *count=0;
    if (options && ((options->pGuid && !InlineIsEqualGUID(options->pGuid,&ELS_GUID_LANGUAGE_DETECTION)) ||
        !matches(options->pszCategory,category) || !matches(options->pszInputContentType,plain) ||
        !matches(options->pszOutputContentType,plain) || options->OnlineService==ONLINE_SERVICES ||
        options->ServiceType==HIGHLEVEL_SERVICE_TYPES || options->pszInputLanguage ||
        options->pszOutputLanguage || options->pszInputScript || options->pszOutputScript))
        return HRESULT_FROM_WIN32(ERROR_NO_DATA);
    MAPPING_SERVICE_INFO *service=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*service));
    if (!service) return E_OUTOFMEMORY;
    service->Size=sizeof(*service);
    service->guid=ELS_GUID_LANGUAGE_DETECTION;
    service->pszCategory=category;
    service->pszDescription=category;
    service->ServiceType=LOWLEVEL_SERVICE_TYPES;
    service->prgInputContentTypes=service->prgOutputContentTypes=types;
    service->dwInputContentTypesCount=service->dwOutputContentTypesCount=1;
    service->pContext=&service_tag;
    *out=service;
    *count=1;
    return S_OK;
}

HRESULT WINAPI MappingFreeServices(MAPPING_SERVICE_INFO *service)
{
    if (!service || service->pContext!=&service_tag) return E_INVALIDARG;
    return HeapFree(GetProcessHeap(),0,service) ? S_OK : E_FAIL;
}

static const WCHAR *recognize(const WCHAR *text, DWORD length)
{
    DWORD totals[ARRAYSIZE(languages)]={0}, letters=0;
    WCHAR prev=0,older=0;
    // Bound recognition cost for long documents. The resulting classification
    // describes the entire input range, as in the Windows language service.
    if (length>8192) length=8192;
    for (DWORD i=0;i<=length;++i) {
        WCHAR ch=i==length ? 0 : text[i];
        WORD type;
        if (ch && GetStringTypeW(CT_CTYPE1,&ch,1,&type) && (type&C1_ALPHA)) {
            ++letters;
            ch=RtlDowncaseUnicodeChar(ch);
        } else ch=0;
        if (!prev) {
            prev=ch;
            continue;
        }
        DWORD pair=(((DWORD)prev<<16)|ch) ^ (older*0x9e3779b1u);
        older=ch ? prev : 0;
        prev=ch;
        unsigned left=0,right=ARRAYSIZE(features);
        while (left<right) {
            unsigned mid=left+(right-left)/2;
            const struct feature *feature=&features[mid];
            if (feature->pair<pair) left=mid+1;
            else if (feature->pair>pair) right=mid;
            else {
                for (unsigned j=0;j<feature->count;++j) {
                    const struct score *score=&scores[feature->offset+j];
                    totals[score->language]+=score->weight;
                }
                break;
            }
        }
    }
    unsigned best=0;
    for (unsigned i=1;i<ARRAYSIZE(languages);++i)
        if (totals[i]>totals[best]) best=i;
    return letters>=2 && totals[best] ? languages[best] : NULL;
}

HRESULT WINAPI MappingRecognizeText(MAPPING_SERVICE_INFO *service, LPCWSTR text, DWORD length,
                                    DWORD index, MAPPING_OPTIONS *options, MAPPING_PROPERTY_BAG *bag)
{
    if (!service || service->pContext!=&service_tag || !text || !length || index>=length ||
        !bag || bag->Size!=sizeof(*bag) || bag->pContext ||
        (options && options->Size!=sizeof(*options))) return E_INVALIDARG;
    if (options && (options->pfnRecognizeCallback || options->dwServiceFlag)) return E_NOTIMPL;
    const WCHAR *language=recognize(text,length);
    unsigned n=0;
    if (language) while (language[n]) ++n;
    DWORD size=(n ? n+2 : 1)*sizeof(WCHAR);
    MAPPING_DATA_RANGE *range=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*range)+size);
    if (!range) return E_OUTOFMEMORY;
    range->dwEndIndex=length-1;
    range->pszContentType=plain;
    range->pData=range+1;
    range->dwDataSize=size;
    for (unsigned i=0;i<n;++i) ((WCHAR *)range->pData)[i]=language[i];
    bag->prgResultRanges=range;
    bag->dwRangesCount=1;
    bag->pContext=&bag_tag;
    return S_OK;
}

HRESULT WINAPI MappingFreePropertyBag(MAPPING_PROPERTY_BAG *bag)
{
    if (!bag || bag->pContext!=&bag_tag) return E_INVALIDARG;
    if (!HeapFree(GetProcessHeap(),0,bag->prgResultRanges)) return E_FAIL;
    bag->prgResultRanges=NULL;
    bag->dwRangesCount=0;
    bag->pContext=NULL;
    return S_OK;
}
