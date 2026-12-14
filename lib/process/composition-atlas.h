/* SPDX-License-Identifier: MIT
 * Browser D3D11 atlases. The existing process server owns surface handles
 * and presentation tokens. Tagged backings never name KMT allocations. */
struct browser_atlas {
    uint64_t address;
    unsigned width,height,format,key,binding,handle,origin;
};
static struct browser_atlas browser_atlases[128];
static unsigned next_browser_atlas;
static struct browser_atlas *browser_atlas_for(unsigned key)
{
    struct browser_atlas *a=&browser_atlases[key%128];
    return key && key==a->key ? a : NULL;
}
EXPORT("createBrowserAtlas") unsigned create_browser_atlas(uint64_t address,unsigned w,unsigned h,unsigned format)
{
    if (!w || !h || w>2048 || h>2048 || (format!=65 && format!=87 && format!=28) ||
            !guest_can_access(address,w*h*(format==65?1:4),READ)) return 0;
    unsigned v[4]={0},key=0;
    begin_mapping();
    for (unsigned j=0;j<128 && next_browser_atlas<0x7fffffffu;j++) {
        unsigned candidate=0x80000000u|++next_browser_atlas;
        if (!browser_atlases[candidate%128].key) {key=candidate;break;}
    }
    if (!key) { end_mapping(); return 0; }
    struct browser_atlas *a=&browser_atlases[key%128];
    a->key=key;
    end_mapping();
    unsigned handle=0,resource=0;
    if (process_request(RPC_COMPOSITION_SURFACE_CREATE,3,0,NULL,NULL,v)) goto failed;
    handle=v[0];
    begin_mapping();
    unsigned status=process_request(RPC_WARP_SHARE_RESOURCE,key,0,NULL,NULL,v);
    end_mapping();
    if (status) goto failed;
    resource=v[0];
    if (process_request(RPC_COMPOSITION_SURFACE_BIND,handle,resource,NULL,NULL,v)) goto failed;
    begin_mapping();
    *a=(struct browser_atlas){address,w,h,format,key,v[0],handle,0};
    end_mapping();
    process_request(RPC_NATIVE_OBJECT_CLOSE,resource,0,NULL,NULL,v);
    return handle;
failed:
    if (resource) process_request(RPC_NATIVE_OBJECT_CLOSE,resource,0,NULL,NULL,v);
    if (handle) process_request(RPC_NATIVE_OBJECT_CLOSE,handle,0,NULL,NULL,v);
    begin_mapping();
    a->key=0;
    end_mapping();
    return 0;
}
EXPORT("shareBrowserAtlas") unsigned share_browser_atlas(unsigned handle,uint64_t address,unsigned access)
{
    unsigned v[4]={0},result=0;
    if (!address || !handle || !access || (access&~0x80000001u)) return 0;
    begin_mapping();
    for (unsigned i=0;i<128;i++) {
        struct browser_atlas *a=&browser_atlases[i];
        if (a->handle!=handle || a->address!=address) continue;
        if (!process_request(RPC_WARP_SHARE_RESOURCE,a->key,access,NULL,NULL,v)) result=v[0];
        break;
    }
    end_mapping();
    return result;
}
/* Resolve duplicate NT handles through the process server. Return only
 * the owning process's surface ID, never a guest pixel pointer. */
EXPORT("resolveBrowserAtlas") unsigned resolve_browser_atlas(unsigned handle)
{
    unsigned v[4]={0},id=0;
    begin_mapping();
    if (!process_request(RPC_WARP_QUERY_RESOURCE,handle,0,NULL,NULL,v)) {
        struct browser_atlas *a=browser_atlas_for(v[0]);
        if (a) id=a->handle;
    }
    end_mapping();
    return id;
}
EXPORT("releaseBrowserAtlas") void release_browser_atlas(unsigned handle,uint64_t address)
{
    begin_mapping();
    for (unsigned i=0;i<128;i++) {
        struct browser_atlas *a=&browser_atlases[i];
        if (a->handle==handle && a->address==address) *a=(struct browser_atlas){0};
    }
    end_mapping();
}
EXPORT("presentBrowserAtlases") unsigned present_browser_atlases(unsigned token)
{
    unsigned v[4]={0};
    begin_mapping();
    for (unsigned i=0;i<128;i++) {
        unsigned key=browser_atlases[i].key;
        if (key && !process_request(RPC_COMPOSITION_PRESENT,token,key,NULL,NULL,v)) {
            unsigned count=v[2];
            for (unsigned j=0;j<count;j++) {
                if (j && process_request(RPC_COMPOSITION_TOKEN_ENTRY,token,j,NULL,NULL,v)) break;
                struct browser_atlas *a=browser_atlas_for(v[1]);
                if (a && a->binding==v[0]) a->origin=v[3];
            }
            end_mapping();
            return 0;
        }
    }
    end_mapping();
    return 0xc0000008;
}
