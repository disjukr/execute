/* AMD64 DirectWrite source/sink bindings for Wine Unicode analysis.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <limits.h>
#include <stdint.h>
#include <stdbool.h>
#include "wine-dwrite-list.h"
#include "wine-dwrite-scripts.h"
#include "wine-dwrite-scripts.inc"
#include "wine-dwrite-linebreak.inc"
#include "wine-dwrite-bracket.inc"
#include "wine-dwrite-direction.inc"

struct text_source_context
{
    IDWriteTextAnalysisSource *source;
    UINT32 position, length, consumed;
    const WCHAR *text;
    UINT32 remaining, ch;
    HRESULT status;
};

static HRESULT text_source_context_init(struct text_source_context *ctx,IDWriteTextAnalysisSource *source,
    UINT32 position,UINT32 length)
{
    *ctx=(struct text_source_context){.source=source,.position=position,.length=length};
    return S_OK;
}

static BOOL text_source_peek(struct text_source_context *ctx,WCHAR *unit)
{
    if (ctx->consumed==ctx->length || FAILED(ctx->status)) return FALSE;
    if (!ctx->remaining)
    {
        ctx->status=IDWriteTextAnalysisSource_GetTextAtPosition(ctx->source,ctx->position+ctx->consumed,
            &ctx->text,&ctx->remaining);
        if (FAILED(ctx->status)) return FALSE;
        if (!ctx->remaining || !ctx->text)
        {
            ctx->status=E_INVALIDARG;
            return FALSE;
        }
    }
    *unit=*ctx->text;
    return TRUE;
}

static void text_source_consume(struct text_source_context *ctx)
{
    ++ctx->consumed;
    ++ctx->text;
    --ctx->remaining;
}

static BOOL text_source_get_next_u32_char(struct text_source_context *ctx)
{
    WCHAR first, second;
    if (!text_source_peek(ctx,&first)) return TRUE;
    text_source_consume(ctx);
    ctx->ch=first;
    if (first>=0xd800 && first<=0xdbff && text_source_peek(ctx,&second) &&
        second>=0xdc00 && second<=0xdfff)
    {
        text_source_consume(ctx);
        ctx->ch=0x10000+((first-0xd800)<<10)+(second-0xdc00);
    }
    return FALSE;
}

static UINT32 text_source_get_char_length(const struct text_source_context *ctx)
{
    return ctx->ch>0xffff ? 2 : 1;
}

#define malloc(size) allocate(1,size)
#define TRACE_ON(channel) FALSE
#define FIXME(...) ((void)0)
#include "wine-dwrite-bidi.inc"
#include "wine-dwrite-analysis.inc"
#undef FIXME
#undef TRACE_ON
#undef malloc

static HRESULT WINAPI analyze_number_substitution(IDWriteTextAnalyzer *iface,
    IDWriteTextAnalysisSource *source,UINT32 position,UINT32 length,IDWriteTextAnalysisSink *sink)
{
    if (!length) return S_OK;
    if (!source || !sink || position>UINT32_MAX-length) return E_INVALIDARG;
    while (length)
    {
        IDWriteNumberSubstitution *substitution=NULL;
        UINT32 span=0;
        HRESULT hr=IDWriteTextAnalysisSource_GetNumberSubstitution(source,position,&span,&substitution);
        if (SUCCEEDED(hr))
        {
            if (span>length) span=length;
            hr=span ? IDWriteTextAnalysisSink_SetNumberSubstitution(sink,position,span,substitution) : E_INVALIDARG;
        }
        if (substitution) IDWriteNumberSubstitution_Release(substitution);
        if (FAILED(hr)) return hr;
        position+=span;
        length-=span;
    }
    return S_OK;
}

static HRESULT WINAPI analyzer_no_shaping(IDWriteTextAnalyzer *iface) { return E_NOTIMPL; }

static const IDWriteTextAnalyzerVtbl analyzer_vtable={
    .QueryInterface=dwritetextanalyzer_QueryInterface,
    .AddRef=dwritetextanalyzer_AddRef,
    .Release=dwritetextanalyzer_Release,
    .AnalyzeScript=dwritetextanalyzer_AnalyzeScript,
    .AnalyzeBidi=dwritetextanalyzer_AnalyzeBidi,
    .AnalyzeNumberSubstitution=analyze_number_substitution,
    .AnalyzeLineBreakpoints=dwritetextanalyzer_AnalyzeLineBreakpoints,
    .GetGlyphs=(__typeof__(analyzer_vtable.GetGlyphs))analyzer_no_shaping,
    .GetGlyphPlacements=(__typeof__(analyzer_vtable.GetGlyphPlacements))analyzer_no_shaping,
    .GetGdiCompatibleGlyphPlacements=(__typeof__(analyzer_vtable.GetGdiCompatibleGlyphPlacements))analyzer_no_shaping,
};

static IDWriteTextAnalyzer text_analyzer={&analyzer_vtable};

static IDWriteTextAnalyzer *get_text_analyzer(void)
{
    return &text_analyzer;
}
