#include "arrays.h"
#include <limits.h>
#include <stdint.h>

struct Item { int key,serial; };
struct Walk { INT seen,limit; int keys[6]; };
static INT CALLBACK visit(void *p,void *context)
{
    struct Walk *walk=context;
    const struct Item *item=p;
    walk->keys[walk->seen++]=item ? item->key : -1;
    return walk->seen<walk->limit;
}
static INT CALLBACK compare(void *a,void *b,LPARAM context)
{
    if (context!=(LPARAM)0x0f00ba12345678ull || !a || !b) ExitProcess(14);
    int x=((struct Item *)a)->key,y=((struct Item *)b)->key;
    return (x>y)-(x<y);
}
static const LPARAM cookie=(LPARAM)0x0f00ba12345678ull;
static BOOL equal_item(const struct Item *a,const struct Item *b)
{ return a && b && a->key==b->key && a->serial==b->serial; }

void start(void)
{
    struct Item a={3,1},b={9,2},c={3,3},d={12,4},between={6,5},probe={3,0};
    ArrayPtr ptrs=execute_DPA_Create(0),empty=execute_DPA_Create(2);
    if (!ptrs || !empty || *(const INT *)ptrs!=0 || execute_DPA_Create(INT_MAX) ||
        execute_DPA_Destroy(NULL) || execute_DPA_GetPtr(NULL,0)) ExitProcess(1);
    if (execute_DPA_InsertPtr(ptrs,INT_MAX,&a)!=0 || execute_DPA_InsertPtr(ptrs,0,&b)!=0 ||
        execute_DPA_InsertPtr(ptrs,INT_MAX,&c)!=2 || execute_DPA_InsertPtr(ptrs,-1,&d)!=-1 ||
        execute_DPA_GetPtr(ptrs,0)!=&b || execute_DPA_GetPtr(ptrs,2)!=&c ||
        execute_DPA_GetPtr(ptrs,(INT_PTR)0x100000000ll) ||
        execute_DPA_GetPtr(ptrs,-1)) ExitProcess(2);
    if (execute_DPA_Search(ptrs,&probe,-1,compare,cookie,0)!=1 ||
        execute_DPA_Search(ptrs,&probe,2,compare,cookie,0)!=2 ||
        execute_DPA_Search(ptrs,&probe,-2,compare,cookie,0)!=-1 ||
        execute_DPA_Search(ptrs,&between,0,compare,cookie,0)!=-1 ||
        execute_DPA_Search(ptrs,NULL,0,compare,cookie,0)!=-1) ExitProcess(3);
    if (!execute_DPA_Sort(ptrs,compare,cookie) || execute_DPA_Sort(ptrs,NULL,cookie) ||
        !execute_DPA_Sort(empty,compare,cookie) || execute_DPA_GetPtr(ptrs,0)!=&a ||
        execute_DPA_GetPtr(ptrs,1)!=&c || execute_DPA_GetPtr(ptrs,2)!=&b) ExitProcess(4);
    if (execute_DPA_Search(ptrs,&probe,99,compare,cookie,array_sorted)!=1 ||
        execute_DPA_Search(ptrs,&between,99,compare,cookie,array_sorted|array_before)!=2 ||
        execute_DPA_Search(ptrs,&d,0,compare,cookie,array_sorted|array_after)!=3 ||
        execute_DPA_Search(ptrs,&between,0,compare,cookie,array_sorted)!=-1) ExitProcess(5);
    ArrayPtr cloned=execute_DPA_Clone(ptrs,NULL);
    if (!cloned || cloned==ptrs || execute_DPA_Clone(ptrs,empty)!=empty ||
        execute_DPA_Clone(NULL,empty) || execute_DPA_GetPtr(empty,1)!=&c ||
        execute_DPA_GetPtr(cloned,1)!=&c || execute_DPA_DeletePtr(ptrs,0)!=&a ||
        execute_DPA_GetPtr(ptrs,0)!=&c || execute_DPA_DeletePtr(ptrs,-1) ||
        execute_DPA_GetPtr(cloned,0)!=&a) ExitProcess(6);
    if (!execute_DPA_SetPtr(ptrs,35,&d) || execute_DPA_GetPtr(ptrs,35)!=&d ||
        *(const INT *)ptrs!=36 || execute_DPA_GetPtr(ptrs,3) ||
        execute_DPA_GetPtr(ptrs,34) || execute_DPA_SetPtr(ptrs,INT_MAX,&d)) ExitProcess(7);
    struct Walk walk={0,2,{0}};
    execute_DPA_EnumCallback(cloned,visit,&walk);
    if (walk.seen!=2 || walk.keys[0]!=3 || walk.keys[1]!=3) ExitProcess(8);
    walk.seen=0;
    walk.limit=6;
    execute_DPA_DestroyCallback(cloned,visit,&walk);
    if (walk.seen!=3 || walk.keys[2]!=9 ||
        !execute_DPA_Destroy(ptrs) || !execute_DPA_Destroy(empty)) ExitProcess(9);

    ArrayBytes records=execute_DSA_Create(sizeof(struct Item),1);
    struct Item out={99,88};
    if (!records || *(const INT *)records || execute_DSA_Create(0,1) ||
        execute_DSA_GetItem(records,0,&out) || out.key!=99 || out.serial!=88 ||
        execute_DSA_GetItemPtr(records,-1) || execute_DSA_DeleteItem(records,0)!=-1) ExitProcess(10);
    if (execute_DSA_InsertItem(records,INT_MAX,&a)!=0 || execute_DSA_InsertItem(records,INT_MAX,&b)!=1 ||
        execute_DSA_InsertItem(records,1,&c)!=1 || execute_DSA_InsertItem(records,-1,&a)!=-1 ||
        execute_DSA_InsertItem(records,0,NULL)!=-1 ||
        execute_DSA_GetItem(records,0,NULL) || !execute_DSA_GetItem(records,1,&out) ||
        !equal_item(&out,&c)) ExitProcess(11);
    void *borrowed=execute_DSA_GetItemPtr(records,2);
    if (borrowed==&b || execute_DSA_InsertItem(records,0,(BYTE *)borrowed+1)!=-1 ||
        execute_DSA_InsertItem(records,0,borrowed)!=0 ||
        !equal_item(execute_DSA_GetItemPtr(records,0),&b) ||
        !equal_item(execute_DSA_GetItemPtr(records,3),&b) ||
        execute_DSA_DeleteItem(records,1)!=1 || *(const INT *)records!=3 ||
        !equal_item(execute_DSA_GetItemPtr(records,1),&c) ||
        execute_DSA_GetItemPtr(records,3)) ExitProcess(12);
    b.key=7;
    walk.seen=0;
    walk.limit=2;
    execute_DSA_DestroyCallback(records,visit,&walk);
    if (walk.seen!=2 || walk.keys[0]!=9 || walk.keys[1]!=3) ExitProcess(13);
    execute_DSA_DestroyCallback(NULL,NULL,NULL);
    ExitProcess(42);
}
