/* SPDX-License-Identifier: LGPL-2.1-or-later
 * A bundled side-by-side assembly. Feed its class declarations through
 * Wine's normal manifest parser so lookup uses the active thread context
 * and the process fallback, including after DeactivateActCtx. */
#define CONTROLS_MANIFEST(arch) \
    "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">" \
    "<assemblyIdentity type=\"win32\" name=\"Microsoft.Windows.Common-Controls\" " \
    "version=\"6.0.0.0\" processorArchitecture=\"" arch "\" publicKeyToken=\"6595b64144ccf1df\"/>" \
    "<file name=\"comctl32.dll\">" \
    "<windowClass versioned=\"yes\">Button</windowClass>" \
    "<windowClass versioned=\"yes\">ComboBox</windowClass>" \
    "<windowClass versioned=\"yes\">Edit</windowClass>" \
    "<windowClass versioned=\"yes\">ListBox</windowClass>" \
    "<windowClass versioned=\"yes\">ScrollBar</windowClass>" \
    "<windowClass versioned=\"yes\">Static</windowClass>" \
    "<windowClass versioned=\"yes\">SysHeader32</windowClass>" \
    "<windowClass versioned=\"yes\">SysListView32</windowClass>" \
    "<windowClass versioned=\"yes\">SysTreeView32</windowClass>" \
    "</file></assembly>"

static NTSTATUS load_controls_assembly(struct actctx_loader *loader,struct assembly_identity *id,
                                       HMODULE module)
{
    static const char native[]=CONTROLS_MANIFEST("amd64"),wow[]=CONTROLS_MANIFEST("x86");
    if (!is_matching_string(id->name,L"Microsoft.Windows.Common-Controls") ||
        !is_matching_string(id->public_key,L"6595b64144ccf1df") ||
        !is_matching_string(id->type,L"win32") || id->version.major!=6 ||
        id->version.minor || id->version.build || id->version.revision)
        return STATUS_SXS_ASSEMBLY_NOT_FOUND;
    const IMAGE_NT_HEADERS *nt=RtlImageNtHeader(module);
    BOOL x86=nt && nt->FileHeader.Machine==IMAGE_FILE_MACHINE_I386;
    if (id->arch && !is_matching_string(id->arch,current_archW) &&
        !is_matching_string(id->arch,x86 ? L"x86" : L"amd64")) return STATUS_SXS_ASSEMBLY_NOT_FOUND;
    return parse_manifest(loader,id,L"\\??\\C:\\Windows\\WinSxS\\Manifests\\Microsoft.Windows.Common-Controls.manifest",
                          NULL,NULL,TRUE,x86 ? wow : native,x86 ? sizeof(wow)-1 : sizeof(native)-1);
}
#undef CONTROLS_MANIFEST
