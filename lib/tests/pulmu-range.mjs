// SPDX-License-Identifier: GPL-2.0-or-later
import { statSync } from "node:fs";

// Called only after the fixture server has resolved an allowed asset.
// Ignore requests outside the one closed byte range used by Pulmu.
export function pulmuAssetRange(req,res,file) {
  if (typeof file !== "string" || !/[\\/]pulmu-[a-z0-9-]+-extra\.bin$/.test(file)) return;
  const match = /^bytes=(\d+)-(\d+)$/.exec(req.headers.range);
  if (!match) return;
  const start = Number(match[1]), end = Number(match[2]);
  const size = statSync(file,{throwIfNoEntry:false})?.size;
  if (!size || start > end || end >= size) return;
  res.setHeader("Content-Range","bytes "+start+"-"+end+"/"+size);
  res.setHeader("Content-Length",end-start+1);
  return {start,end};
}
