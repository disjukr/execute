// Private in-memory diagnostic, one instance per opted-in launch.
// This is not the desktop MRU and has no filesystem/registry writer.
export function storageRecentStore(signal) {
  let items=Object.freeze([]);
  /** @param {{path:string,mode:2|3}} update */
  function receive(update) {
    if (!update || typeof update!=="object") return false;
    const {path,mode}=update;
    if (!signal || signal.aborted || (mode!==2 && mode!==3) || typeof path!=="string" ||
        path.length>=260 || !/^[A-Z]:\\.+\.txt$/i.test(path) ||
        path.slice(3).split("\\").some(part=>
          !part || /[:*?"<>|\x00-\x1f]|[. ]$|^(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³]|conin\$|conout\$)(?:[ .]|$)/i.test(part)))
      return false;
    const key=path.toLowerCase();
    const entry=Object.freeze({path,mode});
    items=Object.freeze([entry,...items.filter(item=>item.mode!==mode ||
      item.path.toLowerCase()!==key)].slice(0,32));
    return true;
  }
  return Object.freeze({receive,read:()=>items});
}
