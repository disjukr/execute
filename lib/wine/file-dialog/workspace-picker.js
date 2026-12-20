// Opt-in browser provider. Only the supplied workspace adapter is consulted;
// the embedding page must explicitly supply this provider.
const PickFolders = 0x20;
const AllowMultiSelect = 0x200;
const OverwritePrompt = 0x2;
const readonlyReturn = 0x8000;
const badLeaf = /[\\/:*?"<>|\x00-\x1f]|[. ]$|^(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³]|conin\$|conout\$)(?:[ .]|$)/i;
const validLeaf = part => typeof part === "string" && !!part && !badLeaf.test(part);

export function canonicalGuestPath(raw) {
  if (typeof raw !== "string" || !/^[A-Za-z]:\\/.test(raw) || raw.length>=260)
    throw Error("Invalid absolute guest drive path");
  if (raw.length>3 && !raw.slice(3).split("\\").every(validLeaf))
    throw Error("Invalid guest path component");
  return raw[0].toUpperCase()+raw.slice(1);
}

function pathLeaf(path) { return path.length===3 ? path : path.slice(path.lastIndexOf("\\")+1); }
function joinPath(base, leaf) { return (base.endsWith("\\") ? base : base+"\\")+leaf; }
function matchFilter(name,pattern) {
  const folded=name.toLowerCase();
  for (const entry of pattern.split(";")) {
    const spec=entry.trim().toLowerCase();
    if (spec==="*.*") return true;
    // A predictable wildcard scan; don't turn guest text into a regexp.
    let i=0,j=0,star=-1,retry=0;
    while (i<folded.length) {
      if (spec[j]==="*") { star=++j;retry=i;continue; }
      if (spec[j]==="?" || spec[j]===folded[i]) { ++j;++i;continue; }
      if (star<0) break;
      j=star;i=++retry;
    }
    if (i!==folded.length) continue;
    while (spec[j]==="*") ++j;
    if (j===spec.length) return true;
  }
  return false;
}
function element(doc,tag,attrs={},text) {
  const node=doc.createElement(tag);
  for (const [name,value] of Object.entries(attrs)) node.setAttribute(name,value);
  if (text!==undefined) node.textContent=text;
  return node;
}

/** Make an opt-in finite-scoped guest picker provider.
 * workspace.list(folder,signal): [{name,kind:'file'|'directory'}]
 * workspace.stat(path,signal): 'file'|'directory'|undefined (undefined means absent)
 * workspace.canWrite(path,signal): boolean, verifies capability but never writes
 */
export function createWorkspacePicker(workspace,{document:doc=globalThis.document}={}) {
  const ko=doc?.documentElement?.lang==="ko";
  const base=canonicalGuestPath(workspace.root);
  function inside(path,root) {
    const lower=path.toLowerCase(),scope=root.toLowerCase();
    return lower===scope || lower.startsWith(scope.endsWith("\\") ? scope : scope+"\\");
  }
  const inFlight=new Set();
  return async function pick(request,signal) {
    if (signal?.aborted) return {kind:"cancel"};
    if (!["open","save"].includes(request.mode)) throw Error("Unsupported guest picker mode");
    if (inFlight.size) throw Error("A guest picker is already open");
    // Intersect the guest's requested subtree with the provider's workspace.
    // A drive root never grants access outside the configured workspace.
    const requested=request.root===undefined ? base : canonicalGuestPath(request.root);
    const root=inside(base,requested) ? base : requested;
    if (!inside(root,base)) throw Error("Folder root is outside the guest picker workspace");
    const scope=root.toLowerCase();
    function scoped(path) {
      const normalized=canonicalGuestPath(path);
      if (!inside(normalized,root)) throw Error("Path is outside the guest picker workspace");
      return normalized;
    }
    let folder=request.folder ? scoped(request.folder) : root;
    const mine=new AbortController();
    const stop=()=>mine.abort();
    signal?.addEventListener("abort",stop,{once:true});
    const lifetime=mine.signal;
    const mode=request.mode;
    const foldersOnly=mode==="open" && !!(request.options&PickFolders);
    const multiple=mode==="open" && !foldersOnly && !!(request.options&AllowMultiSelect);
    let filterIndex=request.filterIndex;
    let filter=request.filters?.[filterIndex-1];
    const dialog=element(doc,"dialog",{"aria-labelledby":"guest-picker-title","data-guest-picker":mode});
    const caption=element(doc,"h2",{id:"guest-picker-title"},request.title||
      (mode==="save" ? (ko?"다른 이름으로 저장":"Save file") :
        foldersOnly ? (ko?"폴더 선택":"Select folder") : (ko?"파일 열기":"Open file")));
    const path=element(doc,"p",{"data-folder":"","aria-live":"polite"});
    const up=element(doc,"button",{type:"button","data-up":""},ko?"위로":"Up");
    const entries=element(doc,"ul",{"data-entries":"","aria-label":ko?"게스트 파일":"Guest files","aria-busy":"true"});
    const error=element(doc,"p",{role:"status","data-error":""});
    const confirm=element(doc,"section",{"data-overwrite":"",hidden:""});
    const confirmText=element(doc,"p",{"data-overwrite-path":""});
    confirm.append(confirmText);
    const replace=element(doc,"button",{type:"button","data-replace":""},ko?"덮어쓰기":"Replace file");
    const back=element(doc,"button",{type:"button","data-keep":""},ko?"기존 파일 유지":"Keep existing");
    confirm.append(replace,back);
    const file=element(doc,"input",{type:"text",autocomplete:"off","data-filename":""});
    const label=element(doc,"label",{},request.filenameLabel||(ko?"파일 이름":"File name"));
    label.append(file);
    const defaultExt=request.defaultExtension?.replace(/^\./,"");
    const extension=()=>{
      if (validLeaf(defaultExt) && (!filter || matchFilter("file."+defaultExt,filter.pattern)))
        return defaultExt;
      const suffix=/^\*\.([^;*?]+)(?:;|$)/.exec(filter?.pattern)?.[1];
      return validLeaf(suffix) ? suffix : undefined;
    };
    const withExtension=leaf=>{
      const ext=extension();
      return !leaf.includes(".") && ext ? leaf+"."+ext : leaf;
    };
    if (mode==="save" && validLeaf(request.filename)) file.value=withExtension(request.filename);
    label.hidden=mode!=="save";
    const filters=element(doc,"select",{"data-filter":"","aria-label":ko?"파일 형식":"File type"});
    for (const [i,entry] of (request.filters??[]).entries())
      filters.append(element(doc,"option",{value:String(i+1)},entry.name));
    if (filter) filters.value=String(filterIndex);
    filters.hidden=!filter;
    const choose=element(doc,"button",{type:"button","data-choose":""},request.okLabel||
      (mode==="save" ? (ko?"저장":"Save") : foldersOnly ? (ko?"폴더 선택":"Select folder") : (ko?"열기":"Open")));
    const cancel=element(doc,"button",{type:"button","data-cancel":""},ko?"취소":"Cancel");
    dialog.append(caption,path,up,entries,label,filters,error,confirm,choose,cancel);
    doc.body.append(dialog);
    inFlight.add(dialog);
    try {
      return await new Promise((resolve,reject)=>{
        const files=new Map();
        let generation=0, selected=[], anchor=null, active=true, pending=null, busy=false;
        const clean=()=>{
          active=false;
          inFlight.delete(dialog);
          mine.abort();
          signal?.removeEventListener("abort",stop);
          dialog.close();
          dialog.remove();
        };
        const finish=result=>{
          if (!active) return;
          clean();
          if (result.kind==="selected" && filterIndex!==request.filterIndex)
            result.filterIndex=filterIndex;
          resolve(result);
        };
        const fail=reason=>{ if (active) { clean();reject(reason); } };
        const canceled=()=>finish({kind:"cancel"});
        lifetime.addEventListener("abort",canceled,{once:true});
        const acknowledge=()=>{
          pending=null;
          confirm.hidden=true;
          error.textContent="";
          choose.disabled=busy||(mode==="open" && !foldersOnly&&!selected.length);
        };
        function selectEntry(button,event) {
          if (busy||!active) return;
          const keep=multiple && (event.ctrlKey || event.metaKey);
          const buttons=[...files.keys()];
          const from=multiple && event.shiftKey && anchor ? buttons.indexOf(anchor) : -1;
          const to=buttons.indexOf(button);
          if (from<0) anchor=button;
          selected=[];
          buttons.forEach((entry,i)=>{
            const was=keep && entry.getAttribute("aria-pressed")==="true";
            const pressed=from<0 ? (i===to ? !was : was) :
              was || (i>=Math.min(from,to) && i<=Math.max(from,to));
            entry.setAttribute("aria-pressed",String(pressed));
            if (pressed) selected.push(files.get(entry));
          });
          if (mode==="save") file.value=pathLeaf(files.get(button));
          acknowledge();
        }
        async function navigate(wanted) {
          if (!active) return;
          const next=scoped(wanted), version=++generation;
          pending=null;selected=[];anchor=null;files.clear();busy=true;filters.disabled=true;
          acknowledge();
          entries.replaceChildren();
          entries.setAttribute("aria-busy","true");
          try {
            if (await workspace.stat(next,lifetime)!=="directory")
              throw Error("Folder is unavailable in this guest workspace");
            if (!active || version!==generation) return;
            const listing=await workspace.list(next,lifetime);
            if (!active || version!==generation) return;
            if (!Array.isArray(listing)) throw Error("Invalid guest directory listing");
            folder=next;path.textContent=next;up.disabled=next.toLowerCase()===scope;
            for (const entry of listing) {
              if (!validLeaf(entry?.name) || !["file","directory"].includes(entry.kind) ||
                  (entry.kind==="file" && (foldersOnly || (filter && !matchFilter(entry.name,filter.pattern)))))
                continue;
              let candidate;
              try { candidate=scoped(joinPath(next,entry.name)); } catch { continue; }
              const li=element(doc,"li");
              const button=element(doc,"button",{type:"button","data-entry":entry.name,
                  "data-entry-kind":entry.kind},entry.name);
              if (entry.kind==="directory")
                button.addEventListener("click",()=>{ if (!busy) void navigate(candidate); });
              else {
                button.setAttribute("aria-pressed","false");
                files.set(button,candidate);
                button.addEventListener("click",event=>selectEntry(button,event));
                button.addEventListener("dblclick",()=>{
                  if (mode==="open" && selected.includes(candidate)) void accept();
                });
              }
              li.append(button);entries.append(li);
            }
          } catch (err) {
            if (!active || version!==generation) return;
            fail(err);
            return;
          } finally {
            if (active && version===generation) {
              busy=false;filters.disabled=false;entries.setAttribute("aria-busy","false");acknowledge();
            }
          }
        }
        function target() {
          if (mode==="open") return foldersOnly ? folder : selected[0];
          const leaf=file.value;
          if (!validLeaf(leaf)) throw Error(ko?"올바른 파일 이름을 입력하세요.":"Enter a valid guest file name");
          const withSuffix=withExtension(leaf);
          if (leaf!==withSuffix) {
            file.value=withSuffix;
            throw Error(ko?"확장자가 붙은 파일 이름을 확인한 후 다시 저장하세요.":"Review the file name with its extension, then choose Save.");
          }
          if (filter && !matchFilter(leaf,filter.pattern))
            throw Error(ko?"선택한 파일 형식에 맞는 이름을 입력하세요.":"The name does not match the selected file type");
          return scoped(joinPath(folder,leaf));
        }
        async function accept(confirmedPath) {
          if (!active || busy) return;
          busy=true;choose.disabled=true;replace.disabled=true;up.disabled=true;file.disabled=true;filters.disabled=true;
          let keepPrompt=false;
          try {
            const candidate=target();
            if (!candidate) return;
            if (confirmedPath!==undefined && candidate!==confirmedPath)
              throw Error("The file name changed. Confirm the new target.");
            const kind=await workspace.stat(scoped(candidate),lifetime);
            if (!active) return;
            if (mode==="open") {
              if (kind!==(foldersOnly?"directory":"file")) throw Error("The selected guest file is unavailable");
              const result={kind:"selected",path:candidate};
              if (selected.length>1) {
                result.additionalPaths=selected.slice(1);
                for (const path of result.additionalPaths) {
                  const kind=await workspace.stat(scoped(path),lifetime);
                  if (!active) return;
                  if (kind!=="file") throw Error("The selected guest file is unavailable");
                }
              }
              finish(result);
              return;
            }
            if (kind!==undefined && kind!=="file") throw Error("Select a file, not a folder");
            const writable=await workspace.canWrite(scoped(candidate),lifetime);
            if (!active) return;
            if ((request.options&readonlyReturn) && writable!==true)
              throw Error("The guest workspace does not allow writing this file");
            if (kind==="file" && (request.options&OverwritePrompt) && confirmedPath===undefined) {
              pending=candidate;
              confirmText.textContent=ko?candidate+" 파일을 덮어쓸까요?":"Replace "+candidate+"?";
              confirm.hidden=false;
              keepPrompt=true;
              replace.disabled=false;
              replace.focus();
              return;
            }
            finish({kind:"selected",path:candidate,writable:writable===true,
              overwriteConfirmed:kind==="file" && confirmedPath===candidate});
          } catch (err) {
            if (active) {
              pending=null;confirm.hidden=true;
              error.textContent=err instanceof Error ? err.message : String(err);
            }
          } finally {
            if (active) {
              busy=false;replace.disabled=false;file.disabled=false;filters.disabled=false;
              up.disabled=folder.toLowerCase()===scope;
              choose.disabled=keepPrompt||(mode==="open"&&!foldersOnly&&!selected.length);
            }
          }
        }
        cancel.addEventListener("click",canceled);
        dialog.addEventListener("cancel",e=>{e.preventDefault();canceled();});
        dialog.addEventListener("close",canceled);
        up.addEventListener("click",()=>{
          if (busy || folder.toLowerCase()===scope) return;
          const slash=folder.lastIndexOf("\\");
          void navigate(folder.slice(0,Math.max(3,slash)));
        });
        file.addEventListener("input",()=>{ if (!busy) acknowledge(); });
        filters.addEventListener("change",()=>{
          if (busy || !active) return;
          const index=Number(filters.value), next=request.filters[index-1];
          if (!next || index===filterIndex) return;
          const previous=filter;
          filter=next;filterIndex=index;
          const leaf=file.value;
          if (mode==="save" && validLeaf(leaf) && matchFilter(leaf,previous.pattern) &&
              !matchFilter(leaf,next.pattern) && extension()) {
            const dot=leaf.lastIndexOf(".");
            file.value=(dot>0 ? leaf.slice(0,dot) : leaf)+"."+extension();
          }
          void navigate(folder);
        });
        file.addEventListener("keydown",event=>{
          if (event.key==="Enter" && !event.isComposing && !busy && !pending) {
            event.preventDefault();
            void accept();
          }
        });
        choose.addEventListener("click",()=>{ if (!pending) void accept(); });
        replace.addEventListener("click",()=>{ if (pending) void accept(pending); });
        back.addEventListener("click",()=>{ if (!busy) acknowledge(); });
        dialog.showModal();
        void navigate(folder).then(()=>{
          if (active && mode==="save") { file.focus(); file.select(); }
          if (active && mode==="open") (entries.querySelector("button")??cancel).focus();
        });
      });
    } finally {
      // Also tears down if the platform refuses to open the modal.
      inFlight.delete(dialog);
      mine.abort();
      signal?.removeEventListener("abort",stop);
      if (dialog.open) dialog.close();
      dialog.remove();
    }
  };
}
