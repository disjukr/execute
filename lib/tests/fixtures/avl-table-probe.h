#include "../../wine/ntdll/avl-table.h"

struct avl_fixture_entry { int key; UINT64 payload; };
enum { fixture_avl_entries=63 };

static struct {
    struct {
        struct avl_links links;
        struct avl_fixture_entry entry;
    } pool[fixture_avl_entries];
    unsigned next,returned;
    BOOL fail;
} avl_fixture;

static enum avl_order WINAPI compare_avl_fixture(struct avl_table *table,void *left,void *right)
{
    if (table->context!=&avl_fixture) ExitProcess(534);
    const struct avl_fixture_entry *a=left,*b=right;
    return a->key==b->key ? avl_equal : a->key<b->key ? avl_less : avl_greater;
}

static void *WINAPI allocate_avl_fixture(struct avl_table *table,LONG size)
{
    if (table->context!=&avl_fixture || size!=sizeof(avl_fixture.pool[0])) ExitProcess(535);
    if (avl_fixture.fail || avl_fixture.next>=fixture_avl_entries) return NULL;
    return &avl_fixture.pool[avl_fixture.next++];
}

static void WINAPI free_avl_fixture(struct avl_table *table,void *node)
{
    if (table->context!=&avl_fixture) ExitProcess(536);
    const struct avl_fixture_entry *entry=(void *)((struct avl_links *)node+1);
    if (entry->key<0 || entry->key>=fixture_avl_entries || node!=&avl_fixture.pool[entry->key] ||
        !entry->payload) ExitProcess(536);
    avl_fixture.pool[entry->key].entry.payload=0;
    ++avl_fixture.returned;
}

static unsigned check_avl_balance(struct avl_links *node,struct avl_links *parent)
{
    if (!node) return 0;
    if (node->parent!=parent) ExitProcess(537);
    unsigned left=check_avl_balance(node->left,node);
    unsigned right=check_avl_balance(node->right,node);
    int balance=(int)right-(int)left;
    if (balance< -1 || balance>1 || node->balance!=balance) ExitProcess(537);
    return 1+(left>right ? left : right);
}

static void check_avl_table(void)
{
    HMODULE ntdll=LoadLibraryW(L"ntdll.dll");
    if (!ntdll) ExitProcess(545);
    void (WINAPI *init)(struct avl_table *,avl_compare,avl_allocate,avl_free,void *)=
        (void *)required(ntdll,"RtlInitializeGenericTableAvl");
    void *(WINAPI *insert)(struct avl_table *,void *,LONG,BOOLEAN *)=
        (void *)required(ntdll,"RtlInsertElementGenericTableAvl");
    void *(WINAPI *lookup)(struct avl_table *,void *)=(void *)required(ntdll,"RtlLookupElementGenericTableAvl");
    BOOLEAN (WINAPI *delete_element)(struct avl_table *,void *)=
        (void *)required(ntdll,"RtlDeleteElementGenericTableAvl");
    void *(WINAPI *next)(struct avl_table *,void **)=
        (void *)required(ntdll,"RtlEnumerateGenericTableWithoutSplayingAvl");
    ULONG (WINAPI *count)(struct avl_table *)=(void *)required(ntdll,"RtlNumberGenericTableElementsAvl");
    BOOLEAN (WINAPI *empty)(struct avl_table *)=(void *)required(ntdll,"RtlIsGenericTableEmptyAvl");
    struct avl_table table;
    struct avl_fixture_entry *kept[fixture_avl_entries], probe={0,0xabcdef0000000042ull};
    void *cursor=NULL;
    BOOLEAN added=TRUE;
    avl_fixture.next=avl_fixture.returned=0;
    init(&table,compare_avl_fixture,allocate_avl_fixture,free_avl_fixture,&avl_fixture);
    avl_fixture.fail=TRUE;
    if (!empty(&table) || next(&table,&cursor) ||
        insert(&table,&probe,sizeof(probe),&added) || added || count(&table))
        ExitProcess(538);
    avl_fixture.fail=FALSE;
    for (int i=0;i<fixture_avl_entries;++i) {
        probe.key=i;
        kept[i]=insert(&table,&probe,sizeof(probe),&added);
        if (!kept[i] || !added || kept[i]==&probe || kept[i]->key!=i ||
            kept[i]->payload!=probe.payload || count(&table)!=(ULONG)(i+1) ||
            check_avl_balance(table.root.right,&table.root)!=table.depth)
            ExitProcess(539);
    }
    for (int i=0;i<fixture_avl_entries;++i)
        if (next(&table,&cursor)!=kept[i]) ExitProcess(540);
    probe.key=17;
    probe.payload=0;
    if (next(&table,&cursor) || next(&table,&cursor) || empty(&table) ||
        lookup(&table,&probe)!=kept[17] || insert(&table,&probe,sizeof(probe),&added)!=kept[17] ||
        added || !kept[17]->payload || avl_fixture.next!=fixture_avl_entries)
        ExitProcess(541);
    for (unsigned i=0;i<fixture_avl_entries;++i) {
        probe.key=(i*17+31)%fixture_avl_entries;
        if (!delete_element(&table,&probe) || delete_element(&table,&probe) ||
            lookup(&table,&probe) || count(&table)!=fixture_avl_entries-i-1 ||
            avl_fixture.returned!=i+1 || check_avl_balance(table.root.right,&table.root)!=table.depth)
            ExitProcess(542);
        cursor=NULL;
        for (int j=0;j<fixture_avl_entries;++j)
            if (avl_fixture.pool[j].entry.payload && next(&table,&cursor)!=kept[j]) ExitProcess(543);
        if (next(&table,&cursor)) ExitProcess(543);
    }
    if (!empty(&table) || table.depth || table.root.right || !FreeLibrary(ntdll)) ExitProcess(544);
}
