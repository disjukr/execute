// SPDX-License-Identifier: LGPL-2.1-or-later
import { join } from "node:path";
import { writeFileSync } from "node:fs";
import { readText, indexOf } from "../../build-tools.js";

// Keep Wine's EMF format, record construction and ANSI conversions. In this
// build GDI and the client share one handle table and one address space.
export function prepareEnhancedMetafiles(wine,work,fn) {
  const record=join(wine,"dlls/gdi32/emfdc.c");
  const image=join(wine,"dlls/gdi32/enhmetafile.c");
  const src=readText(record);
  const extract=(from,to)=>src.slice(indexOf(src,from),indexOf(src,to,indexOf(src,from)));
  const rec=name=>fn(record,name);
  const img=name=>fn(image,name);
  const classic=name=>fn(join(wine,"dlls/gdi32/metafile.c"),name);
  const dc=name=>fn(join(wine,"dlls/gdi32/dc.c"),name);
  // Keep the Wine playback transformation and per-enumeration data layout
  // on the caller's side of the ABI, including the pointer-sized handle table.
  const playback=readText(image);
  const enumerate=img("EnumEnhMetaFile");
  const play=img("PlayEnhMetaFileRecord");
  const operation=type=>{
    const start=indexOf(play,"    case EMR_"+type+":");
    const end=indexOf(play,"\n    case ",start);
    return play.slice(start,end).replace(/^(    case EMR_\w+:)/,
      "$1\n      if (mr->nSize < sizeof(EMR"+type+")) return FALSE;");
  };
  const block=(from,to)=>enumerate.slice(indexOf(enumerate,from),indexOf(enumerate,to,indexOf(enumerate,from)));
  writeFileSync(join(work,"wine-metafile-enum.inc"),[
    playback.slice(indexOf(playback,"typedef struct EMF_dc_state"),indexOf(playback,"#define IS_WIN9X")),
    img("EMF_Update_MF_Xform"),
    "static void prepare_emf_dc(HDC hdc, enum_emh_data *info, const ENHMETAHEADER *emh, const RECT *lpRect)",
    "{\n    XFORM savedXform;\n    SIZE vp_size,win_size;\n    POINT vp_org,win_org;",
    block("    info->state.mode = MM_TEXT;", "    ht = (HANDLETABLE*)"),
    "    if (!hdc) return;\n    SetGraphicsMode(hdc,GM_ADVANCED);",
    block("        GetWorldTransform(hdc,", "        mapMode = GetMapMode"),
    "    SetTextColor(hdc,0);\n    SetBkColor(hdc,0xffffff);\n    SetTextAlign(hdc,0);\n"+
    "    SetROP2(hdc,R2_COPYPEN);\n    SetPolyFillMode(hdc,ALTERNATE);\n    SetStretchBltMode(hdc,BLACKONWHITE);",
    block("        if (!IS_WIN9X())","    ret = TRUE;").replaceAll("if (!IS_WIN9X())",""),
  ].join("\n"));
  writeFileSync(join(work,"wine-metafile-play.inc"),[
    "static BOOL play_emf_operation(HDC hdc,const ENHMETARECORD *mr)",
    "{\n    switch(mr->iType) {\n    case EMR_HEADER:\n    case EMR_EOF: break;",
    ...["SETBKMODE","SETBKCOLOR","SETPOLYFILLMODE","SETROP2","SETSTRETCHBLTMODE","SETTEXTALIGN",
        "SETTEXTCOLOR","MOVETOEX","LINETO","RECTANGLE","STRETCHDIBITS","SETDIBITSTODEVICE"].map(operation),
    "    default: SetLastError(ERROR_NOT_SUPPORTED); return FALSE;\n    }\n    return TRUE;\n}",
    img("EMF_PlayEnhMetaFileCallback"),img("PlayEnhMetaFile"),
  ].join("\n"));
  const readers=["GetEnhMetaFileHeader","GetEnhMetaFileBits","GetEnhMetaFileDescriptionW","GetEnhMetaFileDescriptionA"];
  writeFileSync(join(work,"wine-emf.inc"),[
    extract("struct emf\n{","typedef enum"),
    extract("#define HANDLE_LIST_INC","static const RECTL empty_bounds"),
    ...["aligned_size","pad_record","get_dc_emf","dc_attr_handle"].map(rec),
    // Don't publish an incomplete record or wrap the byte count if allocation fails.
    rec("emfdc_record")
      .replace("DWORD len, size;","SIZE_T len, size;")
      .replace(/    emf->emh->nBytes \+= emr->nSize;[\s\S]*?len = emf->emh->nBytes;/,
        "    len = (SIZE_T)emf->emh->nBytes + emr->nSize;\n    if (len > MAXDWORD) return FALSE;\n    size = HeapSize( GetProcessHeap(), 0, emf->emh );")
      .replace("    memcpy(", "    emf->emh->nBytes = len;\n    emf->emh->nRecords++;\n    memcpy("),
    rec("GdiComment").replace("    total =", "    if ((bytes && !buffer) || bytes > MAXDWORD - sizeof(EMRGDICOMMENT)) return FALSE;\n    total ="),
    rec("EMFDC_SetPolyFillMode"),dc("GetPolyFillMode"),
    dc("SetPolyFillMode").replace(/    if \(is_meta_dc.*\n/,""),
    ...["Window","Viewport"].flatMap(target=>[
      rec("EMFDC_Set"+target+"OrgEx"),
      rec("EMFDC_Scale"+target+"ExtEx"),
      // The compact DC derives its transform on use from the current attributes.
      fn(join(wine,"dlls/win32u/mapping.c"),"NtGdiScale"+target+"ExtEx")
        .replace("MAPPING_FixIsotropic( dc );","fix_isotropic(dc->attr);")
        .replace("DC_UpdateXforms( dc );","")
        .replace(/\(dc->attr->(\w+_ext\.c[xy]) \*/g,"((LONGLONG)dc->attr->$1 *"),
      dc("Scale"+target+"ExtEx").replace(/    if \(is_meta_dc.*\n/,""),
      dc("Offset"+target+"OrgEx").replace(/    if \(is_meta_dc.*\n/,"")
        .replace("return NtGdiComputeXformCoefficients( hdc );","return TRUE;"),
    ]),
    ...["emf_reset","EMFDC_DeleteDC"].map(name=>rec(name)
      .replace(/GDI_hdc_not_using_object\( (emf->handles\[\w+\]),.*;/, "GDI_dec_ref_count( $1 );")
      .replace("    CloseHandle( emf->file );","    if (emf->file) CloseHandle( emf->file );")),
    rec("emf_create").replace("GetProcessHeap(), 0, size","GetProcessHeap(), HEAP_ZERO_MEMORY, size"),
    rec("CreateEnhMetaFileW"),
    rec("CreateEnhMetaFileA")
      .replaceAll("strlen(","lstrlenA(")
      .replace("        MultiByteToWideChar( CP_ACP, 0, filename,","        if (!filenameW) return NULL;\n        MultiByteToWideChar( CP_ACP, 0, filename,")
      .replace("        MultiByteToWideChar( CP_ACP, 0, description,","        if (!descriptionW) { HeapFree(GetProcessHeap(),0,filenameW); return NULL; }\n        MultiByteToWideChar( CP_ACP, 0, description,"),
    rec("emf_eof").replaceAll("= emf->emh->rclBounds.", "= (LONGLONG)emf->emh->rclBounds."),
    img("EMF_Create_HENHMETAFILE").replace("if (filesize < emh->nBytes)", "if (!valid_emf_ranges(emh,filesize))"),
    ...["EMF_GetEnhMetaHeader","EMF_Delete_HENHMETAFILE","DeleteEnhMetaFile"].map(img),
    // A guest file may live on a stream-backed volume without mapping support.
    // Retain the same serialized bytes after writing instead of mapping it again.
    rec("CloseEnhMetaFile")
      .replace("RestoreDC( hdc, 1 )", "NtGdiRestoreDC( hdc, 1 )")
      .replace("    HANDLE mapping = 0;", "    DWORD written;")
      .replace(/    if \(emf->file\)  \/\* disk based metafile \*\/[\s\S]*?    emf->emh = NULL;/,
        "    if (emf->file && (!WriteFile(emf->file,emf->emh,emf->emh->nBytes,&written,NULL) || written != emf->emh->nBytes)) return NULL;\n"+
        "    hmf = EMF_Create_HENHMETAFILE(emf->emh,emf->emh->nBytes,FALSE);\n    if (hmf) emf->emh = NULL;"),
    img("SetEnhMetaFileBits").replace("    ENHMETAHEADER *emh", "    if (!buf || bufsize < sizeof(ENHMETAHEADER)) return NULL;\n    ENHMETAHEADER *emh"),
    ...readers.map(name=>img(name).replace("UINT WINAPI "+name,"static UINT read_"+name)),
    img("GetEnhMetaFileW"),img("GetEnhMetaFileA"),
    classic("MF_Create_HMETAFILE").replace("return 0;", "{ free(mh); return 0; }"),
    ...["DeleteMetaFile","get_metafile_bits","GetMetaFileBitsEx"].map(classic),
    classic("SetMetaFileBitsEx").replace("if (!size ||", "if (!lpData || size < sizeof(METAHEADER) ||"),
    // Validate the word count against the volume before allocating. A guest
    // read can complete in chunks, so share the GDI stream reader with fonts.
    classic("MF_ReadMetaFile")
      .replace("DWORD BytesRead, size;", "DWORD size; LARGE_INTEGER length; METAHEADER *resized;")
      .replace(/if\(ReadFile\( hfile, mh,[\s\S]*?BytesRead != size\)/, "if (!gdi_read_bytes(hfile,(BYTE *)mh,size))")
      .replace(/    size = mh->mtSize \* 2;[\s\S]*?BytesRead != size\)/,
        "    if (mh->mtSize < mh->mtHeaderSize || mh->mtSize > MAXDWORD/2 ||\n"+
        "        !GetFileSizeEx(hfile,&length) || length.QuadPart < mh->mtSize * 2) { free(mh); return NULL; }\n"+
        "    size = mh->mtSize * 2;\n    resized = HeapReAlloc(GetProcessHeap(),0,mh,size);\n"+
        "    if (!resized) { free(mh); return NULL; }\n    mh = resized;\n"+
        "    if (!gdi_read_bytes(hfile,(BYTE *)(mh+1),size-sizeof(*mh)))"),
    ...["GetMetaFileW","GetMetaFileA"].map(classic),
    classic("CopyMetaFileW").replace(/WriteFile\(hFile, mh, [^;]+;/,
      "if (!WriteFile(hFile,mh,mh->mtSize*2,&w,NULL) || w != mh->mtSize*2) { CloseHandle(hFile); free(mh); return NULL; }"),
  ].join("\n\n"));
}
