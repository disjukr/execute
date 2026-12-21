import type { GuestFilePickerRequest, GuestFilePickerResult } from "../file-picker.ts";
import { matchFilter, validLeaf } from "./names.js";
import { leaf, parent, samePath, ShellError, type ShellItem, type Workspace } from "./workspace.ts";

export const FOS = {
  strictFileTypes: 0x04, overwritePrompt: 0x02, pickFolders: 0x20, allowMultiSelect: 0x200,
  noReadOnlyReturn: 0x8000, forceShowHidden: 0x10000000,
} as const;

export function defaultExtension(request: GuestFilePickerRequest, index: number) {
  const ext = request.defaultExtension?.replace(/^\./, "");
  const filter = request.filters[index - 1];
  if (validLeaf(ext) && (!filter || matchFilter("file." + ext, filter.pattern))) return ext;
  const suffix = /^\s*\*\.([^;*?]+)(?:;|$)/.exec(filter?.pattern ?? "")?.[1]?.trim();
  if (validLeaf(suffix)) return suffix;
}

export function withExtension(value: string, request: GuestFilePickerRequest, index: number) {
  if (value && !leaf(value).includes(".")) {
    const ext = defaultExtension(request, index);
    if (ext) return value + "." + ext;
  }
  return value;
}

export function selectionText(items: readonly ShellItem[]) {
  return items.length === 1 ? items[0].name : items.map(item => '"' + item.name + '"').join(" ");
}

export function selectedNames(text: string) {
  const input = text.trim();
  if (!input) return [];
  if (!input.startsWith('"')) return [input];
  if (!/^(?:"[^"]+"\s*)+$/.test(input)) throw new ShellError("invalid");
  return Array.from(input.matchAll(/"([^"]+)"/g), match => match[1]);
}

type Selection = Exclude<GuestFilePickerResult, { kind: "cancel" }> |
  { kind: "navigate" | "overwrite"; path: string } | { kind: "filter"; pattern: string };

/** Revalidate at acceptance, even when the item was present during listing.
 * Confirmation applies to the exact path proposed, including any suffix. */
export async function selectPaths(workspace: Workspace, request: GuestFilePickerRequest,
  input: { folder: string; text: string; index: number; confirmed?: string }, signal: AbortSignal): Promise<Selection> {
  const save = request.mode === "save", folders = !save && !!(request.options & FOS.pickFolders);
  const multiple = !save && !!(request.options & FOS.allowMultiSelect);
  const filter = request.filters[input.index - 1];
  const names = selectedNames(input.text);
  if (names.length === 0 && folders) names.push(input.folder);
  if (!names.length) throw new ShellError("chooseFile");
  if (!multiple && names.length > 1) throw new ShellError("invalid");
  if (names.length === 1 && /[*?]/.test(names[0]) && !/[\\/:]/.test(names[0]))
    return {kind:"filter", pattern:names[0]};
  const paths: string[] = [];
  const seen = new Set<string>();
  let writable = false, overwriteConfirmed = false;
  for (const name of names) {
    signal.throwIfAborted();
    let path = workspace.path(name, input.folder);
    let item = await workspace.item(path);
    if (item?.kind === "directory") {
      if (!folders) {
        if (names.length > 1) throw new ShellError("chooseFile");
        return {kind:"navigate", path};
      }
    } else {
      if (folders) throw new ShellError("chooseFolder");
      const extended = withExtension(path, request, input.index);
      if (path !== extended && (save || !item)) {
        path = workspace.path(extended);
        item = await workspace.item(path);
      }
      if (item?.kind === "directory") throw new ShellError("chooseFile");
      if (!save && !item) throw new ShellError("missing");
      if (filter && (request.options & FOS.strictFileTypes) && !matchFilter(leaf(path), filter.pattern))
        throw new ShellError("fileType");
      if (save) {
        const container = await workspace.item(parent(path));
        if (container?.kind !== "directory") throw new ShellError("notFolder");
        writable = !!workspace.fs.writeFile && !((item?.attributes ?? 0) & 1) &&
          (await workspace.fs.canWriteFile?.(path)) === true;
        if (!writable && (request.options & FOS.noReadOnlyReturn)) throw new ShellError("denied");
        if (item && request.options & FOS.overwritePrompt) {
          if (input.confirmed !== path) return {kind:"overwrite", path};
          overwriteConfirmed = true;
        }
      }
    }
    if (paths.length && !samePath(parent(path), parent(paths[0]))) throw new ShellError("differentFolders");
    const key = path.toLowerCase();
    if (!seen.has(key)) {
      seen.add(key);
      paths.push(path);
    }
  }
  signal.throwIfAborted();
  return {
    kind:"selected", path:paths[0],
    ...(paths.length > 1 && {additionalPaths:paths.slice(1)}),
    ...(input.index !== request.filterIndex && {filterIndex:input.index}),
    ...(writable && {writable}), ...(overwriteConfirmed && {overwriteConfirmed}),
  };
}
