// SPDX-License-Identifier: MIT
import test from 'node:test';
import assert from 'node:assert/strict';
import {planComposition,createCompositionGpu,createCompositionUploads,prepareEffectPresentation} from './composition-webgpu.js';

const base={width:320,height:500};
const raster={width:32,height:40,bgra:new Uint8Array(32*40*4)};
const sprite={matrix:[1,0,0,1,12,20],raster,alpha:0.75};
const clip={clip:true,axis:true,quad:[[0,10],[30,10],[30,38],[0,38]]};
const plan=layers=>planComposition(base,layers,()=>null,()=>null,8192);

test('nested axis clips restore scissor and preserve ordered source rectangles',()=>{
  const inner={...clip,quad:[[40,45],[20,45],[20,24],[40,24]]};
  const end={endClip:true};
  const items=plan([clip,inner,sprite,end,sprite,end,sprite]);
  assert.equal(items[0].source,base);
  assert.deepEqual(items.slice(1).map(item=>item.clip),[[20,24,10,14],[0,10,30,28],[0,0,320,500]]);
  assert.deepEqual(items[1].rect,[12,20,32,40]);
  assert.equal(items[1].source,raster);
  assert.equal(items[1].alpha,0.75);
});

test('linearly scaled DXGI video and solid-color snapshots stay on the GPU under a clip',()=>{
  const clip={clip:true,axis:true,quad:[[16,155],[667,155],[667,643],[16,643]]};
  const solid={width:1,height:1,gpuTexture:{}},video={width:652,height:488,gpuTexture:{}};
  const image={snapshot:1,alpha:1,smoothing:true,matrix:[650.9999847412109,0,0,487.99999237060547,16,155]};
  const movie={...image,snapshot:2,matrix:[Math.fround(651/652),0,0,1,16,155]};
  const compose=layer=>planComposition({width:960,height:720},[clip,image,layer,{endClip:true}],
    layer=>layer.snapshot===1 ? solid : video,()=>null,8192);
  const items=compose(movie);
  assert.equal(items[1].source,solid);
  assert.equal(items[2].source,video);
  assert.deepEqual(items[1].rect,[16,155,651,488]);
  assert.deepEqual(items[2].rect,items[1].rect);
  assert.deepEqual(items[2].clip,items[1].rect);
  assert.equal(compose({...movie,smoothing:false}),null);
  assert.equal(compose({...movie,matrix:[0.999,0,0,1,16,155]}),null);
});

test('fall back atomically on unsupported groups, transforms and excessive work',()=>{
  for (const layer of [{blur:2},{groupOpacity:0.5},{...clip,rounded:{}},{endClip:true},
    {...sprite,matrix:[1,0,0,1,12.5,0]}, {...sprite,matrix:[2,0,0,1,0,0]},
    {...sprite,raster:{...raster,effect:{program:new Uint8Array()}}}])
    assert.equal(plan([sprite,layer]),null);
  assert.equal(plan(Array(1024).fill(sprite)),null);
  assert.equal(plan([clip]),null);
  assert.equal(plan([{...sprite,raster:{...raster,width:8193}}]),null);
});

test('an independent effects device only receives transferable snapshot revisions',()=>{
  const bitmap={width:24,height:19};
  const source=Object.freeze({gpuTexture:{},bitmap,width:24,height:19});
  const plan=[{source:base},{source},{source:raster,fx:{}}];
  assert.ok(prepareEffectPresentation(plan,1024));
  assert.equal(plan[0].source,base);
  assert.equal(plan[1].source,bitmap);
  assert.equal(plan[2].source,raster);
  assert.equal(prepareEffectPresentation([{source:{gpuTexture:{}}}],1024),false);
  assert.equal(prepareEffectPresentation([{source}],20),false);
});

test('request an adapter once and ignore an adapter arriving after shutdown',async()=>{
  let count=0,created=false;
  const gpu={async requestAdapter(){
    ++count;
    return {requestDevice(){created=true;}};
  }};
  const compositor=createCompositionGpu(()=>assert.fail(),gpu);
  assert.equal(compositor.paint(),false);
  assert.equal(compositor.paint(),false);
  compositor.dispose();
  await Promise.resolve();
  assert.equal(count,1);
  assert.equal(created,false);
});

test('dispose a device that finished initialization after shutdown',async()=>{
  let disposeCount=0;
  const device={destroy(){disposeCount++;}};
  const gpu={async requestAdapter(){return {async requestDevice(){return device;}};}};
  const compositor=createCompositionGpu(()=>assert.fail(),gpu);
  assert.equal(compositor.paint(),false);
  await Promise.resolve();
  compositor.dispose();
  await Promise.resolve();
  assert.equal(disposeCount,1);
});

