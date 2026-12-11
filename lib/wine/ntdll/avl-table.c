#include <windows.h>
#include <limits.h>
#include "avl-table.h"

static void *avl_data(struct avl_links *node)
{
    return node+1;
}

static struct avl_links *avl_minimum(struct avl_links *node)
{
    while (node->left) node=node->left;
    return node;
}

static unsigned avl_height(const struct avl_links *node)
{
    return node ? node->height : 0;
}

static void avl_update(struct avl_links *node)
{
    int left=avl_height(node->left),right=avl_height(node->right);
    node->height=1+(left>right ? left : right);
    node->balance=right-left;
}

static void avl_replace(struct avl_links *node,struct avl_links *replacement)
{
    struct avl_links *parent=node->parent;
    if (parent->left==node) parent->left=replacement;
    else parent->right=replacement;
    if (replacement) replacement->parent=parent;
}

static struct avl_links *avl_rotate_left(struct avl_links *node)
{
    struct avl_links *right=node->right;
    avl_replace(node,right);
    node->right=right->left;
    if (node->right) node->right->parent=node;
    right->left=node;
    node->parent=right;
    avl_update(node);
    avl_update(right);
    return right;
}

static struct avl_links *avl_rotate_right(struct avl_links *node)
{
    struct avl_links *left=node->left;
    avl_replace(node,left);
    node->left=left->right;
    if (node->left) node->left->parent=node;
    left->right=node;
    node->parent=left;
    avl_update(node);
    avl_update(left);
    return left;
}

static void avl_rebalance(struct avl_table *table,struct avl_links *node)
{
    while (node!=&table->root) {
        avl_update(node);
        if (node->balance>1) {
            if (node->right->balance<0) avl_rotate_right(node->right);
            node=avl_rotate_left(node);
        } else if (node->balance< -1) {
            if (node->left->balance>0) avl_rotate_left(node->left);
            node=avl_rotate_right(node);
        }
        node=node->parent;
    }
    table->depth=avl_height(table->root.right);
}

/* On a miss, parent and the empty child slot identify the insertion point. */
static struct avl_links **avl_find(struct avl_table *table,void *buffer,struct avl_links **parent)
{
    struct avl_links **slot=&table->root.right;
    *parent=&table->root;
    while (*slot) {
        struct avl_links *node=*slot;
        enum avl_order order=table->compare(table,buffer,avl_data(node));
        if (order==avl_equal) break;
        *parent=node;
        slot=order==avl_less ? &node->left : &node->right;
    }
    return slot;
}

void WINAPI RtlInitializeGenericTableAvl(struct avl_table *table,avl_compare compare,
                                        avl_allocate allocate,avl_free free,void *context)
{
    BYTE *bytes=(BYTE *)table;
    for (unsigned i=0;i<sizeof(*table);++i) bytes[i]=0;
    table->root.parent=&table->root;
    table->compare=compare;
    table->allocate=allocate;
    table->free=free;
    table->context=context;
}

void *WINAPI RtlInsertElementGenericTableAvl(struct avl_table *table,void *buffer,LONG size,BOOLEAN *added)
{
    struct avl_links *parent;
    struct avl_links **slot=avl_find(table,buffer,&parent);
    if (added) *added=FALSE;
    if (*slot) return avl_data(*slot);
    if (size<0 || size>LONG_MAX-(LONG)sizeof(struct avl_links) || table->count==MAXDWORD)
        return NULL;
    struct avl_links *node=table->allocate(table,size+sizeof(*node));
    if (!node) return NULL;
    *node=(struct avl_links){.parent=parent,.height=1};
    BYTE *dest=avl_data(node);
    const BYTE *src=buffer;
    for (LONG i=0;i<size;++i) dest[i]=src[i];
    *slot=node;
    ++table->count;
    avl_rebalance(table,parent);
    if (added) *added=TRUE;
    return dest;
}

void *WINAPI RtlLookupElementGenericTableAvl(struct avl_table *table,void *buffer)
{
    struct avl_links *parent;
    struct avl_links *node=*avl_find(table,buffer,&parent);
    return node ? avl_data(node) : NULL;
}

BOOLEAN WINAPI RtlDeleteElementGenericTableAvl(struct avl_table *table,void *buffer)
{
    struct avl_links *parent;
    struct avl_links *node=*avl_find(table,buffer,&parent);
    if (!node) return FALSE;
    parent=node->parent;
    if (!node->left || !node->right) avl_replace(node,node->left ? node->left : node->right);
    else {
        /* Move links, leaving every surviving caller-data pointer intact. */
        struct avl_links *next=avl_minimum(node->right);
        parent=next;
        if (next->parent!=node) {
            parent=next->parent;
            avl_replace(next,next->right);
            next->right=node->right;
            next->right->parent=next;
        }
        avl_replace(node,next);
        next->left=node->left;
        next->left->parent=next;
    }
    --table->count;
    ++table->delete_count;
    if (table->restart_key==node) table->restart_key=NULL;
    table->ordered_pointer=NULL;
    table->ordered_element=0;
    avl_rebalance(table,parent);
    table->free(table,node);
    return TRUE;
}

void *WINAPI RtlEnumerateGenericTableWithoutSplayingAvl(struct avl_table *table,void **restart)
{
    struct avl_links *node=*restart;
    if (!node) {
        if (!table->root.right) return NULL;
        node=avl_minimum(table->root.right);
    } else if (node->right) node=avl_minimum(node->right);
    else {
        while (node->parent->right==node && node->parent!=&table->root)
            node=node->parent;
        node=node->parent;
        if (node==&table->root) return NULL;
    }
    *restart=node;
    return avl_data(node);
}

ULONG WINAPI RtlNumberGenericTableElementsAvl(struct avl_table *table)
{
    return table->count;
}

BOOLEAN WINAPI RtlIsGenericTableEmptyAvl(struct avl_table *table)
{
    return !table->count;
}
