/* Private opt-in extension of alpha-pair.h for one additional paired index.
 * One outstanding transaction per committed owner, on its own raster TID.
 * Fixed dimensions must equal the owner pair exactly. Both streams are
 * tightly packed top-down premultiplied 0xAARRGGBB; no pointer custody. */
UINT_PTR WINAPI ExecuteBeginOwnedImageListAppend(UINT_PTR owner,UINT small_edge,UINT large_edge);
BOOL WINAPI ExecuteStageOwnedImageListAppendPixels(UINT_PTR owner,UINT_PTR transaction,
    UINT which,UINT count,UINT64 low,UINT64 high);
/* Return the index shared by both lists, or -1 with neither list published.
 * An incomplete transaction can continue staging or be aborted. */
INT WINAPI ExecuteCommitOwnedImageListAppend(UINT_PTR owner,UINT_PTR transaction);
BOOL WINAPI ExecuteAbortOwnedImageListAppend(UINT_PTR owner,UINT_PTR transaction);
