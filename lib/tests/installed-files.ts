// Local test installations are immutable inputs to a writable guest drive.
// Key the lazy contents by Blob identity so moves, replacements, hard links
// and deletes work without a second directory index or a host write API.
import { memoryFileSystem } from "../browser/file-system.ts";
import { createWorkspacePicker } from "../wine/file-dialog/workspace-picker.js";
import type { GuestFilePickerProvider } from "../browser/file-picker";

type Input = {path:string; size:number};
type Load = (index:number, size:number, path:string) => Promise<Blob | Uint8Array>;

export function installedFiles(files: Input[], load: Load) {
  const storage=memoryFileSystem({},{watchChanges:true,trackTimes:true});
  const lazy=new WeakMap<Blob,{index:number;size:number;data?:ReturnType<Load>}>();
  for (const [index,{path,size}] of files.entries()) {
    const marker=new Blob();
    storage.writeFile(path,marker);
    lazy.set(marker,{index,size});
  }
  const fileSystem={
    ...storage,
    stat(path:string, fields?:Parameters<typeof storage.stat>[1]) {
      const info=storage.stat(path,fields);
      if (info?.kind!=="file") return info;
      const file=storage.readFile(path);
      const entry=file instanceof Blob && lazy.get(file);
      return entry ? {...info,size:entry.size} : info;
    },
    readFile(path:string) {
      const file=storage.readFile(path);
      const entry=file instanceof Blob && lazy.get(file);
      if (!entry) return file;
      return entry.data ??= load(entry.index,entry.size,path);
    },
  };
  return {storage,fileSystem};
}

// Ignore an application's suggested folder outside this workspace.
// No native file picker or host filesystem handle is available here.
export function workspacePicker(storage: ReturnType<typeof memoryFileSystem>,root:string): GuestFilePickerProvider {
  const pick=createWorkspacePicker({
    root,
    list(folder:string) {
      return storage.listDirectory(folder)?.map(name => ({name,kind:storage.stat(folder+"\\"+name)?.kind}));
    },
    stat:(path:string) => storage.stat(path)?.kind,
    canWrite:(path:string) => storage.stat(path)?.kind!=="directory",
  });
  return (request,signal) => {
    const scope=root.toLowerCase(),start=request.folder?.toLowerCase();
    const folder=request.folder && start && (start===scope || start.startsWith(scope.endsWith("\\") ? scope : scope+"\\")) &&
      storage.stat(request.folder)?.kind==="directory" ? request.folder : undefined;
    return pick({...request,folder},signal) as ReturnType<GuestFilePickerProvider>;
  };
}
