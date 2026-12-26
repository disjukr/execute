#ifndef EXECUTE_MEMORY_H
#define EXECUTE_MEMORY_H
#include <stddef.h>
#include <stdint.h>
#include "layout.h"
#include "vm-usage.h"
#define PAGE ((unsigned)EXECUTE_PAGE_SIZE)
#define VA_LIMIT (UINT64_C(1) << 47)
__attribute__((import_module("browser"), import_name("beginMapping"))) void begin_mapping(void);
__attribute__((import_module("browser"), import_name("endMapping"))) void end_mapping(void);
__attribute__((import_module("browser"), import_name("sectionAccess")))
void section_access(uint32_t page,unsigned operation);
enum { SECTION_READ, SECTION_WRITE, SECTION_COMMIT, SECTION_NATIVE_WRITE, SECTION_STORED };
void vm_release_frames(void *memory, size_t bytes);
void *vm_frames(size_t bytes);
enum { VM_IMAGE_GROUP=65536 };
struct vm_image;
struct vm_image *vm_open_image(unsigned handle);
void vm_close_image(struct vm_image *image);
unsigned vm_capture_image(unsigned file, size_t length, int executable, unsigned *handle, unsigned *headers);
struct vm_image *vm_adopt_image(unsigned handle);
void vm_read_image(struct vm_image *image, unsigned offset, void *dest, unsigned size);
void vm_defer_image(struct vm_image *image, uintptr_t va, unsigned offset, size_t bytes);
int vm_prepare_contiguous(uintptr_t va, size_t size);
int vm_prepare_image(uintptr_t va,size_t size,size_t raw);
int vm_prepare(uintptr_t va, size_t size);
uint8_t *vm_protections(uintptr_t slab);
int vm_attach_frames(uintptr_t va, void *frames, size_t size);
void vm_install(uintptr_t va, unsigned prot, unsigned rights, int committed, int private_view, int write_watch);
int mark_guest_write_watch(uintptr_t va);
int guest_write_watch_dirty(uintptr_t va);
void clear_guest_write_watch(uintptr_t start,uintptr_t end);
uint32_t query_guest_write_watch(uintptr_t process,uint32_t flags,uintptr_t start,size_t size,
                                 uintptr_t addresses,uintptr_t count,uintptr_t granularity);
uint32_t reset_guest_write_watch(uintptr_t process,uintptr_t start,size_t size);
void vm_clear(uintptr_t va, size_t size);
uint32_t query_guest_vm_usage(uintptr_t output);
struct vm_usage current_vm_usage(void);
void guest_read(void *out, uintptr_t va, size_t size);
void guest_write(uintptr_t va, const void *in, size_t size);
enum { READ = 1, WRITE = 2, EXEC = 4 };
#ifdef EXECUTE_PULMU_CPU
/* Successful translations carry the permissions that can be reused under
 * this lease and the side effects that require the page service instead. */
enum { PULMU_SECTION = 8, PULMU_CODE = 16 };
uint64_t pulmu_page_lookup(uint64_t va,unsigned access);
void pulmu_prepare_low_pages(void);
#endif
enum { VM_ALLOC, VM_FREE, VM_PROTECT, VM_GUEST_ALLOC };
extern unsigned guest_dynamic_code_policy;
unsigned guest_system_images_only(void);
uintptr_t reserve_startup(uintptr_t va, size_t bytes);
uint32_t allocate_guest_stack(uintptr_t *bottom,size_t reserve,size_t commit,uintptr_t *limit);
uint32_t grow_guest_stack(uintptr_t teb,uintptr_t bottom,uintptr_t *limit,uintptr_t address);
void map_page(uintptr_t va, unsigned rights);
void wine_vm_init(uintptr_t start);
int map_shared_user_data(unsigned processors, unsigned physical_pages, const unsigned locales[3]);
uint64_t guest_physical_memory(void);
uint32_t wine_vm_call(unsigned op, uintptr_t process, uintptr_t *addr, size_t *size,
                      uintptr_t zero_bits, unsigned flags, unsigned prot, unsigned *old);
