/* SPDX-License-Identifier: LGPL-2.1-or-later */
enum api_member_kind { api_method, api_readonly, api_enum_value, api_event, api_writeable };
struct api_member {
    const WCHAR *name;
    enum api_member_kind kind;
    UINT32 arity;
};

/* Only publish capabilities backed by the guest implementations. A partial
 * runtime class can be present without advertising its unavailable members. */
#define METHOD(name,n) {L##name,api_method,n}
#define READONLY(name) {L##name,api_readonly,0}
#define ENUM_VALUE(name) {L##name,api_enum_value,0}
static const struct api_member api_information_members[]={
    METHOD("IsTypePresent",1),
    METHOD("IsMethodPresent",2), METHOD("IsMethodPresent",3),
    METHOD("IsEventPresent",2), METHOD("IsPropertyPresent",2),
    METHOD("IsReadOnlyPropertyPresent",2), METHOD("IsWriteablePropertyPresent",2),
    METHOD("IsEnumNamedValuePresent",2),
    METHOD("IsApiContractPresent",2), METHOD("IsApiContractPresent",3)
};
static const struct api_member api_guid_members[]={
    METHOD("CreateNewGuid",0), METHOD("Equals",2), READONLY("Empty")
};
static const struct api_member api_region_members[]={READONLY("CodeTwoLetter")};
static const struct api_member api_keyboard_members[]={READONLY("KeyboardPresent")};
static const struct api_member api_contrast_members[]={READONLY("HighContrast")};
static const struct api_member api_core_application_members[]={READONLY("Id"),READONLY("Properties")};
static const struct api_member api_uri_members[]={
    READONLY("AbsoluteUri"),READONLY("DisplayUri"),READONLY("Domain"),READONLY("Extension"),
    READONLY("Fragment"),READONLY("Host"),READONLY("Password"),READONLY("Path"),READONLY("Query"),
    READONLY("RawUri"),READONLY("SchemeName"),READONLY("UserName"),READONLY("Port")
};
static const struct api_member api_uri_factory_members[]={METHOD("CreateUri",1)};
static const struct api_member api_languages_members[]={READONLY("Languages")};
static const struct api_member api_language_instance_members[]={
    READONLY("LanguageTag"),READONLY("DisplayName"),READONLY("NativeName"),READONLY("Script")
};
static const struct api_member api_language_class_members[]={
    READONLY("LanguageTag"),READONLY("DisplayName"),READONLY("NativeName"),READONLY("Script"),READONLY("LayoutDirection")
};
static const struct api_member api_language_layout_members[]={READONLY("LayoutDirection")};
static const struct api_member api_language_factory_members[]={METHOD("CreateLanguage",1)};
static const struct api_member api_core_window_members[]={METHOD("GetForCurrentThread",0)};
static const struct api_member api_data_members[]={READONLY("Current"),READONLY("Version"),READONLY("LocalSettings")};
static const struct api_member api_data_statics_members[]={READONLY("Current")};
static const struct api_member api_data_interface_members[]={READONLY("Version"),READONLY("LocalSettings")};
static const struct api_member api_container_members[]={READONLY("Name"),READONLY("Locality"),READONLY("Values")};
static const struct api_member api_value_statics_members[]={
    METHOD("CreateEmpty",0),
    METHOD("CreateUInt8",1), METHOD("CreateInt16",1), METHOD("CreateUInt16",1),
    METHOD("CreateInt32",1), METHOD("CreateUInt32",1), METHOD("CreateInt64",1), METHOD("CreateUInt64",1),
    METHOD("CreateSingle",1), METHOD("CreateDouble",1), METHOD("CreateChar16",1),
    METHOD("CreateBoolean",1), METHOD("CreateString",1), METHOD("CreateGuid",1),
    METHOD("CreateDateTime",1), METHOD("CreateTimeSpan",1), METHOD("CreatePoint",1),
    METHOD("CreateSize",1), METHOD("CreateRect",1),
    METHOD("CreateUInt8Array",1), METHOD("CreateInt16Array",1), METHOD("CreateUInt16Array",1),
    METHOD("CreateInt32Array",1), METHOD("CreateUInt32Array",1), METHOD("CreateInt64Array",1),
    METHOD("CreateUInt64Array",1), METHOD("CreateSingleArray",1), METHOD("CreateDoubleArray",1),
    METHOD("CreateChar16Array",1), METHOD("CreateBooleanArray",1), METHOD("CreateStringArray",1),
    METHOD("CreateGuidArray",1), METHOD("CreateDateTimeArray",1), METHOD("CreateTimeSpanArray",1),
    METHOD("CreatePointArray",1), METHOD("CreateSizeArray",1), METHOD("CreateRectArray",1)
};
static const struct api_member api_value_members[]={
    READONLY("Type"), READONLY("IsNumericScalar"),
    METHOD("GetUInt8",0), METHOD("GetInt16",0), METHOD("GetUInt16",0), METHOD("GetInt32",0),
    METHOD("GetUInt32",0), METHOD("GetInt64",0), METHOD("GetUInt64",0), METHOD("GetSingle",0),
    METHOD("GetDouble",0), METHOD("GetChar16",0), METHOD("GetBoolean",0), METHOD("GetString",0),
    METHOD("GetGuid",0), METHOD("GetDateTime",0), METHOD("GetTimeSpan",0), METHOD("GetPoint",0),
    METHOD("GetSize",0), METHOD("GetRect",0),
    METHOD("GetUInt8Array",0), METHOD("GetInt16Array",0), METHOD("GetUInt16Array",0),
    METHOD("GetInt32Array",0), METHOD("GetUInt32Array",0), METHOD("GetInt64Array",0),
    METHOD("GetUInt64Array",0), METHOD("GetSingleArray",0), METHOD("GetDoubleArray",0),
    METHOD("GetChar16Array",0), METHOD("GetBooleanArray",0), METHOD("GetStringArray",0),
    METHOD("GetGuidArray",0), METHOD("GetDateTimeArray",0), METHOD("GetTimeSpanArray",0),
    METHOD("GetPointArray",0), METHOD("GetSizeArray",0), METHOD("GetRectArray",0)
};
static const struct api_member api_property_types[]={
    ENUM_VALUE("Empty"), ENUM_VALUE("UInt8"), ENUM_VALUE("Int16"), ENUM_VALUE("UInt16"),
    ENUM_VALUE("Int32"), ENUM_VALUE("UInt32"), ENUM_VALUE("Int64"), ENUM_VALUE("UInt64"),
    ENUM_VALUE("Single"), ENUM_VALUE("Double"), ENUM_VALUE("Char16"), ENUM_VALUE("Boolean"),
    ENUM_VALUE("String"), ENUM_VALUE("Inspectable"), ENUM_VALUE("DateTime"), ENUM_VALUE("TimeSpan"),
    ENUM_VALUE("Guid"), ENUM_VALUE("Point"), ENUM_VALUE("Size"), ENUM_VALUE("Rect"),
    ENUM_VALUE("OtherType"), ENUM_VALUE("UInt8Array"), ENUM_VALUE("Int16Array"), ENUM_VALUE("UInt16Array"),
    ENUM_VALUE("Int32Array"), ENUM_VALUE("UInt32Array"), ENUM_VALUE("Int64Array"), ENUM_VALUE("UInt64Array"),
    ENUM_VALUE("SingleArray"), ENUM_VALUE("DoubleArray"), ENUM_VALUE("Char16Array"), ENUM_VALUE("BooleanArray"),
    ENUM_VALUE("StringArray"), ENUM_VALUE("InspectableArray"), ENUM_VALUE("DateTimeArray"),
    ENUM_VALUE("TimeSpanArray"), ENUM_VALUE("GuidArray"), ENUM_VALUE("PointArray"), ENUM_VALUE("SizeArray"),
    ENUM_VALUE("RectArray"), ENUM_VALUE("OtherTypeArray")
};
#undef ENUM_VALUE
#undef READONLY
#undef METHOD

