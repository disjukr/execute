/* Platform bindings for the current-process, anonymous-memory Wine VM profile. */
#define host_page_mask page_mask
#define PROT_NONE 0
/* Guest-only per-page flag. A committed offered page keeps its frame. */
#define VPROT_OFFERED 0x80
#define PROT_READ READ
#define PROT_WRITE WRITE
#define PROT_EXEC EXEC
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#define VIRTUAL_DEBUG_DUMP_VIEW(v) ((void)0)
#define assert(c) do { if (!(c)) __builtin_trap(); } while (0)
typedef int sigset_t;
#define server_enter_uninterrupted_section(m,s) begin_mapping()
#define server_leave_uninterrupted_section(m,s) end_mapping()
static void *address_space_start, *host_addr_space_limit;
#define user_space_wow_limit 0
#define top_down_wow_offset 0
#define use_kernel_writewatch 0
#define arm64ec_view NULL
#define needs_force_exec(p) 0
#define clear_arm64ec_range(a,s) ((void)0)
#define commit_arm64ec_map(v) __builtin_trap()
#define set_arm64ec_range(a,s) __builtin_trap()
#define reset_write_watches(a,s) __builtin_trap()
#define kernel_writewatch_register_range(v,a,s) ((void)0)
#define mem_area_add_view(v) ((void)0)
#define mem_area_remove_view(v) ((void)0)
#define mprotect_range(a,s,c,d) 0 /* set_page_vprot publishes effective PTEs synchronously */
#define anon_mmap_fixed(a,s,p,f) ((void)0) /* discard is implemented by reset_page_vprot */
#define unmap_area(a,s) ((void)0)
#define alloc_pages_vprot(a,s) vm_prepare((uintptr_t)(a),(s))
#define alloc_free_area alloc_reserved_area
#define map_anon_area(s,p,m) MAP_FAILED
#define MAP_FAILED ((void *)-1)
#define errno ENOMEM
#define ENOMEM 12
#define allocate_dos_memory(v,p) STATUS_NOT_SUPPORTED
#define free_pages_preserve_placeholder(v,b,s) STATUS_NOT_SUPPORTED
#define coalesce_placeholders(v,b,s) STATUS_NOT_SUPPORTED
static const struct { SIZE_T LargePageMinimum; } large_pages = { 2 * 1024 * 1024 };
#define user_shared_data (&large_pages)
static struct wine_rb_tree views_tree;
static struct file_view *alloc_view(void);
static void free_view(struct file_view *);
static void *try_map_free_area(void *, void *, ptrdiff_t, void *, size_t, int);
static void *alloc_reserved_area(void *, void *, size_t, int, int, size_t);
static NTSTATUS map_fixed_area(void *, size_t, int);
static void set_page_vprot(void *, size_t, BYTE);
static void set_view_page_vprot(const struct file_view *, void *, size_t, BYTE);
static BOOL set_vprot(struct file_view *, void *, size_t, BYTE);
static BYTE get_page_vprot(const void *);
static SIZE_T get_vprot_range_size(char *, SIZE_T, BYTE, BYTE *);
#define reset_page_vprot(a,s) set_page_vprot(a,s,0)
static void discard_contents(void *addr, size_t size);
#define madvise(a,s,advice) discard_contents(a,s)

static struct file_view *view_block_start, *view_block_end, *next_free_view;
static void *alloc_view_block(size_t bytes) {
    void *block = vm_frames(bytes);
    return block ? block : MAP_FAILED;
}
#define anon_mmap_alloc(bytes,p) alloc_view_block(bytes)
#define page_shift 12
#define pages_vprot_shift 9
#define pages_vprot_mask ((SIZE_T)511)
#define enable_write_exceptions 0
#define is_vprot_exec_write(v) 0
#define set_page_vprot_default(a,s,v) __builtin_trap()
#define set_page_vprot_bits(a,s,v,m) __builtin_trap()
#define view_block_size 65536
