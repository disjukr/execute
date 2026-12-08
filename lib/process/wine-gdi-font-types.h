/* SPDX-License-Identifier: GPL-2.0-or-later */
#define LF_FACESIZE 32

typedef uint8_t BYTE;
typedef uint16_t WCHAR;
typedef uint16_t WORD;
typedef int16_t SHORT;
typedef uint32_t DWORD;
typedef uint32_t UINT;
typedef int32_t BOOL;
typedef int32_t INT;
typedef int32_t LONG;
typedef int64_t LONGLONG;

typedef struct {
    LONG lfHeight,lfWidth,lfEscapement,lfOrientation,lfWeight;
    BYTE lfItalic,lfUnderline,lfStrikeOut,lfCharSet;
    BYTE lfOutPrecision,lfClipPrecision,lfQuality,lfPitchAndFamily;
    WCHAR lfFaceName[LF_FACESIZE];
} LOGFONTW;

typedef struct {
    LONG tmHeight,tmAscent,tmDescent,tmInternalLeading,tmExternalLeading;
    LONG tmAveCharWidth,tmMaxCharWidth,tmWeight,tmOverhang,tmDigitizedAspectX,tmDigitizedAspectY;
    WCHAR tmFirstChar,tmLastChar,tmDefaultChar,tmBreakChar;
    BYTE tmItalic,tmUnderlined,tmStruckOut,tmPitchAndFamily,tmCharSet;
    BYTE padding[3];
} TEXTMETRICW;

_Static_assert(sizeof(LOGFONTW)==92 && offsetof(LOGFONTW,lfFaceName)==28 &&
    sizeof(TEXTMETRICW)==60 && offsetof(TEXTMETRICW,tmFirstChar)==44 &&
    offsetof(TEXTMETRICW,tmCharSet)==56,"Wine AMD64 font ABI");

struct wine_gdi_font_resource;
struct wine_gdi_memory_object;
static void wine_gdi_reap_fonts(void);
static void wine_gdi_dispose_fonts(void);
static void wine_gdi_release_dc_font(struct wine_gdi_memory_object *);