int guest_page_locked(uintptr_t va);
void set_guest_page_lock(uintptr_t va,int lock);
uint32_t guest_lock_memory(uintptr_t process,uintptr_t address,uintptr_t length,unsigned flags,int lock);
uint32_t guest_flush_view(uintptr_t process,uintptr_t address,uintptr_t length,uintptr_t iosb);
unsigned wine_vm_offer(uintptr_t address, size_t size, unsigned priority);
uint32_t query_virtual_memory_basic(uintptr_t address,uintptr_t output,size_t bytes);
uint32_t query_guest_working_set(uintptr_t output,size_t bytes);
uint32_t child_virtual_memory_info(uintptr_t address,void *info);
uint32_t child_memory_call(unsigned operation,uintptr_t process,uintptr_t *addr,size_t *size,
                           uintptr_t zero_bits,unsigned flags,unsigned protection,unsigned *old);
uint32_t child_memory_transfer(uint64_t process,unsigned operation,uintptr_t args);
uintptr_t vm_root(void);
void invalidate_pages(uint64_t start, uint64_t end);
__attribute__((import_module("browser"), import_name("fault"), noreturn))
void guest_memory_fault(uint64_t address,unsigned access,uint32_t status);
static inline void guest_fault(uint64_t address,unsigned access)
{
    guest_memory_fault(address,access,0xc0000005);
}
uint8_t *translate(uint64_t va, unsigned access);
uint32_t nt_memory_call(unsigned op, uint64_t process, uint64_t addr_ptr, uint64_t arg3,
                        uint64_t arg4, uint64_t arg5, uint64_t arg6);
#define WINE_IMPORT(name) __attribute__((import_module("wine"), import_name(name)))
WINE_IMPORT("prepareWine") void prepare_wine(uintptr_t scratch, uintptr_t stack_top);
WINE_IMPORT("RtlValidateHeap") int heap_validate(uintptr_t handle, unsigned flags, uintptr_t ptr);
WINE_IMPORT("RtlSizeHeap") uintptr_t heap_size(uintptr_t handle, unsigned flags, uintptr_t ptr);
WINE_IMPORT("RtlAllocateHeap") uintptr_t heap_alloc(uintptr_t handle, unsigned flags, uintptr_t size);
WINE_IMPORT("RtlReAllocateHeap") uintptr_t heap_realloc(uintptr_t handle, unsigned flags, uintptr_t ptr, uintptr_t size);
WINE_IMPORT("RtlFreeHeap") int heap_free(uintptr_t handle, unsigned flags, uintptr_t ptr);
void *guest_linear(uintptr_t va,size_t size,unsigned access);
void *guest_span(uintptr_t address, uintptr_t offset, size_t size, unsigned access);
void *vm_host(uintptr_t va);
int guest_can_access(uintptr_t va, size_t size, unsigned rights);
#define GUEST_TOKEN_TAG UINT64_C(0x20000000)
#define GUEST_TOKEN_MASK UINT64_C(0x1fffffff)
#define GUEST_IDENTIFICATION_LEVEL 2
struct guest_token_state **thread_token_address(void);
unsigned guest_impersonation_level(void);
uint32_t open_guest_query_token(uint64_t process, unsigned access, uintptr_t output);
uint32_t open_guest_thread_token(uint64_t thread, unsigned access, uintptr_t output, unsigned level);
uint32_t open_initial_thread_token(unsigned access,uintptr_t output,unsigned level,const void *data);
uint32_t check_guest_sandboxed_token(uint64_t handle, uintptr_t output);
uint32_t query_guest_token(uint64_t handle, unsigned kind, uintptr_t output, unsigned capacity, uintptr_t returned);
uint32_t close_guest_query_token(uint64_t handle);
uint32_t duplicate_guest_token_handle(uint64_t handle,uintptr_t output,unsigned access,
                                     unsigned attributes,unsigned options);
uint32_t validate_guest_process_token(uint64_t handle);
uint32_t duplicate_guest_token(uint64_t handle, unsigned access, uintptr_t attributes,
                               unsigned type, uintptr_t output);
