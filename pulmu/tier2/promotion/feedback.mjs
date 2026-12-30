// SPDX-License-Identifier: MIT

// A site describes a nomination, not the first label the worker
// eventually publishes. All addresses are relative to its input page.
// These signatures can influence scheduling only. The installation
// path still checks full snapshots, owners, mappings and receipts.
export function passSite(a,b,chunks,roots,head) {
  const origin=a&~4095n;
  const pc=Number(a-origin), peer=Number(b-origin);
  if (!Number.isSafeInteger(peer) || !chunks.has(origin)) return;
  const pages=[];
  for (const [base,region] of chunks) {
    const key=region.channel?.key, offset=Number(base-origin);
    if (!key || !Number.isSafeInteger(offset)) return;
    pages.push([offset,key]);
  }
  const taken=head?.taken ?? (head?.branch ? head.branch-head.visits : -1);
  const bias=taken>=0 && taken<=head.visits && head.visits>0 ?
    Math.round(16*taken/head.visits) : 17;
  let shape=2166136261;
  for (const label of roots) {
    const n=Number(label-origin);
    if (!Number.isSafeInteger(n)) return;
    shape=Math.imul(shape^(n>>>0),16777619);
    shape=Math.imul(shape^Math.floor(n/4294967296),16777619);
  }
  return {pc,peer,pages,bias,shape:shape>>>0};
}

export function samePassSite(a,b) {
  if (!a || !b || a.pc!==b.pc || a.peer!==b.peer || a.shape!==b.shape ||
      a.pages.length!==b.pages.length || Math.abs(a.bias-b.bias)>2 ||
      (a.bias===17)!==(b.bias===17) || Math.sign(a.bias-8)!==Math.sign(b.bias-8)) return false;
  return samePages(a.pages,b.pages);
}

function samePages(left,right) {
  return left.every(([offset,key])=>right.some(([at,id])=>at===offset && key===id));
}

// Attribute each missed profile evaluation to the first incompatible
// input. Do not retain the executable windows in the diagnostic log.
function missedChoice(rows,site,stats) {
  const pair=rows.find(row=>row.pc===site.pc && row.peer===site.peer);
  if (!pair) ++stats.passOtherEdge;
  else if (site.pages.length!==pair.pages.length ||
      !samePages(site.pages,pair.pages))
    ++stats.passOtherPages;
  else if (site.shape!==pair.shape) ++stats.passOtherLabels;
  else ++stats.passOtherBias;
}

export function priorPass(owner,site,stats) {
  if (!site) return;
  const live=owner.choices?.get(site.pc+"/"+site.peer);
  // A new live distribution supersedes an earlier file profile.
  if (live) return samePassSite(site,live) ? live : undefined;
  const rows=owner.channel?.prior?.();
  const prior=rows?.find(row=>samePassSite(site,row));
  if (!prior && stats && rows?.length) missedChoice(rows,site,stats);
  return prior;
}

// One observation per completed comparison. A subsequent restoration
// supersedes a successful trial and includes its recovery cost. Keep
// scalar costs, never an observer, a CPU frame, or executable bytes.
export function passReceipt(origin,site,plan,result,delivery,linkMs) {
  if (!site || !result.selection) return;
  const {budget,applied,facts}=result.selection;
  const setupMs=delivery.setupMs-plan.linkMs+linkMs;
  return {origin,row:{...site,budget,applied,facts,visits:plan.visits,
    setupMs:Math.max(0,setupMs),workerMs:delivery.workerMs,
    before:0,after:0,work:0,recoveryMs:0}};
}

export function recordPass(owner,receipt,reason,trial) {
  if (!owner || !receipt || receipt.closed) return;
  const {row}=receipt;
  const key=row.pc+"/"+row.peer;
  const choices=owner.choices ??= new Map();
  if (reason==="trial" && row.reason) return;
  if (reason!=="trial") receipt.closed=true;
  Object.assign(row,trial,{reason});
  row.netMs=(row.before-row.after)*row.work*1e-6-row.setupMs-row.recoveryMs;
  choices.delete(key);
  if (choices.size>=16) choices.delete(choices.keys().next().value);
  choices.set(key,row);
  owner.channel?.report?.({...row});
  return row;
}
