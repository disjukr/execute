// SPDX-License-Identifier: MIT
// Compare matched rounds. A ratio of medians can hide a slow reference
// round shared by both builds, particularly for a very short scan.
export function summary(xs) {
  function median(values) {
    const sorted=values.toSorted((a,b)=>a-b);
    return (sorted[(values.length-1)>>1]+sorted[values.length>>1])/2;
  }
  const middle=median(xs);
  return {median:middle,mad:median(xs.map(x=>Math.abs(x-middle)))};
}

export function pairedGaps(timings,reference) {
  const series=new Map(timings.map(({mode,ns})=>[mode,ns]));
  const direct=series.get(reference);
  if (series.size!==timings.length || !direct || direct.some(x=>!Number.isFinite(x) || x<=0))
    throw Error("Missing or invalid direct Wasm samples");
  if (!direct.length) return;
  const names=["tier1","tier3","fixed"];
  const samples=name=>{
    const ns=series.get(name);
    if (ns?.length!==direct.length || ns.some(x=>!Number.isFinite(x) || x<0))
      throw Error("Unmatched samples for "+name);
    return ns;
  };
  const fields=make=>Object.fromEntries(names.map(name=>[name,make(name)]));
  const compare=(a,b,ratio=false)=>summary(a.map((x,i)=>ratio?x/b[i]:x-b[i]));
  const next=name=>"candidate"+name[0].toUpperCase()+name.slice(1);
  const measure=name=>{
    const body=samples(name), total=samples(name+"Dispatch");
    return {bodyNs:summary(body),ratio:compare(body,direct,true),gapNs:compare(body,direct),
      dispatchedNs:summary(total),dispatchedRatio:compare(total,direct,true),boundaryNs:compare(total,body)};
  };
  const result={directNs:summary(direct),baseline:fields(measure)};
  if (timings.some(row=>row.mode.startsWith("candidate"))) {
    result.candidate=fields(name=>measure(next(name)));
    result.change=fields(name=>{
      const before=samples(name),after=samples(next(name));
      const total=samples(name+"Dispatch"),other=samples(next(name)+"Dispatch");
      const delta=after.map((x,i)=>x-before[i]);
      return {bodyNs:summary(delta),ratio:summary(delta.map((x,i)=>x/direct[i])),
        dispatchedNs:compare(other,total),boundaryNs:summary(delta.map((x,i)=>other[i]-total[i]-x)),
        faster:delta.filter(x=>x<0).length};
    });
  }
  return result;
}
