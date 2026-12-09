import { createHash } from 'node:crypto';
import { createProfileRasterContext } from './print-profile/profile-raster-context.mjs';

const digest=bytes=>createHash('sha256').update(bytes).digest('hex');
export const exactPe='c5064d3fcd494e36cbe1ad5b690408ea9f6489c5937d6be13c2ad468618fa95d';
export const exactGdi='a5c217c498bb4b7f53147d71d27b37fa433140a8367719717e8713c522585085';

// Copied only into the isolated Node test worker runtime directory.
export async function admit(config,executable,gdi) {
  if (config?.sha!==exactPe || digest(executable)!==exactPe ||
      digest(gdi)!==exactGdi || !['finish','abort'].includes(config.action)) return null;
  const context=createProfileRasterContext({
    paperWidthTenthMm:254,paperHeightTenthMm:381,margins:{left:42,top:63,right:28,bottom:32},xDpi:18,yDpi:16,
  });
  let owner;
  return {
    async stage(caller,bgrx,alive) {
      if (owner || !alive() || !(bgrx instanceof Uint8Array) ||
          !(bgrx.buffer instanceof ArrayBuffer) || bgrx.byteOffset ||
          bgrx.byteLength!==936 || bgrx.buffer.byteLength!==936) throw Error('Unexpected private page');
      owner=caller;
      let staged=[],published,aborted;
      const writer={
        async write(bytes) {if (!aborted) staged.push(bytes.slice());},
        async close() {
          published=new Uint8Array(staged.reduce((n,part)=>n+part.length,0));
          let offset=0;
          for (const part of staged) {published.set(part,offset);offset+=part.length;}
          staged=[];
        },
        async abort() {aborted=true;staged=[];},
      };
      const doc=context.beginDocument(writer);
      try {
        const page=await context.beginPage(doc);
        page.pixels.set(bgrx);
        await context.endPage(doc,page.page);
        if (published || !staged.length) throw Error('Unexpected private staging state');
        if (!alive() || config.action==='abort') {
          await context.abortDocument(doc,Error('Private fixture discard before finish'));
          return {stagedOnly:true,aborted:aborted===true,pdf:null};
        }
        await context.endDocument(doc);
        return {stagedOnly:true,aborted:false,pdf:published};
      } catch (error) {
        try {await context.abortDocument(doc,error);} catch {}
        throw error;
      }
    },
  };
}
