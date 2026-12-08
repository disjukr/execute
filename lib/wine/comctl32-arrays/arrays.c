/*
 * Common Controls array capsule, adapted from Wine's dpa.c and dsa.c.
 * Copyright 1998 Eric Kohl
 *           1998 Juergen Schmied
 *           2000 Eric Kohl for CodeWeavers
 *
 * This library is free software; you can redistribute it and/or modify it
 * under the GNU Lesser General Public License as published by the Free
 * Software Foundation; version 2.1 of the License or (at your option) any
 * later version. Distributed without any warranty; see that license.
 */
#include "arrays.h"
#include <limits.h>
#include <stdint.h>

/* The count in the first INT and DPA pointer-vector offset are also used
 * directly by SDK macros. Match the pinned Wine x64 structures. */
struct ArrayDPA {
    INT count;
    void **items;
    HANDLE heap;
    INT grow,capacity;
};
struct ArrayDSA {
    INT count;
    BYTE *items;
    INT capacity,size,grow;
};

static void move_bytes(void *target,const void *source,SIZE_T count)
{
    BYTE *out=target;
    const BYTE *in=source;
    if ((uintptr_t)out>(uintptr_t)in && (uintptr_t)out-(uintptr_t)in<count)
        for (SIZE_T i=count;i;--i) out[i-1]=in[i-1];
    else
        for (SIZE_T i=0;i<count;++i) out[i]=in[i];
}

static BOOL capacity_for(INT need,INT grow,SIZE_T size,INT *capacity)
{
    const UINT64 rounded=((UINT64)need+(UINT64)grow-1)/(UINT64)grow*(UINT64)grow;
    if (rounded>INT_MAX || rounded>(SIZE_T)-1/size) return FALSE;
    *capacity=(INT)rounded;
    return TRUE;
}

static BOOL pointer_reserve(ArrayPtr array,INT need)
{
    if (array->capacity>=need) return TRUE;
    INT cap;
    if (!capacity_for(need,array->grow,sizeof(void *),&cap)) return FALSE;
    SIZE_T bytes=(SIZE_T)cap*sizeof(void *);
    void *items=array->items ? HeapReAlloc(array->heap,HEAP_ZERO_MEMORY,array->items,bytes)
                             : HeapAlloc(array->heap,HEAP_ZERO_MEMORY,bytes);
    if (!items) return FALSE;
    array->items=items;
    array->capacity=cap;
    return TRUE;
}

static ArrayPtr pointer_create(INT grow,HANDLE heap)
{
    ArrayPtr array=HeapAlloc(heap,HEAP_ZERO_MEMORY,sizeof(*array));
    if (!array) return NULL;
    array->heap=heap;
    array->grow=grow;
    return array;
}

ArrayPtr WINAPI execute_DPA_Create(INT grow)
{
    if (grow<8) grow=8;
    if (grow>INT_MAX/2) return NULL;
    ArrayPtr array=pointer_create(grow,GetProcessHeap());
    if (array && !pointer_reserve(array,grow*2)) {
        HeapFree(array->heap,0,array);
        return NULL;
    }
    return array;
}

BOOL WINAPI execute_DPA_Destroy(ArrayPtr array)
{
    if (!array) return FALSE;
    if (array->items && !HeapFree(array->heap,0,array->items)) return FALSE;
    return HeapFree(array->heap,0,array);
}

ArrayPtr WINAPI execute_DPA_Clone(ArrayPtr source,ArrayPtr destination)
{
    if (!source || source==destination) return source;
    ArrayPtr out=destination ? destination : pointer_create(source->grow,source->heap);
    if (!out) return NULL;
    const INT need=source->count ? source->count : out->grow;
    if (!pointer_reserve(out,need)) {
        if (!destination) execute_DPA_Destroy(out);
        return NULL;
    }
    move_bytes(out->items,source->items,(SIZE_T)source->count*sizeof(void *));
    for (INT i=source->count;i<out->count;++i) out->items[i]=NULL;
    out->count=source->count;
    return out;
}

void *WINAPI execute_DPA_GetPtr(ArrayPtr array,INT_PTR index)
{ return array && index>=0 && index<array->count ? array->items[index] : NULL; }

BOOL WINAPI execute_DPA_SetPtr(ArrayPtr array,INT index,void *value)
{
    if (!array || index<0 || index==INT_MAX || !pointer_reserve(array,index+1)) return FALSE;
    array->items[index]=value;
    if (index>=array->count) array->count=index+1;
    return TRUE;
}

INT WINAPI execute_DPA_InsertPtr(ArrayPtr array,INT index,void *value)
{
    if (!array || index<0 || array->count==INT_MAX || !pointer_reserve(array,array->count+1)) return -1;
    if (index>array->count) index=array->count;
    move_bytes(array->items+index+1,array->items+index,(SIZE_T)(array->count-index)*sizeof(void *));
    array->items[index]=value;
    ++array->count;
    return index;
}

void *WINAPI execute_DPA_DeletePtr(ArrayPtr array,INT index)
{
    if (!array || index<0 || index>=array->count) return NULL;
    void *removed=array->items[index];
    --array->count;
    move_bytes(array->items+index,array->items+index+1,(SIZE_T)(array->count-index)*sizeof(void *));
    array->items[array->count]=NULL;
    return removed;
}

