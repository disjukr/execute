import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

export function writeKernelbaseSort(wine,work,wineFunction,section) {
  const name = "dlls/kernelbase/locale.c";
  const path = join(wine,name);
  const data = readFileSync(join(wine,"nls/sortdefault.nls"));
  // Follow Wine load_sortdefault_nls over its pinned binary table.
  const sortIds = data.readUInt32LE(12);
  const guidCount = data.readUInt32LE(sortIds+4);
  const guids = sortIds+8;
  const expansionHeader = guids+guidCount*36;
  const expansions = expansionHeader+4;
  const compressionHeader = expansions+data.readUInt32LE(expansionHeader)*4;
  const compressionCount = data.readUInt32LE(compressionHeader);
  const compressions = compressionHeader+4;
  const compressionData = compressions+compressionCount*24;
  const lastCompression = compressionData-24;
  let offset = compressionData+data.readUInt32LE(lastCompression)*2;
  for (let i=0;i<7;++i) offset+=data.readUInt16LE(lastCompression+8+i*2)*Math.floor((i+5)/2)*4;
  const jamo = offset+8+Math.floor(data.readUInt32LE(offset)/2)*4;
  if (!guidCount || !compressionCount || jamo+0x165*8>data.length) throw Error("Invalid Wine sorting table");
  writeFileSync(join(work,"kernelbase-sort-data.nls"),data);

  const functions = names => names.split(" ").map(fn=>wineFunction(path,fn)).join("\n\n");
  const maps = readFileSync(join(work,"kernelbase-charmaps.nls"));
  let mapOffset = 0;
  const mapPointers = Array.from({length:8},()=>{
    const start = mapOffset;
    mapOffset += maps.readUInt16LE(start*2);
    if (mapOffset<=start || mapOffset*2>maps.length) throw Error("Invalid Wine character mapping table");
    return "execute_charmaps + "+(start+1);
  });
  const ctype = data.readUInt32LE(8);
  const languageSort = functions("get_language_sort")
    .replace("        if (current_locale_sort) return current_locale_sort;\n","")
    .replace("    if ((ret = locale_sorts[entry - lcnames_index])) return ret;",
      `    const struct sortguid **cached = &locale_sorts[entry - lcnames_index];
    if ((ret = __atomic_load_n( cached, __ATOMIC_RELAXED ))) return ret;`)
    .replace('RegOpenKeyExW( nls_key, L"Sorting\\\\Ids", 0, KEY_READ, &key )',
      'RegOpenKeyExW( HKEY_LOCAL_MACHINE, L"System\\\\CurrentControlSet\\\\Control\\\\Nls\\\\Sorting\\\\Ids", 0, KEY_READ, &key )')
    .replace("type == REG_SZ)", "type == REG_SZ && size == sizeof(guidstr) && !guidstr[38])")
    .replace("    locale_sorts[entry - lcnames_index] = ret;",
      `    const struct sortguid *expected = NULL;
    if (!__atomic_compare_exchange_n( cached, &expected, ret, FALSE, __ATOMIC_RELAXED, __ATOMIC_RELAXED ))
        ret = expected;`);
  const sortData = `
extern const BYTE execute_sort_data[];
extern const USHORT execute_charmaps[];
extern const struct norm_table execute_normalization;
static const struct norm_table *const norm_info = &execute_normalization;
static const USHORT *const charmaps[NB_CHARMAPS] = { ${mapPointers.join(", ")} };
static const struct
{
    unsigned version, guid_count, compr_count;
    const UINT *keys;
    const struct sortguid *guids;
    const struct sort_expansion *expansions;
    const struct sort_compression *compressions;
    const WCHAR *compr_data;
    const struct jamo_sort *jamo;
    const USHORT *casemap, *ctypes;
    const BYTE *ctype_idx;
} sort =
{
    ${data.readUInt32LE(sortIds)}, ${guidCount}, ${compressionCount},
    (const UINT *)(execute_sort_data + ${data.readUInt32LE(0)}),
    (const struct sortguid *)(execute_sort_data + ${guids}),
    (const struct sort_expansion *)(execute_sort_data + ${expansions}),
    (const struct sort_compression *)(execute_sort_data + ${compressions}),
    (const WCHAR *)(execute_sort_data + ${compressionData}),
    (const struct jamo_sort *)(execute_sort_data + ${jamo}),
    (const USHORT *)(execute_sort_data + ${data.readUInt32LE(4)}),
    (const USHORT *)(execute_sort_data + ${ctype+4}),
    execute_sort_data + ${ctype+data.readUInt16LE(ctype+2)+2},
};`;
  writeFileSync(join(work,"wine-kernelbase-sort-functions.inc"),[
    section(name,"struct sortguid\n","    SCRIPT_CJK_LAST = 239,\n};"),
    section(name,"enum charmaps\n","    NB_CHARMAPS\n};"),
    section(name,"struct norm_table\n","\n};"),
    sortData,
    // Wine resolves an immutable sort-table pointer once per locale and process.
    "static const struct sortguid *locale_sorts[EXECUTE_LCNAME_COUNT];",
    functions("find_sortguid get_sort_locale_name"),
    languageSort,
    functions("GetNLSVersionEx"),
    functions("get_char_weights"),
    '#include "kernelbase-simple-order.h"',
    section(name,"struct sortkey\n","UINT  len;      /* current key length */\n};"),
    section(name,"#define HANGUL_SBASE","#define HANGUL_TCOUNT 28"),
    functions("append_sortkey reverse_sortkey compare_sortkeys append_normal_weights append_nonspace_weights append_expansion_weights find_compression get_compression_weights get_digit_zero_char append_digit_weights append_extra_kana_weights append_hangul_weights")
      .replace("else key->max = 0;", "else { key->max = 0; return; }"),
    section(name,"struct sortkey_state\n","BYTE                   buffer[3 * 128];\n};"),
    functions("init_sortkey_state remove_unneeded_weights free_sortkey_state append_weights compare_string find_substring"),
    functions("casemap casemap_high table_has_high_planes put_utf16 get_char_type map_byterev casemap_string rol get_char_props get_decomposition")
      .replace("RtlUshortByteSwap(", "__builtin_bswap16("),
    functions("put_sortkey get_sortkey map_to_fullwidth nonspace_ignored map_remove_ignored map_to_halfwidth lcmap_string LCMapStringEx LCMapStringW")
      .replace("!src || !srclen || dstlen < 0", "!src || !srclen || dstlen < 0 || (dstlen && !dst)")
      .replace("    if (flags & LCMAP_SORTKEY) return get_sortkey", "    if (srclen > INT_MAX / 8) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }\n    if (flags & LCMAP_SORTKEY) return get_sortkey"),
    functions("CompareStringEx CompareStringW FindNLSStringEx FindNLSString")
      .replace("    if (!get_sort_locale_name( lcid, &locale )) return 0;",`    /* For invariant Latin words and decimal digits, primary order is
     * space, digits, then letters. Keep the Wine path for other weights. */
    if (lcid==LOCALE_INVARIANT && flags==NORM_IGNORECASE && str1 && str2 &&
        (unsigned)len1<=INT_MAX/8 && (unsigned)len2<=INT_MAX/8)
    {
        int j;
        for (j=0;j<len1 && j<len2;j++)
        {
            unsigned a=str1[j],b=str2[j];
            if (a>='A' && a<='Z') a+=32;
            if (b>='A' && b<='Z') b+=32;
            if (!(a==' ' || (a>='0' && a<='9') || (a>='a' && a<='z')) ||
                !(b==' ' || (b>='0' && b<='9') || (b>='a' && b<='z'))) break;
            if (a!=b) return a<b ? CSTR_LESS_THAN : CSTR_GREATER_THAN;
        }
        if (j==len1 && j==len2) return CSTR_EQUAL;
    }
    if (!get_sort_locale_name( lcid, &locale )) return 0;`)
      .replaceAll("FindNLSStringEx(", "guest_find_nls_string_ex(")
      .replace("    ret = compare_string(", "    if (len1 > INT_MAX / 8 || len2 > INT_MAX / 8)\n    {\n        SetLastError( ERROR_INVALID_PARAMETER );\n        return 0;\n    }\n    if (flags==NORM_IGNORECASE && (ret=simple_ignorecase_order(sortid,str1,len1,str2,len2))) return ret;\n    ret = compare_string(")
      .replace("    if (!src || !srclen || srclen < -1 || !value || !valuelen || valuelen < -1)",
        `    const DWORD directions = FIND_FROMSTART | FIND_FROMEND | FIND_STARTSWITH | FIND_ENDSWITH;
    const DWORD filters = NORM_IGNORECASE | NORM_IGNORENONSPACE | NORM_IGNORESYMBOLS |
        NORM_IGNOREKANATYPE | NORM_IGNOREWIDTH | NORM_LINGUISTIC_CASING |
        LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC;
    const DWORD direction = flags & directions;
    if ((flags & ~(directions | filters)) || (direction & (direction - 1)))
    {
        SetLastError( ERROR_INVALID_FLAGS );
        return -1;
    }
    if (!direction) flags |= FIND_FROMSTART;
    if (!src || !srclen || srclen < -1 || !value || !valuelen || valuelen < -1)`)
      .replace("    return find_substring( sortid, flags, src, srclen, value, valuelen, found );",
        `    if (srclen > INT_MAX / 8 || valuelen > INT_MAX / 8)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return -1;
    }
    if (!valuelen)
    {
        if (found) *found = 0;
        return flags & (FIND_FROMEND | FIND_ENDSWITH) ? srclen : 0;
    }
    int result = find_substring( sortid, flags, src, srclen, value, valuelen, found );
    if (result == -1) SetLastError( ERROR_SUCCESS );
    return result;`),
    // Both ANSI comparisons use LOCALE_USE_CP_ACP.
    functions("CompareStringA")
      .replace("CompareStringA(", "locale_compare_ansi(")
      .replace("WCHAR *buf1W = NtCurrentTeb()->StaticUnicodeBuffer;", "WCHAR buf1W[260];")
      .replace("get_lcid_codepage( lcid, flags )", "CP_ACP")
      .replaceAll("strlen(", "locale_ansi_length("),
    ...["lstrcmpiW","lstrcmpW","lstrcmpA","lstrcmpiA","ChrCmpIW","StrCmpNIW","StrRStrIW"].map(symbol =>
      wineFunction(join(wine,"dlls/kernelbase/string.c"),symbol)
        .replaceAll("GetThreadLocale()", "EXECUTE_DEFAULT_LCID")
        .replaceAll("CompareStringA(", "locale_compare_ansi(")
        .replaceAll("StrCmpNIW(", "locale_compare_prefix(")
        .replaceAll("wcsnlen(", "locale_bounded_length(")),
  ].join("\n\n")
    .replaceAll("lstrlenW(", "locale_wide_length(")
    .replaceAll("wcsncmp(", "locale_wide_compare(")
    .replaceAll("memcpy(", "locale_copy(")
    .replaceAll("memmove(", "locale_move(")
    .replaceAll("memcmp(", "locale_mem_compare(")
    .replaceAll("memset(", "locale_clear("));
}
