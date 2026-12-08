/* Private diagnostic ABI: top-down premultiplied BGRA, dword 0xAARRGGBB.
 * The producer owns any premultiplication and passes scalars, not pointers. */
enum { EXECUTE_PAIR_SMALL,EXECUTE_PAIR_LARGE };
UINT_PTR WINAPI ExecuteBeginOwnedImageListPair(UINT small_edge,UINT large_edge,UINT count);
BOOL WINAPI ExecuteAppendOwnedImageListPixels(UINT_PTR owner,UINT which,UINT count,UINT64 low,UINT64 high);
BOOL WINAPI ExecuteCommitOwnedImageListPair(UINT_PTR owner);
HIMAGELIST WINAPI ExecuteBorrowOwnedImageListPair(UINT_PTR owner,UINT which);
BOOL WINAPI ExecuteRetireOwnedImageListPair(UINT_PTR owner);
/* Diagnostic read of actual owned DIB; bit 32 indicates success. */
UINT64 WINAPI ExecuteTestReadOwnedImagePixel(UINT_PTR owner,UINT which,UINT index,UINT x,UINT y);
