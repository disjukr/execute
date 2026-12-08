# Opt-in PE-backed guest icon extractor proof

This directory is not part of the ordinary runtime, Shell32 exports, class
registration, `IShellFolder::GetUIObjectOf` or any image-list/cache provider.
The fixture explicitly creates an `IExtractIconW` for a supplied physical
guest PE pathname and a signed resource selector. It uses ordinary **read-only
guest** CreateFileW/ReadFile; the fixture broker admits only its authored paths.
No supplied image is loaded as a DLL or executable.

```sh
CHROME=/path/to/chromium node lib/wine/shell-pe-icon/check.mjs /tmp/execute-runtime
```

The checker cross-builds AMD64 with Zig, authors two real PE resources
(group IDs 3 and 37), links their resource fixture DLL, and runs the code in
Node/Wasm and optionally Chromium. It verifies both the ordinal traversal
(0/1) and negative resource ID (-37), then independently checks all pixels
of both 16px/32px images, including AND-marked partial alpha. It also tests
the exact COM ABI involving IUnknown, preserved reference ownership, owned
result buffers, malformed DIB, invalid resource directory, group pointing
to a missing image ID, denied/missing guest files, foreign paths and changed
file content between calls.

Only a bounded numeric resource directory with a single numeric language
per selected group/image, a distinct exact 16/32 alpha-bearing BGRA DIB per
group and a canonical absolute drive `.exe`/`.dll` path are admitted. The
16 MiB ceiling is specific to this **diagnostic** PE snapshot over the existing
sequential guest file read API; it is not an execution or filesystem limit.
PNG / scaling / named groups / multilanguage fallbacks are unimplemented.
Malformed/unsupported inputs do not publish fake pixels or alternate paths.

`GetIconLocation` supplies the exact PE location/index with `GIL_DONTCACHE`.
`Extract` checks the exact source and admitted sizes, revalidates the selected
resource and returns **S_FALSE** only when the caller can extract from the
documented physical location/index. It never invents a HICON. `-1` is not
admitted as a delegated icon selector because it is a count query for
`ExtractIcon`. A separate private fixture method extracts real selected image
bytes into the existing premultiplied decoder. No default, async,
association, virtual/folder or shortcut policies are advertised.

References: pinned Wine `dlls/shell32/folders.c` (IExtractIconW) and
`iconcache.c` (its consuming cache); Microsoft's
[IExtractIconW::Extract contract](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-iextracticonw-extract)
and [ExtractIcon selector contract](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-extracticonw).
A general typed HICON producer and atomic stable multi-size cache insertion
are separate prerequisites for real Shell ordinal #77.

## Coherent decode pair as a cache prerequisite

The private `execute_pe_icon_decode_pair` opens the already authorized,
exact extractor path once. It parses one in-memory PE byte view, resolves the
actual numeric group ID and language (whether the selector was an index or a
negative resource ID), and decodes both frame IDs/languages and both 16/32px
tiles from that same view. Caller output is unchanged unless everything
succeeds, including when only the second frame fails. The probe alternates
two independently linked valid resource PEs at one pathname and checks
every pixel of both returned tiles, proves foreign path/index performs no
I/O, and checks that a valid small frame plus a malformed large frame
cannot publish partial output. Repeated calls may return a new image.
One open does not provide a stable filesystem identity or a filesystem
generation token, particularly for providers without immutable read handles.

### Future paired registration boundary (not implemented)

The existing #71 COMCTL provider publishes an entire fixed pair atomically.
Its scalar pixel writer explicitly rejects post-commit writes and ordinary
`ImageList_Add` refuses private-alpha lists. Do not grow the two lists via two
ordinary append calls or recreate their handles: legacy callers already own
borrowed identities and may also hold independent IImageList references.

The existing COMCTL draw path already traverses append-only strips while
pinning the list. A narrow **owner-only** transaction can stage two immutable
one-icon strips under a new non-reused staging token scoped to the pair
cookie and its guest owner thread. No input pointer need survive a call;
reuse bounded scalar premultiplied BGRA packets for staged pixels. At commit,
the same COMCTL lock used by Draw/GetCount must revalidate owner, stage,
complete 16/32 tiles, and equal existing counts; assign the old count as
the one shared index and link both strips/update both counts together while
holding the lock. The output index is valid only after that commit. A stale,
canceled, incomplete, unowned, resource-failed or already retired stage
cannot expose either bitmap or an index. Retirement frees unpublished
strips and drops the existing owner pins, not independent COM references.
Any private pixel oracle must traverse strips as Draw does.

The Shell-side cache must only hand up successful authorized decode results.
Key entries by the guest session/provider authority, the resolved source
identity, numeric group/language and source generation (for example a
stable version supplied by an immutable authorized read). Do not globally
treat a caller pathname, x86 handle, inode lookalike, unverified timestamp
or caller label as a source/generation identity. Canonical source aliases
may be deduplicated only with that authority; a distinct generation must
never overwrite a previously returned live index. This diagnostic does
not fabricate a version when one is absent. The owner should reserve any
key metadata before COMCTL commit and publish the key only after success,
without another allocation or failable operation; failed and duplicate
lookups must not consume an index. Neither Shell32 #77 nor asynchronous
#787, an overlay policy, general HICON creation, nor a default routing
change is included here.

