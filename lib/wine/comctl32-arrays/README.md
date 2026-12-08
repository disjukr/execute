# Opt-in Common Controls array capsule

The installed Windows 11 Notepad 11.2609.11.0 import inventory has two direct
Common Controls imports, #410 and #413. The native ComDlg32 dependency
also eagerly imports the 17 array ordinals implemented here. This capsule
does not implement the subclass exports or any default Common Controls
routing. Ordinal-to-API labels follow [the pinned Wine export
specification](https://github.com/wine-mirror/wine/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/comctl32/comctl32.spec);
the native input metadata identifies the imports by number, not by private
symbol name.

- DPA: #328 create, #329 destroy, #331 clone, #332 read,
  #334 insert, #335 set, #336 delete, #338 stable sort, #339 search,
  #385 enumerate and #386 destroy-with-enumeration. The array owns its vector,
  not the stored pointers. Explicit callbacks receive the original pointers
  and caller context; zero stops enumeration, but not destruction.
- DSA: #320 create, #322 copy records out, #323 borrow a record,
  #324 insert, #326 delete and #388 destroy-with-enumeration. The array owns
  copies of the bytes; borrowed element pointers are not stable after edits.
  Inserting a currently borrowed complete record makes a safe copy.
- The Wine ordering/search rules are preserved for valid inputs, including
  binary search ignoring the starting index and returning the insertion point
  for a sorted missing key with either insertion flag. Bounds and allocation
  math are checked; invalid pointers other than null/known interior or stale
  array slots are not generally probed.
- This capsule does not expose exact allocation sizes or native out-of-memory
  quirks. It retains capacity on delete, keeps an existing clone destination
  unchanged if growth fails, and does not support destroying/reordering an
  array from its callback. No kernel calls other than its ordinary guest
  process heap; no host COM or shell forwarding.

The standalone build emits the linkable `arrays.obj` and an ordinal-only
test `comctl32.dll`; they can be explicitly composed with other opt-in Common
Controls lanes later. To run the AMD64 fixture against a built guest runtime:

    node lib/wine/comctl32-arrays/build.mjs /tmp/comctl-arrays
    node lib/wine/comctl32-arrays/check.mjs BUILD /tmp/comctl-arrays
    CHROME=chromium node lib/wine/comctl32-arrays/check-browser.mjs BUILD /tmp/comctl-arrays

The fixture binds all 17 by ordinal and exercises source ownership, sparse
growth, overlapping record moves, callback order and stop behavior, stable
equal-key sort, and both search modes. This verifies neither the installed
Notepad launch nor omitted Common Controls functionality.
