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
  const languageSort = functions("get_language_sort")
    .replace("        if (current_locale_sort) return current_locale_sort;\n","")
    .replace("    if ((ret = locale_sorts[entry - lcnames_index])) return ret;","    ret = NULL;")
    .replace('RegOpenKeyExW( nls_key, L"Sorting\\\\Ids", 0, KEY_READ, &key )',
      'RegOpenKeyExW( HKEY_LOCAL_MACHINE, L"System\\\\CurrentControlSet\\\\Control\\\\Nls\\\\Sorting\\\\Ids", 0, KEY_READ, &key )')
    .replace("type == REG_SZ)", "type == REG_SZ && size == sizeof(guidstr) && !guidstr[38])")
    .replace("    locale_sorts[entry - lcnames_index] = ret;\n", "");
  const sortData = `
extern const BYTE execute_sort_data[];
static const struct
{
    unsigned guid_count, compr_count;
    const UINT *keys;
    const struct sortguid *guids;
    const struct sort_expansion *expansions;
    const struct sort_compression *compressions;
    const WCHAR *compr_data;
    const struct jamo_sort *jamo;
} sort =
{
    ${guidCount}, ${compressionCount},
    (const UINT *)(execute_sort_data + ${data.readUInt32LE(0)}),
    (const struct sortguid *)(execute_sort_data + ${guids}),
    (const struct sort_expansion *)(execute_sort_data + ${expansions}),
    (const struct sort_compression *)(execute_sort_data + ${compressions}),
    (const WCHAR *)(execute_sort_data + ${compressionData}),
    (const struct jamo_sort *)(execute_sort_data + ${jamo}),
};`;
  writeFileSync(join(work,"wine-kernelbase-sort-functions.inc"),[
    section(name,"struct sortguid\n","    SCRIPT_CJK_LAST = 239,\n};"),
    sortData,
    functions("find_sortguid get_locale_by_name get_sort_locale_name"),
    languageSort,
    functions("get_char_weights"),
    section(name,"struct sortkey\n","UINT  len;      /* current key length */\n};"),
    section(name,"#define HANGUL_SBASE","#define HANGUL_TCOUNT 28"),
    functions("append_sortkey reverse_sortkey compare_sortkeys append_normal_weights append_nonspace_weights append_expansion_weights find_compression get_compression_weights get_digit_zero_char append_digit_weights append_extra_kana_weights append_hangul_weights")
      .replace("else key->max = 0;", "else { key->max = 0; return; }"),
    section(name,"struct sortkey_state\n","BYTE                   buffer[3 * 128];\n};"),
    functions("init_sortkey_state remove_unneeded_weights free_sortkey_state append_weights compare_string find_substring"),
    functions("CompareStringEx CompareStringW FindNLSStringEx FindNLSString")
      .replaceAll("CompareStringEx(", "guest_compare_string_ex(")
      .replaceAll("CompareStringW(", "guest_compare_string(")
      .replaceAll("FindNLSStringEx(", "guest_find_nls_string_ex(")
      .replace("    ret = compare_string(", "    if (len1 > INT_MAX / 8 || len2 > INT_MAX / 8)\n    {\n        SetLastError( ERROR_INVALID_PARAMETER );\n        return 0;\n    }\n    ret = compare_string(")
      .replace("    return find_substring(", "    if (srclen > INT_MAX / 8 || valuelen > INT_MAX / 8)\n    {\n        SetLastError( ERROR_INVALID_PARAMETER );\n        return -1;\n    }\n    return find_substring("),
    wineFunction(join(wine,"dlls/kernelbase/string.c"),"lstrcmpiW")
      .replace("CompareStringW( GetThreadLocale(),", "guest_compare_string( EXECUTE_DEFAULT_LCID,"),
  ].join("\n\n")
    .replaceAll("lstrlenW(", "locale_wide_length(")
    .replaceAll("wcsncmp(", "locale_wide_compare(")
    .replaceAll("memcpy(", "locale_copy(")
    .replaceAll("memmove(", "locale_move(")
    .replaceAll("memcmp(", "locale_mem_compare(")
    .replaceAll("memset(", "locale_clear("));
}