## Explicit live append proof

The Shell test-only build option
`--image-lists --pe-icon-append` adds **only** the private named
`ExecuteTestAppendPeImageListIcon(path, selector, &index)` export to the
ordinary #71 diagnostic variant. It never changes the default resolver,
exports #77/#787, or interprets the path as a cache identity. The argument
passes existing exact guest path and read-only checks; the fixture's
provider, not a host shell or native icon extraction API, grants the read.

The gate requires a published owner-thread #71 pair and its exact same
loaded COMCTL module implementing the four private append operations. A
provider mismatch, non-owner, absent or retired pair fails before I/O.
It opens the PE directly once to obtain both valid frames, rechecks owner
and module, stages scalar premultiplied packets into owned unpublished
tiles, commits once, and returns the real common index (or -1 for any
failure). Same pathname reuse is not a caching promise; a stable cache
still needs actual resolved identity and generation. No synthetic index or
fallback image is supplied on failure.

```sh
node lib/wine/shell-associations/build.js /tmp/live-icon-shell --image-lists --pe-icon-append
CHROME=/path/to/chromium node lib/wine/shell-pe-icon/check-live-pair.mjs \
  RUNTIME /tmp/live-icon-shell/shell32.dll COMCTL_APPEND_PE COMPACT_ALPHA_GDI_PE
CHROME=/path/to/chromium node lib/wine/shell-pe-icon/check-live-pair.mjs \
  RUNTIME /tmp/live-icon-shell/shell32.dll COMCTL_OLD_PE COMPACT_ALPHA_GDI_PE --expect-no-append
```

Use the exact guest AMD64 COMCTL variant from the independently verified
owner-append proof, compiled with `COMCTL_RASTER`, `COMCTL_ALPHA_PAIR`,
`COMCTL_ALPHA_DRAW`, `COMCTL_ALPHA_APPEND` and its four matching private
exports. The old PE has the otherwise genuine image-list provider but lacks
the four append operations. Use a matching guest test runtime and its
opt-in compact alpha GDI fixture. No native or trap-only DLLs should be used.

The actual AMD64 probe starts from borrowed #71 indices 0 and 1, asks the
gate to reject foreign, missing, denied and malformed-large resources, and
confirms both tile regions remain blank. It observes precisely one provider
open for the valid PE and receives common index 2 without changing either
list handle. It uses ordinary ImageList_Draw on a compact HWND through
BeginPaint/EndPaint and checks every pixel of both new tiles plus guard pixels
in Chromium. Ownership and retained COM reference lifetime are verified at
retirement. The old-provider run rejects before any file opens, preserves
both original lists, and creates no window. These are scoped guest
diagnostics, not evidence that either native ordinal or Notepad works.

## Explicit Recent namespace visual prerequisite

The installed common dialog's observed synchronous icon caller asks for
`SHGetSpecialFolderLocation(NULL, CSIDL_RECENT, ...)`, then
`SHBindToParent(..., IID_IShellFolder, &folder, &child)`. The input to
its icon provider is that original parent and borrowed child PIDL, not an
arbitrary PE filepath. The separate `--recent-icon` diagnostic activates
only the existing physical guest folder's one-child `GetUIObjectOf` for
`IID_IExtractIconW` and requires equality with the independently resolved
and verified guest Recent namespace PIDL. The independently owned icon
extractor survives release of both the folder and the source absolute PIDL.
A same-named child under an unrelated parent cannot choose the visual.

To use the ordinary `Folder\DefaultIcon` class fallback faithfully in
this fixture, the admitted guest filesystem must actually say that
`desktop.ini` is missing on the exact Recent directory. An existing
customization, denied metadata, invalidated parent, malformed class
config, or missing authored resource does not become fallback success.
The explicitly supplied `REG_SZ` value supports only a canonical
unquoted drive-qualified PE path and a signed numeric group selector.
Both images are validated as actual guest PE resources; no icon executable
is loaded or launched and no registry or filesystem writes occur. This
does not represent virtual locations, the stock Windows Recent icon,
every folder policy, or any graphics cache key.

```sh
node lib/wine/shell-associations/build.js /tmp/recent-namespace --recent-icon
CHROME=/path/to/chromium node lib/wine/shell-pe-icon/check-recent-namespace.mjs \
  RUNTIME /tmp/recent-namespace/shell32.dll RUNTIME/assets/shell32.dll AUTHORED_ICON_PE
```

`AUTHORED_ICON_PE` is the `icons-good.bin` output option of the prior
`check-live-pair.mjs` rooted in its own authored group #3. Do not use an
installed app binary as a test asset. This proves choosing a real visual
source through the Recent folder input in an opt-in guest, not native #77
return/out semantics or #787 callbacks. It does not publish either
ordinal, expose a cache mapping, or claim desktop or Notepad startup.

