/** A document recorded by the guest shell. Paths belong to this desktop's
 * injected Windows filesystem, not necessarily the browser's host. appId is
 * declared by the guest and is not a verified application identity. */
export type ExecuteRecentDocument = Readonly<{ path: string; appId?: string }>;
export type RecentDocumentUpdate = ExecuteRecentDocument | null;

export function recentDocumentList(
  publish: (list: readonly ExecuteRecentDocument[]) => void,
) {
  let list: readonly ExecuteRecentDocument[] = [];
  return (update: RecentDocumentUpdate) => {
    if (!update) {
      if (!list.length) return;
      list = Object.freeze([]);
    } else {
      const path = update.path.toLowerCase();
      const app = update.appId?.toLowerCase();
      list = Object.freeze([
        Object.freeze({ ...update }),
        ...list.filter(entry =>
          entry.path.toLowerCase() !== path || entry.appId?.toLowerCase() !== app),
      ].slice(0, 32));
    }
    publish(list);
  };
}
