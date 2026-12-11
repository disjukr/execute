/* SPDX-License-Identifier: GPL-2.0-or-later */

struct analyzer_source {
    IDWriteTextAnalysisSource iface;
    const WCHAR *text;
    UINT32 length;
};
struct analyzer_sink {
    IDWriteTextAnalysisSink iface;
    UINT32 start,script_count,bidi_count,break_count,number_count;
    UINT16 scripts[8];
    UINT8 levels[8];
    DWRITE_LINE_BREAKPOINT breaks[8];
};

static HRESULT WINAPI analyzer_source_text(IDWriteTextAnalysisSource *iface,UINT32 pos,
    const WCHAR **text,UINT32 *length)
{
    struct analyzer_source *source=(void *)iface;
    *text=pos<source->length ? source->text+pos : NULL;
    *length=*text ? 1 : 0;
    return S_OK;
}
static DWRITE_READING_DIRECTION WINAPI analyzer_source_direction(IDWriteTextAnalysisSource *iface)
{
    return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
}
static HRESULT WINAPI analyzer_source_number(IDWriteTextAnalysisSource *iface,UINT32 pos,
    UINT32 *length,IDWriteNumberSubstitution **substitution)
{
    struct analyzer_source *source=(void *)iface;
    *length=source->length-pos;
    *substitution=NULL;
    return S_OK;
}

static HRESULT WINAPI analyzer_sink_script(IDWriteTextAnalysisSink *iface,UINT32 pos,UINT32 length,
    const DWRITE_SCRIPT_ANALYSIS *analysis)
{
    struct analyzer_sink *sink=(void *)iface;
    if (pos!=sink->start+sink->script_count || !length || length>8-sink->script_count) return E_FAIL;
    for (UINT32 i=0;i<length;++i) sink->scripts[sink->script_count++]=analysis->script;
    return S_OK;
}
static HRESULT WINAPI analyzer_sink_bidi(IDWriteTextAnalysisSink *iface,UINT32 pos,UINT32 length,
    UINT8 explicit,UINT8 resolved)
{
    struct analyzer_sink *sink=(void *)iface;
    if (pos!=sink->start+sink->bidi_count || !length || length>8-sink->bidi_count) return E_FAIL;
    for (UINT32 i=0;i<length;++i) sink->levels[sink->bidi_count++]=resolved;
    return S_OK;
}
static HRESULT WINAPI analyzer_sink_breaks(IDWriteTextAnalysisSink *iface,UINT32 pos,UINT32 length,
    const DWRITE_LINE_BREAKPOINT *points)
{
    struct analyzer_sink *sink=(void *)iface;
    if (pos!=sink->start || length>ARRAYSIZE(sink->breaks) || sink->break_count) return E_FAIL;
    for (UINT32 i=0;i<length;++i) sink->breaks[i]=points[i];
    sink->break_count=length;
    return S_OK;
}
static HRESULT WINAPI analyzer_sink_number(IDWriteTextAnalysisSink *iface,UINT32 pos,UINT32 length,
    IDWriteNumberSubstitution *substitution)
{
    struct analyzer_sink *sink=(void *)iface;
    if (pos!=sink->start || length!=4 || substitution) return E_FAIL;
    ++sink->number_count;
    return S_OK;
}

static void check_text_analyzer(IDWriteFactory *factory)
{
    static IDWriteTextAnalysisSourceVtbl source_vtable={
        .GetTextAtPosition=analyzer_source_text,.GetParagraphReadingDirection=analyzer_source_direction,
        .GetNumberSubstitution=analyzer_source_number,
    };
    static IDWriteTextAnalysisSinkVtbl sink_vtable={
        .SetScriptAnalysis=analyzer_sink_script,.SetBidiLevel=analyzer_sink_bidi,
        .SetLineBreakpoints=analyzer_sink_breaks,.SetNumberSubstitution=analyzer_sink_number,
    };
    static const WCHAR mixed[]={L'x',L'A',L'B',0x05d0,0x05d1,0xd83d,0xde00};
    static const WCHAR isolated[]={L'x',L'A',0x2067,0x05d0,0x2069,L'B'};
    static const WCHAR lines[]={L'x',L'A',L' ',L'B',L'\r',L'\n',L'C',0xd83d,0xde00};
    struct analyzer_source source={{&source_vtable},mixed,ARRAYSIZE(mixed)};
    struct analyzer_sink sink={.iface={&sink_vtable},.start=1};
    IDWriteTextAnalyzer *analyzer=NULL;
    IUnknown *identity=NULL;
    if (IDWriteFactory_CreateTextAnalyzer(factory,&analyzer) || !analyzer ||
        IDWriteTextAnalyzer_QueryInterface(analyzer,&IID_IUnknown,(void **)&identity) ||
        identity!=(IUnknown *)analyzer)
        ExitProcess(46);
    IUnknown_Release(identity);
    if (IDWriteTextAnalyzer_AnalyzeScript(analyzer,&source.iface,1,6,&sink.iface) || sink.script_count!=6 ||
        !sink.scripts[0] || sink.scripts[0]!=sink.scripts[1] || !sink.scripts[2] ||
        sink.scripts[0]==sink.scripts[2] || sink.scripts[2]!=sink.scripts[3] || sink.scripts[4]!=sink.scripts[5] ||
        IDWriteTextAnalyzer_AnalyzeBidi(analyzer,&source.iface,1,6,&sink.iface) || sink.bidi_count!=6 ||
        sink.levels[0] || sink.levels[1] || sink.levels[2]!=1 || sink.levels[3]!=1 ||
        sink.levels[4]!=sink.levels[5])
        ExitProcess(47);
    source.text=isolated;
    source.length=ARRAYSIZE(isolated);
    sink.bidi_count=0;
    if (IDWriteTextAnalyzer_AnalyzeBidi(analyzer,&source.iface,1,5,&sink.iface) || sink.bidi_count!=5 ||
        sink.levels[0] || sink.levels[2]!=1 || sink.levels[4])
        ExitProcess(50);
    source.text=lines;
    source.length=ARRAYSIZE(lines);
    if (IDWriteTextAnalyzer_AnalyzeLineBreakpoints(analyzer,&source.iface,1,8,&sink.iface) ||
        sink.break_count!=8 || !sink.breaks[1].isWhitespace ||
        sink.breaks[4].breakConditionAfter!=DWRITE_BREAK_CONDITION_MUST_BREAK ||
        sink.breaks[6].breakConditionAfter!=DWRITE_BREAK_CONDITION_MAY_NOT_BREAK ||
        sink.breaks[7].breakConditionBefore!=DWRITE_BREAK_CONDITION_MAY_NOT_BREAK ||
        IDWriteTextAnalyzer_AnalyzeNumberSubstitution(analyzer,&source.iface,1,4,&sink.iface) || sink.number_count!=1 ||
        IDWriteTextAnalyzer_AnalyzeLineBreakpoints(analyzer,&source.iface,source.length,1,&sink.iface)!=E_INVALIDARG ||
        IDWriteTextAnalyzer_AnalyzeScript(analyzer,&source.iface,MAXDWORD,1,&sink.iface)!=E_INVALIDARG)
        ExitProcess(48);
    IDWriteTextAnalyzer_Release(analyzer);
}