#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
struct package_catalog;
static struct package_catalog *current_package_catalog(void);
#endif
struct api_type {
    const WCHAR *name;
    const struct api_member *members;
    UINT32 count;
};
static const struct api_type *api_find_type(HSTRING type)
{
#define TYPE(name,members) {name,members,ARRAYSIZE(members)}
    static const struct api_type types[]={
        TYPE(L"Windows.Devices.Input.KeyboardCapabilities",api_keyboard_members),
        TYPE(L"Windows.Devices.Input.IKeyboardCapabilities",api_keyboard_members),
        TYPE(L"Windows.UI.ViewManagement.AccessibilitySettings",api_contrast_members),
        TYPE(L"Windows.UI.ViewManagement.IAccessibilitySettings",api_contrast_members),
        TYPE(L"Windows.ApplicationModel.Core.CoreApplication",api_core_application_members),
        TYPE(L"Windows.ApplicationModel.Core.ICoreApplication",api_core_application_members),
        TYPE(L"Windows.Foundation.Uri",api_uri_members),
        TYPE(L"Windows.Foundation.IUriRuntimeClass",api_uri_members),
        TYPE(L"Windows.Foundation.IUriRuntimeClassFactory",api_uri_factory_members),
        TYPE(L"Windows.UI.Core.CoreWindow",api_core_window_members),
        TYPE(L"Windows.UI.Core.ICoreWindowStatic",api_core_window_members),
        TYPE(api_information_name,api_information_members),
        TYPE(L"Windows.Foundation.Metadata.IApiInformationStatics",api_information_members),
        TYPE(guid_helper_name,api_guid_members),
        TYPE(L"Windows.Foundation.IGuidHelperStatics",api_guid_members),
        TYPE(L"Windows.Foundation.PropertyValue",api_value_statics_members),
        TYPE(L"Windows.Foundation.IPropertyValueStatics",api_value_statics_members),
        TYPE(L"Windows.Foundation.IPropertyValue",api_value_members),
        TYPE(L"Windows.Foundation.PropertyType",api_property_types),
        TYPE(region_class_name,api_region_members),
        TYPE(L"Windows.Globalization.IGeographicRegion",api_region_members),
        TYPE(L"Windows.Globalization.ApplicationLanguages",api_languages_members),
        TYPE(L"Windows.Globalization.IApplicationLanguagesStatics",api_languages_members),
        TYPE(L"Windows.Globalization.Language",api_language_class_members),
        TYPE(L"Windows.Globalization.ILanguage",api_language_instance_members),
        TYPE(L"Windows.Globalization.ILanguage2",api_language_layout_members),
        TYPE(L"Windows.Globalization.ILanguageFactory",api_language_factory_members),
        TYPE(settings_data_name,api_data_members),
        TYPE(L"Windows.Storage.IApplicationDataStatics",api_data_statics_members),
        TYPE(L"Windows.Storage.IApplicationData",api_data_interface_members),
        TYPE(settings_container_name,api_container_members),
        TYPE(L"Windows.Storage.IApplicationDataContainer",api_container_members),
        {settings_set_name,NULL,0},
        {L"Windows.Foundation.Collections.IPropertySet",NULL,0}
    };
    for (unsigned i=0;i<ARRAYSIZE(types);++i) if (runtime_name_is(type,types[i].name)) return &types[i];
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    /* The package resolver provides these classes through Windows.UI.Xaml.
     * WinUI checks the writable flag before copying color mode to a new icon. */
    static const struct api_member icon[]={
        {L"UriSource",api_writeable,0},{L"ShowAsMonochrome",api_writeable,0}
    };
    static const struct api_type xaml[]={
        TYPE(L"Windows.UI.Xaml.Controls.BitmapIcon",icon),
        TYPE(L"Windows.UI.Xaml.Controls.BitmapIconSource",icon),
        TYPE(L"Windows.UI.Xaml.Controls.IBitmapIconSource",icon),
        {L"Windows.UI.Xaml.Controls.IBitmapIcon",icon,1},
        {L"Windows.UI.Xaml.Controls.IBitmapIcon2",icon+1,1}
    };
    if (current_package_catalog()) for (unsigned i=0;i<ARRAYSIZE(xaml);++i)
        if (runtime_name_is(type,xaml[i].name)) return &xaml[i];
#endif
#undef TYPE
    return NULL;
}

