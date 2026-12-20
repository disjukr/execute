import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {resolve} from 'node:path';

// Wine's classic toolbar and rebar share the same USER/GDI helpers. Keep
// the layout, HMENU identifiers, notifications, painting and input in the
// pinned controls. The compact DLL registers each class lazily.
export function writeBars(base,write) {
  const source=name=>readFileSync(resolve(base,'../../vendor/wine/dlls',name+'.c'),'utf8').replaceAll('\r\n','\n');
  const controls=source('comctl32/commctrl'), tools=source('user32/uitools');
  function position(text,marker,start=0) {
    const i=text.indexOf(marker,start);
    assert(i>=0,'Missing Wine control source: '+marker);
    return i;
  }
  function extract(text,declaration) {
    const start=position(text,declaration);
    return text.slice(start,position(text,'\n}',start)+2);
  }
  write('wine-bar-helpers.inc',[
    tools.slice(position(tools,'static const signed char LTInnerNormal[]'),position(tools,'#define COLOR_MAX')),
    extract(tools,'static BOOL UITOOLS95_DrawRectEdge('),
    extract(controls,'void COMCTL32_DrawInsertMark('),
    extract(controls,'LRESULT COMCTL32_SetVersion('),
  ].join('\n\n'));

  let toolbar=source('comctl32/toolbar'), rebar=source('comctl32/rebar');
  toolbar=toolbar.slice(position(toolbar,'static HCURSOR hCursorDrag'));
  rebar=rebar.slice(position(rebar,'typedef struct'));
  function omit(start,end,substitute='') {
    const a=position(toolbar,start),b=position(toolbar,end,a+1);
    toolbar=toolbar.slice(0,a)+substitute+toolbar.slice(b);
  }
  // This DLL draws application-supplied image lists. It has neither the
  // common-control bitmap resources nor the customization dialog/registry.
  omit('static void TOOLBAR_DrawMasked(', 'static UINT\nTOOLBAR_TranslateState');
  omit('static void TOOLBAR_Cust_InsertAvailButton','static void\nTOOLBAR_CheckImageListIconSize');
  for (const name of ['CheckImageListIconSize','AddBitmap','Customize','LoadImages','ReplaceBitmap',
    'Save','Restore','SaveRestoreW','SaveRestoreA','DeleteAllButtons']) {
    const pattern=new RegExp('^static [^\\n]*(?:\\n)?TOOLBAR_'+name+'\\s*\\([^;{}]*?\\)\\s*\\{','m');
    const i=toolbar.search(pattern);
    assert(i>=0,'Missing Wine toolbar function '+name);
    toolbar=toolbar.slice(0,i)+toolbar.slice(position(toolbar,'\n}',i)+2);
  }
  toolbar=toolbar
    .replace('static void TOOLBAR_CheckImageListIconSize(TOOLBAR_INFO *infoPtr);','')
    .replace('TOOLBAR_CheckImageListIconSize(infoPtr);','')
    .replace(/return TOOLBAR_(?:AddBitmap|LoadImages)\s*\([^;]*;/g,'return -1;')
    .replace(/return TOOLBAR_(?:ReplaceBitmap|Customize|SaveRestore[AW])\s*\([^;]*;/g,'return FALSE;')
    .replace('TOOLBAR_Customize (infoPtr);','return 0;')
    .replace('LoadCursorW(COMCTL32_hModule, (LPCWSTR)IDC_MOVEBUTTON)','LoadCursorW(NULL, (LPWSTR)IDC_SIZEALL)')
    .replace('return COMCTL32_forward_notify_to_ansi_window(infoPtr->hwndNotify, lpnmh, NULL, NULL);','return 0;')
    .replace('UINT draw_flags = ILD_TRANSPARENT;', 'UINT draw_flags = ILD_NORMAL;')
    .replace('BOOL draw_masked = FALSE;', '')
    .replace('draw_masked = TRUE;', '')
    .replace(/if \(draw_masked\)\s*TOOLBAR_DrawMasked\s*\([^;]*;\s*else\s*/, '')
    .replace('HFONT    hDefaultFont;', '$&\n    HBRUSH   dither;')
    .replace('tbcd.hbrMonoDither = COMCTL32_hPattern55AABrush;', 'tbcd.hbrMonoDither = infoPtr->dither;')
    .replace('LOGFONTW logFont;', 'LOGFONTW logFont = {0};')
    .replace('infoPtr->hDefaultFont = CreateFontIndirectW (&logFont);','$&\n    infoPtr->dither = toolbar_dither();')
    .replace('DeleteObject (infoPtr->hDefaultFont);','$&\n    DeleteObject(infoPtr->dither);')
    .replace('infoPtr = Alloc (sizeof(TOOLBAR_INFO));', '$&\n    if (!infoPtr) return FALSE;')
    .replace('nNewButtons = nOldButtons + nAddButtons;',
      'if (!nAddButtons) return TRUE;\n'+
      '    if (!lpTbb || iIndex > nOldButtons || nAddButtons > INT_MAX - nOldButtons) return FALSE;\n    $&')
    .replace('infoPtr->buttons = ReAlloc(infoPtr->buttons, sizeof(TBUTTON_INFO)*nNewButtons);',
      'TBUTTON_INFO *buttons = ReAlloc(infoPtr->buttons, sizeof(TBUTTON_INFO)*nNewButtons);\n'+
      '    if (!buttons) return FALSE;\n    infoPtr->buttons = buttons;')
    .replaceAll('infoPtr->strings = ReAlloc(infoPtr->strings, sizeof(LPWSTR)*(infoPtr->nNumStrings+1));',
      'if (infoPtr->nNumStrings == INT_MAX) return -1;\n'+
      '        LPWSTR *strings = ReAlloc(infoPtr->strings,sizeof(LPWSTR)*(infoPtr->nNumStrings+1));\n'+
      '        if (!strings) return -1;\n        infoPtr->strings = strings;')
    .replace('c = Alloc(sizeof(IMLENTRY));','if (*cies == INT_MAX) return NULL;\n        $&\n        if (!c) return NULL;')
    .replace('pnies = Alloc((*cies + 1) * sizeof(PIMLENTRY));','$&\n        if (!pnies) { Free(c); return NULL; }');
  // Deleting a button does not require another allocation.
  omit('TBUTTON_INFO *oldButtons = infoPtr->buttons;', '\n    }\n\n    TOOLBAR_LayoutToolbar(infoPtr);',
    'free_string(infoPtr->buttons + nIndex);\n'+
    '        infoPtr->nNumButtons--;\n'+
    '        memmove(infoPtr->buttons+nIndex,infoPtr->buttons+nIndex+1,\n'+
    '                (infoPtr->nNumButtons-nIndex)*sizeof(TBUTTON_INFO));');
  rebar=rebar
    .replace('infoPtr = Alloc (sizeof(REBAR_INFO));', '$&\n    if (!infoPtr) return FALSE;')
    .replace('infoPtr->bands = DPA_Create(8);',
      '$&\n    if (!infoPtr->bands) { SetWindowLongPtrW(hwnd,0,0); Free(infoPtr); return FALSE; }')
    .replace(/COMCTL32_(OpenThemeForWindow|CloseThemeForWindow)\s*\([^;]*;/g,'')
    .replace('COMCTL32_IsThemed (infoPtr->hwndSelf)','FALSE')
    .replace('return COMCTL32_ThemeChanged (infoPtr->hwndSelf, L"Rebar", FALSE, FALSE);',
      'InvalidateRect(infoPtr->hwndSelf,NULL,TRUE); return 0;');
  for (const [name,implementation] of [['toolbar',toolbar],['rebar',rebar]]) {
    const register='VOID\n'+name.toUpperCase()+'_Register (void)';
    const text=implementation.replace(register,'BOOL register_'+name+'_class(void)')
      .replace('RegisterClassW (&wndClass);',
        'wndClass.hInstance = GetModuleHandleW(L"comctl32.dll");\n'+
        '    COMCTL32_RefreshSysColors();\n'+
        '    BOOL success = RegisterClassW(&wndClass) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;'+
        (name==='toolbar' ? '\n    return success;' : ''))
      .replace('mindragy = GetSystemMetrics (SM_CYDRAG);','$&\n    return success;');
    assert(text.includes('BOOL register_'+name+'_class(void)') && text.includes('return success;'));
    write('wine-'+name+'.inc',text);
  }
}
