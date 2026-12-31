// SPDX-License-Identifier: MIT
// Offline, build-specific MSVC x86 RTTI and callback inventory.
import {readFileSync,writeFileSync,mkdirSync} from "node:fs";
import {createHash} from "node:crypto";
import assert from "node:assert/strict";
import {dirname} from "node:path";

const [, , file="build/tm/runtime/tests/content/tm/TmForever.exe",out="build/tm-map.md"]=process.argv;
const pe=readFileSync(file);
const digest=createHash("sha256").update(pe).digest("hex");
assert.equal(digest,"0e29eee35d4bdd63402949dd34402f67d160b60aadc36dc8cd969a75020b08bc",
  "Unknown TmForever.exe build. Recheck addresses and instruction boundaries.");
const base=pe.readUInt32LE(pe.readUInt32LE(0x3c)+52);
// This image has RVA == file offset through .data's file-backed portion.
const u32=va=>pe.readUInt32LE(va-base);
const hex=n=>"0x"+n.toString(16);
const cstr=va=>pe.toString("ascii",va-base,pe.indexOf(0,va-base));
const name=td=>cstr(td+8).replace(/^\.\?AV/,"").replace(/@@$/,"");
const inText=x=>x>=0x401000 && x<0xc76000;
const inConst=x=>x>=0xc76000 && x<0xe3e000;
const inData=x=>x>=0xe3e000 && x<0xec2000;
const types=new Map();
for(let ptr=0xc76000;ptr<0xe3dffc;ptr+=4) {
  // vftable[-1] points to an x86 CompleteObjectLocator. Select primary tables.
  const col=u32(ptr);
  if(!inConst(col)||!inText(u32(ptr+4))||u32(col)!==0||u32(col+4)!==0) continue;
  const td=u32(col+12),hierarchy=u32(col+16);
  if(!inData(td)||!inConst(hierarchy)||!cstr(td+8).startsWith(".?AV")) continue;
  const n=u32(hierarchy+8),array=u32(hierarchy+12);
  if(!n||n>256||!inConst(array)||!inConst(u32(array))||u32(u32(array))!==td) continue;
  const bases=Array.from({length:n-1},(_,i)=>name(u32(u32(array+4*(i+1)))));
  types.set(name(td),{table:ptr+4,bases});
}
function callback(suffix,callOffset) {
  const type="CCallbackSceneVehicleCar"+suffix;
  const {table}=types.get(type);
  const entry=u32(table+12),call=entry+callOffset;
  assert.equal(pe[call-base],0xe8);
  const target=call+5+pe.readInt32LE(call-base+1);
  assert(inText(target));
  return [type,hex(table),hex(entry),hex(target)].join(" | ");
}
const rows=[...types].filter(([t])=>/^(CTrackMania|CGameRace|CGameCtn(Replay|Ghost|Challenge)|CInput|CSceneVehicle|CCallbackSceneVehicleCar|CGameControlCameraTrackMania)/.test(t))
  .sort(([a],[b])=>a.localeCompare(b,"en"))
  .map(([t,{table,bases}])=>[t,hex(table),bases.join(", ")||"—"].join(" | "));
const report=`# TrackMania Forever · 레이스와 차량 처리

TmForever.exe · PE32 · 기본 주소 ${hex(base)} · SHA-256 ${digest}

저장소 루트에서 \`node dev/inspect-tm.mjs\`로 다시 생성한다. 다른 빌드는 주소를 재확인해야 한다. 아래 주소는 모두 가상 주소다.

## 차량 갱신에서 확인한 두 경로

MSVC RTTI의 주 가상 함수 테이블에서 네 번째 항목을 읽고 각 래퍼의 직접 호출을 따라갔다.

콜백 | 테이블 | 슬롯 3 | 호출 대상
---|---|---|---
${callback("ComputeForces",15)}
${callback("AfterContacts",7)}

- **힘 계산 진입** · 래퍼가 첫 인자의 +0x40에서 객체 포인터를 읽고 두 번째 인자 f32를 넘긴다. 0x852989–0x8529e8은 객체 +0x818 및 +0x824의 연속된 세 값씩을 스택에 보관하고 원래 여섯 칸에 0.0을 쓴다. 누적 벡터 초기화로 보인다. 두 벡터의 물리적 단위와 f32 인자가 시간 간격인지는 미확인이다.
- **접촉 후 처리** · 같은 방식으로 객체를 얻는다. 0x84c269–0x84c27b는 객체 +0x3a0에서 +0x2f8로 168바이트를 복사한다. +0x2e8에 대해 0x848140에서 개수를 얻고 0x471050으로 원소를 조회한다. 0x84c2a4–0x84c2b8은 원소별 +0x1d0에서 +0x16c로 100바이트를 복사한다. 이어 0x84c2ca에서 객체 +0x3a0을 갱신한다. 이전 상태를 보관하는 패턴이지만 원소가 바퀴인지는 확인하지 못했다.

## A01 녹화와 교차 확인한 산술

기존 [P8.2 기록](../pulmu/PROGRESS.md)의 A01 020에는 0x9cc14b에 도달한 사례가 있다. 0x9cc14b–0x9cc162에서 a=ESI, p=EDI인 f32 배열 두 개로 다음 값을 계산한다. x87 단정밀도, 최근접 반올림 및 정상 범위 입력을 전제로 한다.

    d = ((a[1]*p[1] + a[0]*p[0]) + a[2]*p[2]) + a[3]
    if d < 0: return 0
    else: continue at 0x9cc184

0x9cc166–0x9cc175는 0과 비교한 x87 상태를 검사한다. 이 식은 평면의 어느 쪽인지 구분하는 형태다. 이 구간을 차량 충돌에 쓰는지, 렌더링에 쓰는지, 위 콜백에서 직접 호출하는지는 미확인이다.

## 관련 타입과 기반 클래스

이 빌드에서 주 테이블이 있는 클래스 이름 ${types.size}개 중 레이스·입력·차량·기록 관련 접두어로 ${rows.length}개를 골랐다. 마지막 열은 RTTI의 기반 클래스 목록이다. 입력 → 레이스 → 차량 → 기록은 조사 순서이며, 콜백 실행 순서나 해당 모드의 실제 사용을 보장하지 않는다.

클래스 | 주 테이블 | 기반 클래스
---|---|---
${rows.join("\n")}
`;
mkdirSync(dirname(out),{recursive:true});
writeFileSync(out,report);