static HRESULT api_find_member(HSTRING type,HSTRING name,enum api_member_kind kind,
                               UINT32 arity,BOOL check_arity,boolean *value)
{
    if (!type || !value) return E_INVALIDARG;
    *value=FALSE;
    const struct api_type *entry=api_find_type(type);
    if (entry && name) for (UINT32 i=0;i<entry->count;++i) {
        const struct api_member *member=&entry->members[i];
        if (member->kind==kind && (!check_arity || member->arity==arity) && runtime_name_is(name,member->name)) {
            *value=TRUE;
            break;
        }
    }
    return S_OK;
}

static HRESULT WINAPI api_information_statics_IsTypePresent(IApiInformationStatics *self,HSTRING type,boolean *value)
{
    if (!type || !value) return E_INVALIDARG;
    *value=api_find_type(type)!=NULL;
    return S_OK;
}

#define MEMBER_QUERY(name,kind) \
static HRESULT WINAPI api_information_statics_##name(IApiInformationStatics *self,HSTRING type,HSTRING member,boolean *value) \
{ return api_find_member(type,member,kind,0,FALSE,value); }
MEMBER_QUERY(IsMethodPresent,api_method)
MEMBER_QUERY(IsEventPresent,api_event)
MEMBER_QUERY(IsReadOnlyPropertyPresent,api_readonly)
MEMBER_QUERY(IsWriteablePropertyPresent,api_writeable)
MEMBER_QUERY(IsEnumNamedValuePresent,api_enum_value)
#undef MEMBER_QUERY

