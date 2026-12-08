export const folder="E:\\Scope\\資料";
const key="Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
export const statModes=["present","present","missing","denied"];
export const statExpected=statModes.map(mode=>[folder,mode]);
export const registryExpected=Array.from({length:7},()=>["open","Personal","close"]).flat();

export function fixtureRegistry() {
  let serial=0;
  const events=[], violations=[], handles=new Map();
  function request(pid,req) {
    if (req.op==="registryOpen" && req.handle===0x80000001 && req.path===key && req.access===1) {
      const h=++serial;
      handles.set(h,pid);
      events.push("open");
      return {status:0,values:[h]};
    }
    if (handles.has(req.handle) && handles.get(req.handle)===pid) {
      if(req.op==="registryQuery" && req.name==="Personal" && req.capacity===520){
        const bytes=new Uint8Array(Uint16Array.from(folder+"\0",c=>c.charCodeAt(0)).buffer);
        new Uint8Array(req.buffer).set(bytes);
        events.push("Personal");
        return {status:0,values:[1,bytes.length]};
      }
      if(req.op==="registryClose"){
        handles.delete(req.handle);
        events.push("close");
        return {status:0};
      }
    }
    violations.push([req.op,req.path,req.name]);
    return {status:5};
  }
  return {events,violations,handles,request};
}
