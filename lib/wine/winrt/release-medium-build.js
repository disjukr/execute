import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeReleaseMedium(wine,work) {
  const oleSource=readText(join(wine,"dlls/ole32/ole2.c"));
  const mediumStart=indexOf(oleSource,"void WINAPI ReleaseStgMedium(");
  let medium=oleSource.slice(mediumStart,indexOf(oleSource,"\n}",mediumStart)+2);
  const guard="  if (!pmedium) return;";
  indexOf(medium,guard);
  medium=medium.replace(guard,
    "  if (!pmedium) return;\n"+
    "  BOOL (WINAPI *release_gdi)(HANDLE)=NULL;\n"+
    "  if (!pmedium->pUnkForRelease) {\n"+
    "    if (pmedium->tymed==TYMED_GDI && pmedium->hBitmap) release_gdi=medium_gdi(\"DeleteObject\");\n"+
    "    else if (pmedium->tymed==TYMED_MFPICT && pmedium->hMetaFilePict) release_gdi=medium_gdi(\"DeleteMetaFile\");\n"+
    "    else if (pmedium->tymed==TYMED_ENHMF && pmedium->hEnhMetaFile) release_gdi=medium_gdi(\"DeleteEnhMetaFile\");\n"+
    "    else goto available;\n"+
    "    if (!release_gdi) { SetLastError(ERROR_NOT_SUPPORTED); return; }\n"+
    "  }\n"+
    "available:");
  medium=medium.replace("DeleteObject(pmedium->hBitmap)","release_gdi(pmedium->hBitmap)")
    .replace("DeleteMetaFile(pMP->hMF)","if (pMP) release_gdi(pMP->hMF)")
    .replace("DeleteEnhMetaFile(pmedium->hEnhMetaFile)","release_gdi(pmedium->hEnhMetaFile)");
  writeFileSync(join(work,"wine-release-medium.inc"),medium);
}