static HRESULT WINAPI api_information_statics_IsMethodPresentWithArity(IApiInformationStatics *self,HSTRING type,
        HSTRING method,UINT32 count,boolean *value)
{
    return api_find_member(type,method,api_method,count,TRUE,value);
}

static HRESULT WINAPI api_information_statics_IsPropertyPresent(IApiInformationStatics *self,HSTRING type,
        HSTRING property,boolean *value)
{
    HRESULT status=api_find_member(type,property,api_readonly,0,FALSE,value);
    if (SUCCEEDED(status) && !*value) status=api_find_member(type,property,api_writeable,0,FALSE,value);
    return status;
}

static HRESULT WINAPI api_information_statics_IsApiContractPresentByMajorAndMinor(IApiInformationStatics *self,
        HSTRING contract,UINT16 major,UINT16 minor,boolean *value)
{
    if (!contract || !value) return E_INVALIDARG;
    /* Wine publishes whole major versions. A later major also satisfies
     * earlier minor revisions, but no revision beyond the last .0. */
    unsigned version=(unsigned)major + (minor!=0);
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    /* FrameworkUdk chooses the private DComp ABI from this contract.
     * Windows 11 packaged applications load the system compositor. */
    if (current_package_catalog() && CompareStringOrdinal(WindowsGetStringRawBuffer(contract,NULL),-1,
            L"Windows.Foundation.UniversalApiContract",-1,TRUE)==CSTR_EQUAL) {
        *value=version<=19;
        return S_OK;
    }
#endif
    *value=is_api_contract_present(contract,version);
    return S_OK;
}

static HRESULT WINAPI api_information_statics_IsApiContractPresentByMajor(IApiInformationStatics *self,
        HSTRING contract,UINT16 major,boolean *value)
{
    return api_information_statics_IsApiContractPresentByMajorAndMinor(self,contract,major,0,value);
}
