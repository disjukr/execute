#include <usp10.h>

static void check_uniscribe(void)
{
    HMODULE module=LoadLibraryW(L"usp10.dll");
    __typeof__(&ScriptItemize) itemize=(void *)required(module,"ScriptItemize");
    __typeof__(&ScriptBreak) breaks=(void *)required(module,"ScriptBreak");
    __typeof__(&ScriptLayout) layout=(void *)required(module,"ScriptLayout");
    __typeof__(&ScriptGetProperties) props=(void *)required(module,"ScriptGetProperties");
    __typeof__(&ScriptGetLogicalWidths) widths=(void *)required(module,"ScriptGetLogicalWidths");
    const SCRIPT_PROPERTIES **table;
    int n,count;
    SCRIPT_ITEM items[8];
    SCRIPT_LOGATTR attrs[5];
    SCRIPT_CONTROL control={0};
    SCRIPT_STATE state={0};
    if (itemize(L"abc",3,1,NULL,NULL,items,&n)!=E_INVALIDARG ||
        itemize(L"abאב",4,8,&control,&state,items,&n)!=S_OK || n!=2 ||
        items[0].iCharPos!=0 || items[0].a.fRTL || items[1].iCharPos!=2 ||
        !items[1].a.fRTL || items[2].iCharPos!=4 || props(&table,&count)!=S_OK ||
        items[1].a.eScript>=count || !table[items[1].a.eScript]->fComplex) ExitProcess(971);
    if (breaks(L"A Bx\x0301",5,&items[0].a,attrs)!=S_OK || !attrs[1].fWhiteSpace ||
        !attrs[2].fSoftBreak || !attrs[3].fCharStop || attrs[4].fCharStop) ExitProcess(972);
    const BYTE levels[]={0,1,1,0};
    int v[4],l[4];
    if (layout(4,levels,v,l)!=S_OK || v[0] || v[1]!=2 || v[2]!=1 || v[3]!=3 || l[2]!=1)
        ExitProcess(973);
    const SCRIPT_VISATTR visual[2]={{.fClusterStart=1},{.fClusterStart=1}};
    const WORD clusters[3]={0,0,1};
    const int advance[2]={14,9};
    if (widths(&items[0].a,3,2,advance,clusters,visual,v)!=S_OK ||
        v[0]!=7 || v[1]!=7 || v[2]!=9 || !FreeLibrary(module)) ExitProcess(974);
}
