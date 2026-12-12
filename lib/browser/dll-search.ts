/** A guest loader request for a named DLL, before searching its regular directories. */
export interface DllSearchRequest {
  /** Lowercase module basename, with .dll added if the caller supplied no extension. */
  name: string;
  /** Absolute path of the guest process's executable. */
  executablePath: string;
  /** Absolute path of the importing guest module, when the loader knows it. */
  importerPath?: string;
}

export interface ExecuteDllSearch {
  /** Use the in-process CoreMessaging bridge when the workspace supplies CoreMessagingXP.dll. */
  useAppSdkDispatcher?: boolean;

  /**
   * Opt a named module out of bundled-first lookup, e.g. to test a specific
   * replacement DLL. A genuine filesystem miss still falls back to the bundle.
   * Names are case-insensitive DLL basenames, not paths.
   */
  filesystemFirst?: readonly string[];

  /**
   * Return absolute guest Windows paths in package search order. Execute reads the
   * first existing candidate through the file system, then uses its default
   * search order on a miss. Bundled DLLs bypass this hook unless listed in
   * filesystemFirst. Explicit paths always bypass the hook.
   * This affects DLL resolution only, not ordinary file opens.
   */
  packageCandidates?(
    request: DllSearchRequest,
  ): readonly string[] | Promise<readonly string[]>;
}
