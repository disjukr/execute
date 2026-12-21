import type { FileShellHost } from "./host";
import type { Text } from "./labels";
import type { FolderView } from "./view";
import { samePath, ShellError } from "./workspace";

export function fileTransfers(host: FileShellHost, view: FolderView, t: Text, problem: (error: unknown) => void) {
  const {workspace} = view, {fs} = workspace;
  const canCopy = () => !!fs.copyFile && !!view.selection().length && view.selection().every(item => item.kind === "file");
  const canCut = () => !!view.selection().length && view.selection().every(item =>
    item.kind === "file" ? fs.moveFile : fs.moveDirectory);
  function copy(cut: boolean) {
    if (!(cut ? canCut() : canCopy())) return;
    host.setClipboard({workspace, items:view.selection(), cut});
  }
  function canPaste() {
    const clip = host.clipboard();
    if (!clip || !view.folder() || clip.workspace.fs !== fs) return false;
    try {
      return clip.items.every(item => workspace.path(item.path) && clip.workspace.path(view.folder()));
    } catch { return false; }
  }
  async function paste() {
    const clip = host.clipboard(), folder = view.folder();
    if (!clip || !canPaste()) return;
    const done: string[] = [];
    try {
      for (const item of clip.items) {
        const source = workspace.path(item.path);
        const name = item.name, dot = name.lastIndexOf(".");
        const base = dot > 0 ? name.slice(0, dot) : name;
        const suffix = name.slice(base.length);
        let dest = workspace.child(folder, name);
        if (!clip.cut && samePath(source, dest)) {
          const stem = base + t(" - Copy"," - 복사본");
          dest = workspace.child(folder, stem + suffix);
          for (let i = 2; await workspace.item(dest); ++i) dest = workspace.child(folder, stem + " (" + i + ")" + suffix);
        }
        const result = !clip.cut ? await fs.copyFile?.(source,dest) :
          item.kind === "directory" ? await fs.moveDirectory?.(source,dest) : await fs.moveFile?.(source,dest,false);
        if (result !== "moved") throw new ShellError(result === "exists" ? "exists" : "denied");
        done.push(dest);
      }
    } catch (error) { problem(error); }
    finally {
      if (clip.cut && host.clipboard() === clip) host.setClipboard(done.length === clip.items.length ?
        undefined : {...clip, items:clip.items.slice(done.length)});
      if (done.length && samePath(view.folder(),folder)) await view.navigate(folder,{select:done});
    }
  }
  return {copy, paste, canCopy, canCut, canPaste};
}