## Explicit normal/open visual fixture

The independent `--pe-icon-states` diagnostic accepts separate guest
`(file, selector)` sources for normal and open states, as in the separate
normal/open configuration of `IDefaultExtractIconInit`. It exposes only
a private test constructor, not that public initializer's registration or
activation. It neither guesses an adjacent selector nor changes the
single-source guest Recent fallback. Only exact requests `GIL_FORSHELL`
(normal) and `GIL_FORSHELL | GIL_OPENICON` (open) are supported; both return
the physical source and `GIL_DONTCACHE`. The same guest-owned extractor
retains both verified sources. No path-keyed index lookup is used.

```sh
node lib/wine/shell-associations/build.js /tmp/icon-states \
  --image-lists --pe-icon-append --pe-icon-states
CHROME=/path/to/chromium node lib/wine/shell-pe-icon/check-live-pair.mjs \
  RUNTIME /tmp/icon-states/shell32.dll COMCTL_APPEND_PE ALPHA_GDI_PE --visual-states
```

The actual AMD64 probe intentionally requests open first, normal second.
Each state is sourced from a different authored PE icon group and inserts a
complete 16px/32px pair through the existing atomic COMCTL transaction. The
browser compares every drawn pixel across all four tiles and untouched
guards. A malformed second source exposes no composite object and leaves
both original lists unchanged. The fixture keeps #77/#787 absent; it does
not claim native fallback index, cache policy beyond this opt-in path,
stock Recent open-state art, or installed Notepad startup.

## Opt-in deferred callback lifetime fixture

The additional `--pe-icon-async` diagnostic takes two distinct indices
already committed in the Shell-owned real image-list pair, not arbitrary
icons, a file to resolve, or a promise/cache hit. It admits work only from
the list's initializing guest thread and a live same-thread guest HWND.
The bounded queue takes a COM reference and reserves the existing list
lease before creating a suspended guest thread. If the task cannot be
accepted it does not return `E_PENDING`. The explicit fixture scheduler
pulse starts the suspended worker on a separate real guest thread and
joins it; no raw caller output pointers are retained. Callback receives
the trusted context, a second opaque machine word, normal index and open
index respectively. Cancellation before the pulse, or a destroyed HWND
before delivery, suppresses callback and releases the context. Completed
tickets are no longer valid; list retirement is forbidden while a lease
is still pending. This tests controlled cancellation before the worker
runs, not arbitrary concurrent window destruction or native task priority.

```sh
node lib/wine/shell-associations/build.js /tmp/icon-async \
  --image-lists --pe-icon-append --pe-icon-states --pe-icon-async
CHROME=/path/to/chromium node lib/wine/shell-pe-icon/check-live-pair.mjs \
  RUNTIME /tmp/icon-async/shell32.dll COMCTL_APPEND_PE ALPHA_GDI_PE --async-visual
```

The real AMD64 consumer keeps no owning reference after queueing, verifies
its heap-owned context is released exactly once, and paints the delivered
indexes at both sizes on the original window thread. The post-cancel and
post-destruction results must produce no callback. This fixture neither
implements `IShellTaskScheduler` nor enables native Shell #77/#787.

## Opt-in Recent namespace continuity through both visual states

The additional `--recent-states` diagnostic lets the guest fixture
explicitly designate two separate PE resources on one admitted physical
Recent parent folder object. The normal `Folder\DefaultIcon` value remains
a single-state fallback. No file, registry value, or alternate selector is
inferred from the pathname. The actual borrowed child PIDL is validated
against the independently configured guest `CSIDL_RECENT` location and the
existing higher-priority `desktop.ini` rule. A valid designation only
affects that specific acquired folder object; independently binding the
same path does not inherit it. The retained extractor can outlive the
folder and PIDL.

```sh
node lib/wine/shell-associations/build.js /tmp/recent-visual-states \
  --image-lists --pe-icon-append --pe-icon-states --recent-icon --recent-states
CHROME=/path/to/chromium node lib/wine/shell-pe-icon/check-live-pair.mjs \
  RUNTIME /tmp/recent-visual-states/shell32.dll COMCTL_APPEND_PE ALPHA_GDI_PE --recent-states
```

The real AMD64 fixture gets the retained object via
`IShellFolder::GetUIObjectOf`, then issues open and normal requests in
that order with exact native location flags. On actual successful
physical `Extract` delegation, each state is newly decoded into a real
borrowed 16px/32px image-list pair. All four rendered tiles are
pixel-checked in Chromium; a second normal query commits a different
index and identical pixels because these sources explicitly return
`GIL_DONTCACHE`. No cache lookup or registration, generic filesystem
class override, fallback art, or native #77/#787 claim is made. Trusted
stable source identity and generation are still prerequisites for any
cacheable route.
