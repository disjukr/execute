#ifndef EXECUTE_COMCTL_ARRAYS_H
#define EXECUTE_COMCTL_ARRAYS_H
#include <windows.h>

typedef struct ArrayDPA *ArrayPtr;
typedef struct ArrayDSA *ArrayBytes;
typedef INT (CALLBACK *ArrayEnum)(void *,void *);
typedef INT (CALLBACK *ArrayCompare)(void *,void *,LPARAM);
enum { array_sorted=1, array_before=2, array_after=4 };

ArrayPtr WINAPI execute_DPA_Create(INT);
BOOL WINAPI execute_DPA_Destroy(ArrayPtr);
ArrayPtr WINAPI execute_DPA_Clone(ArrayPtr,ArrayPtr);
void *WINAPI execute_DPA_GetPtr(ArrayPtr,INT_PTR);
INT WINAPI execute_DPA_InsertPtr(ArrayPtr,INT,void *);
BOOL WINAPI execute_DPA_SetPtr(ArrayPtr,INT,void *);
void *WINAPI execute_DPA_DeletePtr(ArrayPtr,INT);
BOOL WINAPI execute_DPA_Sort(ArrayPtr,ArrayCompare,LPARAM);
INT WINAPI execute_DPA_Search(ArrayPtr,void *,INT,ArrayCompare,LPARAM,UINT);
void WINAPI execute_DPA_EnumCallback(ArrayPtr,ArrayEnum,void *);
void WINAPI execute_DPA_DestroyCallback(ArrayPtr,ArrayEnum,void *);
ArrayBytes WINAPI execute_DSA_Create(INT,INT);
BOOL WINAPI execute_DSA_GetItem(ArrayBytes,INT,void *);
void *WINAPI execute_DSA_GetItemPtr(ArrayBytes,INT);
INT WINAPI execute_DSA_InsertItem(ArrayBytes,INT,const void *);
INT WINAPI execute_DSA_DeleteItem(ArrayBytes,INT);
void WINAPI execute_DSA_DestroyCallback(ArrayBytes,ArrayEnum,void *);
#endif
