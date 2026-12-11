#ifndef EXECUTE_NTDLL_AVL_TABLE_H
#define EXECUTE_NTDLL_AVL_TABLE_H

/* AMD64 RTL_BALANCED_LINKS and RTL_AVL_TABLE from Wine's ddk/ntddk.h.
 * The height fits in the AMD64 links' tail padding, before caller data. */
struct avl_links {
    struct avl_links *parent,*left,*right;
    signed char balance;
    BYTE reserved[3];
    ULONG height;
};

struct avl_table;
enum avl_order { avl_less,avl_greater,avl_equal };
typedef enum avl_order (WINAPI *avl_compare)(struct avl_table *,void *,void *);
typedef void *(WINAPI *avl_allocate)(struct avl_table *,LONG);
typedef void (WINAPI *avl_free)(struct avl_table *,void *);

struct avl_table {
    struct avl_links root;
    void *ordered_pointer;
    ULONG ordered_element,count,depth;
    struct avl_links *restart_key;
    ULONG delete_count;
    avl_compare compare;
    avl_allocate allocate;
    avl_free free;
    void *context;
};

_Static_assert(sizeof(struct avl_links)==32,"AMD64 RTL_BALANCED_LINKS");
_Static_assert(sizeof(struct avl_table)==104,"AMD64 RTL_AVL_TABLE");

#endif
