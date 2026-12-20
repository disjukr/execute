/* USER32 integer helpers, shared with the WoW64 window implementation.
 * Like Wine user32/dialog.c, route text through the actual child control.
 * Native USER32 reads up to 46 UTF-16 characters and accepts folded digits.
 * The numeric prefix and the success flag carry distinct information. */
static HWND dialog_integer_item(HWND parent,INT id)
{
    HWND item=GetDlgItem(parent,id);
    if (!item) SetLastError(ERROR_CONTROL_ID_NOT_FOUND);
    return item;
}

UINT WINAPI GetDlgItemInt(HWND parent,INT id,BOOL *translated,BOOL is_signed)
{
    WCHAR text[47],folded[ARRAYSIZE(text)];
    if (translated) *translated=FALSE;
    HWND item=dialog_integer_item(parent,id);
    if (!item) return 0;
    INT length=GetWindowTextW(item,text,ARRAYSIZE(text));
    if (length<=0 || length>=ARRAYSIZE(text)) return 0;
    if (FoldStringW(MAP_FOLDDIGITS,text,length,folded,ARRAYSIZE(folded))!=length) return 0;
    INT index=0;
    while (index<length && folded[index]==L' ') ++index;
    BOOL negative=is_signed && index<length && (folded[index]==L'-' || folded[index]==0x2212);
    if (negative) ++index;
    const INT first=index;
    UINT value=0;
    const UINT limit=is_signed ? (UINT)INT_MAX+negative : UINT_MAX;
    while (index<length && folded[index]>=L'0' && folded[index]<=L'9') {
        UINT digit=folded[index++]-L'0';
        if (value>(limit-digit)/10) return 0;
        value=value*10+digit;
    }
    if (index==first) return 0;
    /* On Windows the exact INT_MIN text yields its bits but translation
     * still fails. A longer, overflowing prefix yields zero. */
    if (negative && value>(UINT)INT_MAX) return index==length ? value : 0;
    if (translated) *translated=index==length;
    return negative ? 0u-value : value;
}

BOOL WINAPI SetDlgItemInt(HWND parent,INT id,UINT value,BOOL is_signed)
{
    HWND item=dialog_integer_item(parent,id);
    if (!item) return FALSE;
    WCHAR text[12],*out=text+ARRAYSIZE(text);
    BOOL negative=is_signed && (INT)value<0;
    /* Native USER32 formats signed INT_MIN as "-0". */
    if (negative) value=(0u-value)&INT_MAX;
    *--out=0;
    do {
        *--out=L'0'+value%10;
        value/=10;
    } while (value);
    if (negative) *--out=L'-';
    SetWindowTextW(item,out);
    return TRUE;
}
