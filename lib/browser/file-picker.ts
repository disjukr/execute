/**
 * Explicit workspace provider for a guest file dialog. The caller
 * owns the modal window and must wait for a real user choice, or cancel when
 * the dialog owner/guest exits. Never delegate to the native host Explorer.
 * An absent provider is E_NOTIMPL, not consent and not a cancellation.
 */
export type GuestFilePickerRequest = Readonly<{
  mode: "open" | "save";
  owner: number;
  options: number;
  /** A folder browser may further restrict navigation within the provider's workspace. */
  root?: string;
  folder?: string;
  filename?: string;
  title?: string;
  defaultExtension?: string;
  okLabel?: string;
  filenameLabel?: string;
  filters: readonly { name: string; pattern: string }[];
  /** The same one-based index as IFileDialog; zero when no filter is set. */
  filterIndex: number;
}>;

export type GuestFilePickerResult =
  | Readonly<{ kind: "cancel" }>
  | Readonly<{
      kind: "selected";
      /** Final absolute path explicitly accepted in the guest picker. */
      path: string;
      /** Other selected files in the same folder for FOS_ALLOWMULTISELECT. */
      additionalPaths?: readonly string[];
      /** The final one-based file type when the user changes the filter. */
      filterIndex?: number;
      /** Set only after the user explicitly accepted replacing this existing file. */
      overwriteConfirmed?: boolean;
      /** Set only when the workspace verifies this save target allows writing. */
      writable?: boolean;
    }>;

export type GuestFilePickerProvider = (
  request: GuestFilePickerRequest,
  signal: AbortSignal,
) => Promise<GuestFilePickerResult>;