test('unavailable adapters leave Canvas in charge',async()=>{
  const compositor=createCompositionGpu(()=>assert.fail(),{async requestAdapter(){return null;}});
  assert.equal(compositor.paint(),false);
  await Promise.resolve();
  assert.equal(compositor.paint(),false);
  compositor.dispose();
});

test('keep an A8 tile in source coordinates and stretch it at draw time',()=>{
  const mask={width:100,height:50,sw:3,sh:3,coverage:new Uint8Array(9),
    color:[1,0,0,0.5],insets:[1,1,1,1]};
  const items=plan([{...sprite,raster:mask}]);
  assert.equal(items[1].source,mask);
  assert.deepEqual(items[1].rect,[12,20,100,50]);
});

test('composition reuses only versioned canvases and invalidates render targets',()=>{
  const calls=[],texture={},canvas={width:12,height:10},version={};
  const transfer=createCompositionUploads({copyExternalImageToTexture(...args){calls.push(args);}});
  transfer.upload(texture,canvas,version);
  transfer.upload(texture,canvas,version);
  assert.equal(calls.length,1);
  transfer.overwrite(texture);
  transfer.upload(texture,canvas,version);
  transfer.upload(texture,canvas,{});
  transfer.upload(texture,canvas);
  transfer.upload(texture,canvas);
  transfer.upload(texture,canvas,version);
  assert.equal(calls.length,6);
});

test('immutable snapshots upload only changed rows including unaligned A8 tiles',()=>{
  const calls=[],texture={};
  const transfer=createCompositionUploads({writeTexture({origin},bytes,{bytesPerRow},extent){
    calls.push([origin,bytes.length,bytesPerRow,extent]);
  }});
  const frame={width:5,height:4,bgra:new Uint8Array(80)};
  transfer.upload(texture,frame);
  transfer.upload(texture,{...frame,bgra:frame.bgra.slice()});
  const bgra=frame.bgra.slice();
  bgra[21]=1; bgra[59]=2;
  transfer.upload(texture,{...frame,bgra});
  assert.deepEqual(calls,[[[0,0],80,20,[5,4]],[[0,1],40,20,[5,2]]]);
  const mask={sw:3,sh:4,coverage:new Uint8Array(13).subarray(1)};
  transfer.upload(texture,mask);
  const coverage=mask.coverage.slice();
  coverage[11]=255;
  transfer.upload(texture,{...mask,coverage});
  assert.deepEqual(calls.at(-1),[[0,3],3,3,[3,1]]);
});

test('opaque BGRX snapshots bypass Canvas conversion without losing layer opacity',()=>{
  const opaque={...raster,opaque:true};
  const items=planComposition(base,[{...sprite,raster:opaque}],()=>assert.fail(),()=>null,4096);
  assert.equal(items[1].source,opaque);
  assert.equal(items[1].alpha,sprite.alpha);
});

test('scratch passes cannot claim immutable atlas and path textures still in use',()=>{
  let copies=0;
  const transfer=createCompositionUploads({writeTexture(){copies++;},copyExternalImageToTexture(){copies++;}});
  const a={},b={},scratch={},path={width:32,height:40,path:[1]},canvas={width:32,height:40};
  const items=planComposition(base,[{...sprite,raster:path}],()=>canvas,()=>null,4096);
  assert.equal(items[1].revision,path);
  transfer.upload(a,raster);
  transfer.upload(b,canvas,path);
  const pool=new Map([['slot',[a,scratch,b]]]);
  const matched=transfer.reserve(pool,new Set([path,raster]));
  assert.deepEqual(pool.get('slot'),[scratch]);
  assert.equal(matched.get(path),b);
  assert.equal(matched.get(raster),a);
  transfer.upload(matched.get(path),canvas,path);
  transfer.upload(matched.get(raster),raster);
  assert.equal(copies,2);
});

test('rounded axis clips retain corner radii until the matching pop',()=>{
  const rounded={...clip,softShape:{matrix:[1,0,0,1,0,10],
    bounds:{radii:[[1,2],[3,4],[5,6],[7,8]]}}};
  const end={endClip:true};
  const items=plan([rounded,clip,sprite,end,end,sprite]);
  assert.deepEqual(items[1].edge,[0,10,30,38,1,3,5,7,2,4,6,8]);
  assert.equal(items[2].edge,undefined);
  assert.equal(plan([rounded,rounded,sprite,end,end])[1].edge.length,24);
  assert.equal(plan([rounded,rounded,rounded,rounded,sprite,end,end,end,end]),null);
});
