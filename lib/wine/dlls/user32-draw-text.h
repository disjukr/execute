/* The single-line coordinate/layout rules are adapted from Wine
 * dlls/user32/text.c (Alexandre Julliard, Bill Medland).
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

static BOOL simple_draw_text(WCHAR ch)
{
    /* No context-sensitive scripts, bidi, combining marks, decomposed
     * Hangul, surrogate pairs or formatting controls in the ordinal
     * glyph path. The selected GDI provider still validates each glyph. */
    return (ch>=0x20 && ch<=0x7e) || (ch>=0xac00 && ch<=0xd7a3);
}

static INT unsupported_draw_text(void)
{
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return 0;
}

static BOOL draw_text_long(LONGLONG n)
{
    return n>=LONG_MIN && n<=LONG_MAX;
}

INT WINAPI DrawTextExW(HDC dc,LPWSTR text,INT count,LPRECT rect,UINT flags,LPDRAWTEXTPARAMS params)
{
    const UINT supported=DT_SINGLELINE|DT_CENTER|DT_RIGHT|DT_VCENTER|DT_BOTTOM|
        DT_NOCLIP|DT_EXTERNALLEADING|DT_CALCRECT|DT_NOPREFIX|
        DT_END_ELLIPSIS|DT_WORD_ELLIPSIS;
    /* A measured string with no line breaks or wrapping also fits this
     * path. Wine's DT_EDITCONTROL line-clipping rule doesn't apply to
     * DT_CALCRECT. Vertical alignment requires an explicit single line. */
    if (flags&DT_CALCRECT) {
        flags&=~DT_EDITCONTROL;
        if (!(flags&DT_SINGLELINE)) flags&=~(DT_VCENTER|DT_BOTTOM);
    }
    if (!(flags&(DT_SINGLELINE|DT_CALCRECT)) || (flags&~supported)) return unsupported_draw_text();
    if (!text || !rect || count < -1 || (params && params->cbSize!=sizeof(*params))) return 0;

    TEXTMETRICW metrics;
    if (!GetTextMetricsW(dc,&metrics)) return 0;
    const LONGLONG lh=(LONGLONG)metrics.tmHeight+
        ((flags&DT_EXTERNALLEADING) ? metrics.tmExternalLeading : 0);
    if (lh<=0 || lh>INT_MAX) return 0;
    if (!count && *text) return (INT)lh;

    const BOOL terminated=count==-1;
    if (terminated) {
        count=0;
        while (text[count]) {
            if (count==INT_MAX) return 0;
            ++count;
        }
    }
    for (INT i=0;i<count;i++)
        if (!simple_draw_text(text[i]) || (text[i]=='&' && !(flags&DT_NOPREFIX)))
            return unsupported_draw_text();

    if (terminated && !count) {
        if (flags&DT_CALCRECT) {
            const LONGLONG bottom=(LONGLONG)rect->top+lh;
            if (!draw_text_long(bottom)) return 0;
            rect->right=rect->left;
            rect->bottom=(LONG)bottom;
        }
        return (INT)lh;
    }

    SIZE window_ext,viewport_ext;
    if (GetGraphicsMode(dc)!=GM_COMPATIBLE || !GetWindowExtEx(dc,&window_ext) ||
        !GetViewportExtEx(dc,&viewport_ext) || (window_ext.cy>0)!=(viewport_ext.cy>0))
        return unsupported_draw_text();

    const INT left_margin=params ? params->iLeftMargin : 0;
    const INT right_margin=params ? params->iRightMargin : 0;
    const LONGLONG width=(LONGLONG)rect->right-rect->left-left_margin-right_margin;
    SIZE size;
    INT fit;
    if (!draw_text_long(width)) return 0;
    /* Use the same measured segment API as Wine, even for CALCRECT and
     * when the available width is smaller than the full single line. */
    if (!GetTextExtentExPointW(dc,text,count,(INT)width,&fit,NULL,&size))
        return unsupported_draw_text();

    /* Like Wine's TEXT_Ellipsify, retain the three dots even when the
     * clipping rectangle is too narrow for them. Measure the actual
     * replacement before positioning a centered or right-aligned line. */
    WCHAR *shortened=NULL;
    const INT processed=count;
    INT result=0;
    if ((flags&(DT_END_ELLIPSIS|DT_WORD_ELLIPSIS)) && size.cx>width && count) {
        if (width<0) fit=0;
        if (fit>INT_MAX-3 || (SIZE_T)fit>SIZE_MAX/sizeof(WCHAR)-3) return 0;
        shortened=HeapAlloc(GetProcessHeap(),0,((SIZE_T)fit+3)*sizeof(WCHAR));
        if (!shortened) return 0;
        for (INT i=0;i<fit;++i) shortened[i]=text[i];
        text=shortened;
        for (;;) {
            text[fit]=text[fit+1]=text[fit+2]=L'.';
            count=fit+3;
            if (!GetTextExtentExPointW(dc,text,count,(INT)width,NULL,NULL,&size)) goto done;
            if (!fit || size.cx<=width) break;
            --fit;
        }
    }

    LONGLONG x=(LONGLONG)rect->left+left_margin,y=rect->top;
    if (flags&DT_CENTER) x=((LONGLONG)rect->left+left_margin+rect->right-right_margin-size.cx)/2;
    else if (flags&DT_RIGHT) x=(LONGLONG)rect->right-size.cx-right_margin;
    if (flags&DT_VCENTER) y+=((LONGLONG)rect->bottom-rect->top)/2-size.cy/2;
    else if (flags&DT_BOTTOM) y=(LONGLONG)rect->bottom-size.cy;

    const LONGLONG bottom=y+lh,height=bottom-rect->top;
    if (!draw_text_long(x) || !draw_text_long(y) || !draw_text_long(bottom) || !draw_text_long(height)) goto done;
    if (flags&DT_CALCRECT) {
        const LONGLONG right=(LONGLONG)rect->left+size.cx+left_margin+right_margin;
        if (!draw_text_long(right)) goto done;
        rect->right=(LONG)right;
        rect->bottom=(LONG)bottom;
    } else if (count && !ExtTextOutW(dc,(INT)x,(INT)y,(flags&DT_NOCLIP) ? 0 : ETO_CLIPPED,rect,text,count,NULL))
        goto done;

    if (params) params->uiLengthDrawn=processed;
    result=height ? (INT)height : 1;
done:
    if (shortened) HeapFree(GetProcessHeap(),0,shortened);
    return result;
}
