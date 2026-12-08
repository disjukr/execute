export function fixturePickerDispatch(requireProvider, requestProvider) {
  return String.raw`
      if (op===85) {
        ${requireProvider}
        const u32=offset=>Number(core.gather(reply,BigInt(offset),4));
        const pointer=offset=>core.gather(reply,BigInt(offset),8);
        const field=offset=>{
          const ptr=pointer(offset);
          return ptr ? guestString(ptr,true,1024) : undefined;
        };
        const count=u32(4), index=u32(8), capacity=u32(12);
        if (arg>1 || count>32 || index>count || capacity!==260) return 0x80070057;
        const entries=pointer(64), filters=[];
        for (let i=0;i<count;++i) {
          const start=entries+BigInt(16*i);
          const name=core.gather(start,0n,8), pattern=core.gather(start,8n,8);
          filters.push({name:guestString(name,true,1024),pattern:guestString(pattern,true,1024)});
        }
        const requested={
          mode:arg===0?'open':'save',owner:hwnd>>>0,options:u32(0),folder:field(16),
          filename:field(24),title:field(32),defaultExtension:field(40),okLabel:field(48),
          filenameLabel:field(56),filters,filterIndex:index,
        };
        ${requestProvider}
        if (answer.status) return answer.status;
        const dst=pointer(72), {path,flags}=answer;
        if (!dst || !path || path.length>=capacity || path.includes('\0') || flags&~3) return 0x80070057;
        for (let i=0;i<path.length;++i) core.scatter(dst,BigInt(2*i),2,BigInt(path.charCodeAt(i)));
        core.scatter(dst,BigInt(2*path.length),2,0n);
        core.scatter(reply,80n,4,BigInt(flags));
        return 0;
      }`;
}
