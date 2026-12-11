/* Query the guest's disabled energy saver and unpublished DX database
 * notification state without opening the host WNF namespace. */
static uint32_t query_guest_wnf_state(uintptr_t name,uintptr_t type,uintptr_t scope,
                                      uintptr_t stamp_out,uintptr_t buffer,uintptr_t size_out)
{
    enum {
        access_violation=0xc0000005, invalid_parameter=0xc000000d,
        buffer_too_small=0xc0000023, not_supported=0xc00000bb
    };
    const uint64_t energy_saver_name=UINT64_C(0x41c6013da3bc2075);
    const uint64_t dx_database_name=UINT64_C(0x41c61629a3bd0075);
    /* Bit 1 is clear when the saver is off. The second word carries the
     * native desktop value when the guest has no battery policy. */
    const uint32_t energy_saver[2]={1,UINT32_MAX};
    uint64_t state;
    uint32_t capacity;
    if (!guest_can_access(name,sizeof(state),READ) ||
        (type && !guest_can_access(type,16,READ)) ||
        !guest_can_access(stamp_out,sizeof(uint32_t),WRITE) ||
        !guest_can_access(size_out,sizeof(capacity),READ|WRITE)) return access_violation;
    guest_read(&state,name,sizeof(state));
    guest_read(&capacity,size_out,sizeof(capacity));
    if (!state) return invalid_parameter;
    if (scope || (state!=energy_saver_name && state!=dx_database_name)) return not_supported;

    const uint32_t size=state==energy_saver_name ? sizeof(energy_saver) : 0;
    const uint32_t stamp=state==energy_saver_name ? 1 : 0;
    /* Probe only the portion the guest provider can address, including a
     * nonempty buffer supplied for a state that has no data. */
    const uint32_t span=size && size<capacity ? size : capacity;
    if (capacity && !guest_can_access(buffer,size ? span : 1,WRITE)) return access_violation;
    guest_write(stamp_out,&stamp,sizeof(stamp));
    guest_write(size_out,&size,sizeof(size));
    if (capacity<size) return buffer_too_small;
    if (size) guest_write(buffer,energy_saver,size);
    return 0;
}
