/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Ordered per the ICompositionPropertySet and ICompositionPropertySet2 ABI. */
typedef struct { FLOAT v[6]; } composition_matrix32;
typedef struct { FLOAT v[16]; } composition_matrix44;
typedef struct { FLOAT x,y,z; } composition_vector3;
typedef struct { FLOAT x,y,z,w; } composition_vector4;
struct composition_entry {
    struct composition_entry *next;
    HSTRING name;
    UINT type;
    IInspectable *reference;
    union {
        UINT32 color;
        composition_matrix32 matrix32;
        composition_matrix44 matrix44;
        composition_vector4 quaternion,vector4;
        FLOAT scalar;
        composition_point vector2;
        composition_vector3 vector3;
        BOOLEAN boolean_value;
    } data;
};
struct animation_binding;
static void release_bindings(struct animation_binding *);
static const IID composition_object_id={0xbcb4ad45,0x7609,0x4550,{0x93,0x4f,0x16,0,0x2a,0x68,0xfd,0xed}};
static const IID composition_object4_id={0x0bb3784c,0x346b,0x4a7c,{0x96,0x6b,0x73,0x10,0x96,0x65,0x53,0xd5}};
static const void *const property_partner_methods[];
static const void *const property_object_methods[];
static const void *const property_object4_methods[];
struct composition_properties {
    composition_value value;
    struct composition_entry *head;
    composition_member interfaces[3];
    struct animation_binding *bindings;
    IInspectable *compositor,*custom;
};
static void free_property_entry(struct composition_entry *entry)
{
    if (entry->reference) IInspectable_Release(entry->reference);
    WindowsDeleteString(entry->name);
    string_free(entry);
}
static void clear_properties(struct composition_properties *obj)
{
    while (obj->head) {
        struct composition_entry *entry=obj->head;
        obj->head=entry->next;
        free_property_entry(entry);
    }
}
static void destroy_properties(composition_value *value)
{
    struct composition_properties *obj=(void *)value;
    if (obj->custom) IInspectable_Release(obj->custom);
    release_bindings(obj->bindings);
    clear_properties(obj);
    IInspectable_Release(obj->compositor);
}
static HRESULT lookup_property(composition_member *part,HSTRING name,BOOL insert,struct composition_entry **out)
{
    if (!WindowsGetStringLen(name)) return E_INVALIDARG;
    struct composition_properties *obj=(void *)part->owner;
    struct composition_entry *entry=obj->head;
    for (;entry;entry=entry->next) {
        INT32 order;
        HRESULT hr=WindowsCompareStringOrdinal(name,entry->name,&order);
        if (FAILED(hr)) return hr;
        if (!order) break;
    }
    if (!entry && insert) {
        entry=string_alloc(sizeof(*entry));
        if (!entry) return E_OUTOFMEMORY;
        HRESULT hr=WindowsDuplicateString(name,&entry->name);
        if (FAILED(hr)) { string_free(entry); return hr; }
        entry->reference=NULL;
        entry->next=obj->head;
        obj->head=entry;
    }
    *out=entry;
    return S_OK;
}
#define COMPOSITION_PROPERTY(number,kind,field) \
static HRESULT WINAPI insert_##field(composition_member *part,HSTRING name,kind value) \
{ \
    struct composition_entry *entry; \
    HRESULT hr=lookup_property(part,name,TRUE,&entry); \
    if (FAILED(hr)) return hr; \
    IInspectable *old=entry->reference; \
    entry->reference=NULL; \
    entry->type=number; \
    entry->data.field=value; \
    if (old) IInspectable_Release(old); \
    return S_OK; \
} \
static HRESULT WINAPI try_##field(composition_member *part,HSTRING name,kind *out,INT32 *status) \
{ \
    if (!out || !status) return E_POINTER; \
    struct composition_entry *entry; \
    HRESULT hr=lookup_property(part,name,FALSE,&entry); \
    if (FAILED(hr)) return hr; \
    *status=!entry ? 2 : entry->type!=number ? 1 : 0; \
    if (!*status) *out=entry->data.field; \
    return S_OK; \
}
COMPOSITION_PROPERTY(1,UINT32,color)
COMPOSITION_PROPERTY(2,composition_matrix32,matrix32)
COMPOSITION_PROPERTY(3,composition_matrix44,matrix44)
COMPOSITION_PROPERTY(4,composition_vector4,quaternion)
COMPOSITION_PROPERTY(5,FLOAT,scalar)
COMPOSITION_PROPERTY(6,composition_point,vector2)
COMPOSITION_PROPERTY(7,composition_vector3,vector3)
COMPOSITION_PROPERTY(8,composition_vector4,vector4)
COMPOSITION_PROPERTY(9,BOOLEAN,boolean_value)
#undef COMPOSITION_PROPERTY
static const void *const property_set_methods[]={COMPOSITION_VALUE_METHODS,
    insert_color,insert_matrix32,insert_matrix44,insert_quaternion,insert_scalar,insert_vector2,insert_vector3,insert_vector4,
    try_color,try_matrix32,try_matrix44,try_quaternion,try_scalar,try_vector2,try_vector3,try_vector4};
static const void *const boolean_property_methods[]={COMPOSITION_VALUE_METHODS,insert_boolean_value,try_boolean_value};
static HRESULT WINAPI new_composition_properties(IInspectable *iface,IInspectable **out)
{
    static const IID id={0xc9d6d202,0x5f67,0x4453,{0x91,0x17,0x9e,0xad,0xd4,0x30,0xd3,0xc2}};
    static const IID second={0xde80731e,0xa211,0x4455,{0x88,0x80,0x7d,0x0f,0x3f,0x6a,0x44,0xfd}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(iface)) return RO_E_CLOSED;
    struct composition_properties *obj=composition_new(sizeof(*obj),L"Windows.UI.Composition.CompositionPropertySet",
                                                       &id,property_set_methods,destroy_properties);
    if (!obj) return E_OUTOFMEMORY;
    obj->value.secondary=(composition_member){boolean_property_methods,&obj->value,&second};
    obj->interfaces[0]=(composition_member){property_object_methods,&obj->value,&composition_object_id};
    obj->interfaces[1]=(composition_member){property_object4_methods,&obj->value,&composition_object4_id};
    obj->value.extra=obj->interfaces;
    static const IID partner={0x83112a11,0x8e47,0x4b0c,{0xa5,0x61,0x9e,0x33,0x4d,0x8f,0x88,0xe3}};
    obj->interfaces[2]=(composition_member){property_partner_methods,&obj->value,&partner};
    obj->value.extra_count=3;
    obj->compositor=iface;
    IInspectable_AddRef(iface);
    *out=(IInspectable *)obj;
    return S_OK;
}