/* Wine's stable merge ordering: equality does not move the right item
 * ahead of the left. Keep comparator context and signed result intact. */
static void sort_range(void **items,INT left,INT right,ArrayCompare compare,LPARAM context)
{
    if (left>=right) return;
    INT middle=left+(right-left)/2;
    sort_range(items,left,middle,compare,context);
    sort_range(items,middle+1,right,compare,context);
    for (;left<=middle && middle<right;++left) {
        if (compare(items[left],items[middle+1],context)>0) {
            void *item=items[middle+1];
            move_bytes(items+left+1,items+left,(SIZE_T)(middle-left+1)*sizeof(void *));
            items[left]=item;
            ++middle;
        }
    }
}

BOOL WINAPI execute_DPA_Sort(ArrayPtr array,ArrayCompare compare,LPARAM context)
{
    if (!array || !compare) return FALSE;
    sort_range(array->items,0,array->count-1,compare,context);
    return TRUE;
}

INT WINAPI execute_DPA_Search(ArrayPtr array,void *key,INT start,ArrayCompare compare,LPARAM context,UINT flags)
{
    if (!array || !key || !compare) return -1;
    if (flags&array_sorted) {
        /* Pinned Wine ignores the starting index for sorted searches. */
        INT lo=0,hi=array->count-1;
        while (lo<=hi) {
            INT mid=lo+(hi-lo)/2;
            INT result=compare(key,array->items[mid],context);
            if (!result) return mid;
            if (result<0) hi=mid-1;
            else lo=mid+1;
        }
        if (flags&(array_before|array_after)) return lo;
    } else if (start>=-1) {
        for (INT i=start<0 ? 0 : start;i<array->count;++i)
            if (!compare(key,array->items[i],context)) return i;
    }
    return -1;
}

void WINAPI execute_DPA_EnumCallback(ArrayPtr array,ArrayEnum callback,void *context)
{
    if (array && callback)
        for (INT i=0;i<array->count && callback(array->items[i],context);++i) {}
}

void WINAPI execute_DPA_DestroyCallback(ArrayPtr array,ArrayEnum callback,void *context)
{
    execute_DPA_EnumCallback(array,callback,context);
    execute_DPA_Destroy(array);
}

ArrayBytes WINAPI execute_DSA_Create(INT size,INT grow)
{
    if (size<=0) return NULL;
    ArrayBytes array=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*array));
    if (!array) return NULL;
    array->size=size;
    array->grow=grow>0 ? grow : 1;
    return array;
}

void *WINAPI execute_DSA_GetItemPtr(ArrayBytes array,INT index)
{
    return array && index>=0 && index<array->count
        ? array->items+(SIZE_T)index*array->size : NULL;
}

BOOL WINAPI execute_DSA_GetItem(ArrayBytes array,INT index,void *out)
{
    const void *item=execute_DSA_GetItemPtr(array,index);
    if (!item || !out) return FALSE;
    move_bytes(out,item,array->size);
    return TRUE;
}

INT WINAPI execute_DSA_InsertItem(ArrayBytes array,INT index,const void *item)
{
    if (!array || !item || index<0 || array->count==INT_MAX) return -1;
    if (index>array->count) index=array->count;
    SIZE_T size=array->size;
    HANDLE heap=GetProcessHeap();
    void *copy=NULL;
    /* Preserve a borrowed source record if this insertion would shift
     * its bytes or move the backing allocation. */
    if (array->items && (uintptr_t)item>=(uintptr_t)array->items) {
        SIZE_T offset=(uintptr_t)item-(uintptr_t)array->items;
        if (offset<(SIZE_T)array->capacity*size) {
            if (offset>=(SIZE_T)array->count*size || offset%size) return -1;
            copy=HeapAlloc(heap,0,size);
            if (!copy) return -1;
            move_bytes(copy,item,size);
            item=copy;
        }
    }
    INT result=-1;
    if (array->count==array->capacity) {
        INT cap;
        if (!capacity_for(array->count+1,array->grow,size,&cap)) goto done;
        SIZE_T bytes=(SIZE_T)cap*size;
        void *items=array->items ? HeapReAlloc(heap,HEAP_ZERO_MEMORY,array->items,bytes)
                                 : HeapAlloc(heap,HEAP_ZERO_MEMORY,bytes);
        if (!items) goto done;
        array->items=items;
        array->capacity=cap;
    }
    BYTE *slot=array->items+(SIZE_T)index*size;
    move_bytes(slot+size,slot,(SIZE_T)(array->count-index)*size);
    move_bytes(slot,item,size);
    ++array->count;
    result=index;
done:
    if (copy) HeapFree(heap,0,copy);
    return result;
}

INT WINAPI execute_DSA_DeleteItem(ArrayBytes array,INT index)
{
    BYTE *item=execute_DSA_GetItemPtr(array,index);
    if (!item) return -1;
    --array->count;
    move_bytes(item,item+array->size,(SIZE_T)(array->count-index)*array->size);
    return index;
}

void WINAPI execute_DSA_DestroyCallback(ArrayBytes array,ArrayEnum callback,void *context)
{
    if (!array) return;
    if (callback)
        for (INT i=0;i<array->count && callback(execute_DSA_GetItemPtr(array,i),context);++i) {}
    HANDLE heap=GetProcessHeap();
    if (array->items) HeapFree(heap,0,array->items);
    HeapFree(heap,0,array);
}