uint32_t filter_guest_token(uint64_t handle,unsigned flags,uintptr_t disabled,uintptr_t deleted,
                            uintptr_t restricted,uintptr_t output);
uint32_t set_guest_token(uint64_t handle,unsigned kind,uintptr_t input,unsigned length);
uint32_t guest_token_label(uint64_t handle,unsigned write,uintptr_t values);
uint32_t adjust_guest_privileges(uint64_t handle,unsigned disable,uintptr_t input,unsigned size,
                                 uintptr_t previous,uintptr_t returned);
uint32_t assign_guest_thread_token(uint64_t handle, unsigned *level);
uint32_t guest_impersonation_data(uint64_t handle,unsigned *level,const void **data);
uintptr_t allocate_thread_token(unsigned level,unsigned *active_level);
uint32_t check_guest_token_privileges(uint64_t handle, uintptr_t privileges, uintptr_t result);
/* File handles occupy the same high range with low bits 01. */
#define GUEST_SECTION_TAG UINT64_C(0x40000002)
#define GUEST_SECTION_MASK UINT64_C(0x1ffffffc)
uint32_t query_guest_section(uint64_t handle, unsigned klass, uintptr_t output, size_t size, uintptr_t returned);
uint32_t create_guest_section(uintptr_t output, uint32_t access, uintptr_t attributes,
                              uintptr_t maximum, uint32_t protect, uint32_t flags, uint64_t file);
uint32_t open_guest_section(uintptr_t output, uint32_t access, uintptr_t attributes);
uint32_t duplicate_guest_section(uint64_t handle, uintptr_t output, unsigned access, unsigned attrs, unsigned options);
uint32_t guest_section_flags(uint64_t handle,unsigned argument,uintptr_t reply);
uint32_t guest_section_object(uint64_t handle,unsigned klass,unsigned *values);
uint32_t guest_section_name(uint64_t handle,uint16_t *name,unsigned *chars);
unsigned broker_section_closures(unsigned *handles);
uint32_t broker_section(unsigned process,unsigned handle,void *frames,size_t size,unsigned *info);
uint32_t validate_guest_object_descriptor(uintptr_t address, int named);
uint32_t validate_guest_section_directory(uint64_t root, unsigned creating);
uint32_t map_guest_section(uint64_t section, uint64_t process, uintptr_t address, uint64_t zero_bits,
                           uint64_t commit, uintptr_t offset, uintptr_t size, uint32_t inherit,
                           uint32_t flags, uint32_t protect);
uint32_t unmap_guest_section(uint64_t process, uintptr_t address, uint32_t flags);
uint32_t close_guest_section(uint64_t handle);
struct guest_section;
uint32_t create_composition_section(uintptr_t output, uint64_t length, struct guest_section **owner);
const void *composition_section_range(const struct guest_section *section, size_t offset, size_t length);
void release_guest_section(struct guest_section *section);
uintptr_t claim_borrowed_heap(uintptr_t base, uintptr_t size);
void release_borrowed_heap(uintptr_t base);
size_t map_guest_dib_section_view(uint64_t handle, size_t offset, size_t bytes,
                                  size_t budget, uintptr_t *base, uintptr_t *bits);
void unmap_guest_dib_section_view(uintptr_t base);
uintptr_t map_guest_data_view(size_t size, unsigned writable);
void discard_guest_data_view(uintptr_t address);
void set_guest_nls_peb(uintptr_t peb, uintptr_t ansi, uintptr_t oem, uintptr_t cases);
uint32_t query_guest_thread_information(uint64_t mask, unsigned kind, uintptr_t buffer,
                                       unsigned size, uintptr_t returned, uintptr_t teb,
                                       unsigned pid, unsigned tid);
uint32_t query_guest_system_information_ex(unsigned kind,uintptr_t input,unsigned input_size,
                                           uintptr_t output,unsigned size,uintptr_t length);
uint32_t query_guest_system_information(unsigned kind, uintptr_t buffer, unsigned size, uintptr_t length);
uint32_t connect_guest_base_server(uintptr_t peb, unsigned server, uintptr_t input, unsigned size, uintptr_t server_flag);

#endif
