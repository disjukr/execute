// Dock the opt-in browser texture snapshot to DComp's transaction lifetime.
// The last committed scene can keep a dropped guest token alive even after
// renderer loss. No new scene can adopt a stale or released token.
export function createDxgiSnapshotRegistry(device) {
  const snapshots=new Map();
  let next=0, references=new Set(), lost=false, disposed=false;
  void device.lost.then(()=>{ lost=true; });
  function collect() {
    for (const [id,snapshot] of snapshots) {
      if (!snapshot.guest && !references.has(id)) {
        snapshots.delete(id);
        snapshot.source?.close();
        snapshot.bitmap.close();
      }
    }
  }
  return Object.freeze({
    async freeze(texture,producer,alphaMode) {
      if (lost || disposed) return 0;
      const snapshot=await device.snapshotTexture2D(texture,producer,alphaMode);
      if (lost || disposed || snapshot.device!==device.device || snapshot.throughSerial<producer || next===0x7fffffff) {
        snapshot.source?.close();
        snapshot.bitmap.close();
        return 0;
      }
      snapshots.set(++next,{source:snapshot.source,bitmap:snapshot.bitmap,guest:true});
      return next;
    },
    drop(id) {
      const snapshot=snapshots.get(id);
      if (!snapshot || !snapshot.guest) return false;
      snapshot.guest=false;
      collect();
      return true;
    },
    accepts(ids) {
      return (!ids.size || !lost) && !disposed && [...ids].every(id=>snapshots.get(id)?.guest);
    },
    source(id) { return snapshots.get(id)?.source; },
    bitmap(id) { return snapshots.get(id)?.bitmap; },
    commitReferences(ids) { references=ids; collect(); },
    dispose() {
      if (disposed) return;
      disposed=true;
      for (const {bitmap,source} of snapshots.values()) {source?.close();bitmap.close();}
      snapshots.clear();
    },
  });
}
