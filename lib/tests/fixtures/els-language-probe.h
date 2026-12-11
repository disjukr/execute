#include <elscore.h>
#include <elssrvc.h>

static void check_language_detection(void)
{
    HMODULE dll=LoadLibraryW(L"elscore.dll");
    if (!dll) ExitProcess(220);
    __typeof__(&MappingGetServices) get=(void *)required(dll,"MappingGetServices");
    __typeof__(&MappingRecognizeText) recognize=(void *)required(dll,"MappingRecognizeText");
    __typeof__(&MappingFreeServices) release=(void *)required(dll,"MappingFreeServices");
    __typeof__(&MappingFreePropertyBag) clear=(void *)required(dll,"MappingFreePropertyBag");
    MAPPING_ENUM_OPTIONS options={.Size=sizeof(options),.pGuid=(GUID *)&ELS_GUID_LANGUAGE_DETECTION};
    MAPPING_SERVICE_INFO *service=NULL;
    DWORD count=0;
    if (get(&options,&service,&count)!=S_OK || count!=1 || !service ||
        service->ServiceType!=LOWLEVEL_SERVICE_TYPES) ExitProcess(221);
    const WCHAR *samples[]={L"This is a sentence written in English.",L"안녕하세요. 여기는 서울입니다.",L"12345"};
    const WCHAR *expected[]={L"en",L"ko",L""};
    for (unsigned i=0;i<ARRAYSIZE(samples);++i) {
        MAPPING_PROPERTY_BAG bag={.Size=sizeof(bag)};
        DWORD length=0;
        while (samples[i][length]) ++length;
        if (recognize(service,samples[i],length,0,NULL,&bag)!=S_OK ||
            bag.dwRangesCount!=1 || !bag.prgResultRanges) ExitProcess(222);
        MAPPING_DATA_RANGE *range=bag.prgResultRanges;
        if (range->dwStartIndex || range->dwEndIndex!=length-1 ||
            !mime_equal(range->pData,expected[i]) || range->dwDataSize!=(i==2 ? 2 : 8) ||
            ((WCHAR *)range->pData)[range->dwDataSize/2-1]) ExitProcess(223+i);
        if (clear(&bag)!=S_OK) ExitProcess(226);
    }
    if (release(service)!=S_OK) ExitProcess(227);
}
