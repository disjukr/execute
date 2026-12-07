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
  /**
   * Return absolute guest Windows paths in package search order. Execute reads the
   * first existing candidate through the file system, then uses its default
   * search order on a miss. This runs before fallback to bundled DLLs; explicit
   * paths bypass the hook.
   * This affects DLL resolution only, not ordinary file opens.
   */
  packageCandidates?(
    request: DllSearchRequest,
  ): readonly string[] | Promise<readonly string[]>;
}
