import assert from "node:assert/strict";

const epoch=116444736000000000n, unit=10000n;
export function utcSamples(stdout) {
  const rows=stdout.trim().split("\n");
  const keys=["nt","zw","k3","kb","yr","mn","dy","dw","hr","mi","sc","ms"];
  assert.equal(rows.length,keys.length,stdout);
  return Object.fromEntries(rows.map((line,i)=>{
    assert.match(line,new RegExp("^"+keys[i]+":[0-9a-f]{16}$"),stdout);
    return [keys[i],BigInt("0x"+line.slice(3))];
  }));
}
function calendar(ms) {
  const d=new Date(ms);
  return [d.getUTCFullYear(),d.getUTCMonth()+1,d.getUTCDate(),d.getUTCDay(),
          d.getUTCHours(),d.getUTCMinutes(),d.getUTCSeconds(),d.getUTCMilliseconds()];
}
const calendarKeys=["yr","mn","dy","dw","hr","mi","sc","ms"];
const filetimeKeys=["nt","zw","k3","kb"];
export function assertExactSamples(values,times) {
  assert.equal(times.length,5,"Only valid output pointers may read the clock");
  assert.deepEqual(filetimeKeys.map(name=>values[name]),times.slice(0,4).map(ms=>epoch+unit*BigInt(ms)));
  assert.deepEqual(calendarKeys.map(name=>Number(values[name])),calendar(times[4]));
}
export function assertLiveSamples(values,start,end) {
  const min=Math.min(start,end),max=Math.max(start,end);
  for (const name of filetimeKeys) {
    const shifted=values[name]-epoch;
    assert.equal(shifted % unit,0n,"The current provider exposes a millisecond clock");
    const ms=Number(shifted / unit);
    assert.ok(ms>=min && ms<=max,"Guest UTC FILETIME is outside the actual browser wall-clock bracket");
  }
  const [yr,mn,dy,dw,hr,mi,sc,ms]=calendarKeys.map(name=>Number(values[name]));
  const date=Date.UTC(yr,mn-1,dy,hr,mi,sc,ms);
  assert.ok(date>=min && date<=max,"GetSystemTime is outside the actual UTC wall-clock bracket");
  assert.equal(new Date(date).getUTCDay(),dw);
}
