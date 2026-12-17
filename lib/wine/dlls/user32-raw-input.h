/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine reserves raw input handles 1 and 2 for the desktop mouse and keyboard.
 * Only these logical devices, never the browser host's HID inventory, are
 * exposed. The server sends their data with the selected hardware message. */
static UINT raw_error(DWORD error)
{
    SetLastError(error);
    return ~0u;
}

UINT WINAPI GetRawInputDeviceList(RAWINPUTDEVICELIST *devices,UINT *count,UINT size)
{
    if (size!=sizeof(*devices)) return raw_error(ERROR_INVALID_PARAMETER);
    if (!count) return raw_error(ERROR_NOACCESS);
    if (!devices) { *count=2; return 0; }
    for (UINT i=0;i<2 && i<*count;i++) devices[i]=(RAWINPUTDEVICELIST){(HANDLE)(UINT_PTR)(i+1),i};
    if (*count<2) { *count=2; return raw_error(ERROR_INSUFFICIENT_BUFFER); }
    return 2;
}

static UINT raw_device_info(HANDLE device,UINT command,void *data,UINT *size,BOOL ansi)
{
    if (!size) return raw_error(ERROR_NOACCESS);
    if (device!=(HANDLE)1 && device!=(HANDLE)2) return raw_error(ERROR_INVALID_HANDLE);
    const BOOL mouse=device==(HANDLE)1;
    const WCHAR *name=mouse ? L"\\\\?\\ROOT#EXECUTE#MOUSE" : L"\\\\?\\ROOT#EXECUTE#KEYBOARD";
    UINT capacity=data ? *size : 0;
    if (command==RIDI_DEVICENAME) {
        UINT n=0;
        while (name[n]) n++;
        *size=n+1;
        if (!data) return 0;
        if (capacity<=n) return raw_error(ERROR_INSUFFICIENT_BUFFER);
        if (ansi) WideCharToMultiByte(CP_ACP,0,name,-1,data,n+1,NULL,NULL);
        else __builtin_memcpy(data,name,(n+1)*sizeof(WCHAR));
        return n;
    }
    if (command==RIDI_PREPARSEDDATA) { *size=0; return 0; }
    if (command!=RIDI_DEVICEINFO) return raw_error(ERROR_INVALID_PARAMETER);
    *size=sizeof(RID_DEVICE_INFO);
    if (!data) return 0;
    if (capacity<*size) return raw_error(ERROR_INSUFFICIENT_BUFFER);
    RID_DEVICE_INFO *info=data;
    *info=(RID_DEVICE_INFO){.cbSize=sizeof(*info),.dwType=mouse ? RIM_TYPEMOUSE : RIM_TYPEKEYBOARD};
    if (mouse) info->mouse=(RID_DEVICE_INFO_MOUSE){.dwNumberOfButtons=GetSystemMetrics(SM_CMOUSEBUTTONS)};
    else info->keyboard=(RID_DEVICE_INFO_KEYBOARD){.dwType=4,.dwNumberOfFunctionKeys=12,
        .dwNumberOfIndicators=3,.dwNumberOfKeysTotal=101};
    return *size;
}

UINT WINAPI GetRawInputDeviceInfoW(HANDLE device,UINT command,void *data,UINT *size)
{
    return raw_device_info(device,command,data,size,FALSE);
}
UINT WINAPI GetRawInputDeviceInfoA(HANDLE device,UINT command,void *data,UINT *size)
{
    return raw_device_info(device,command,data,size,TRUE);
}

static CRITICAL_SECTION raw_lock={NULL,-1,0,NULL,NULL,0};
static RAWINPUTDEVICE *raw_devices;
static UINT raw_count;
static UINT raw_key(const RAWINPUTDEVICE *device)
{
    return MAKELONG(device->usUsage,device->usUsagePage);
}

BOOL WINAPI RegisterRawInputDevices(const RAWINPUTDEVICE *devices,UINT count,UINT size)
{
    if (!devices || !count || size!=sizeof(*devices)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    for (UINT i=0;i<count;i++) {
        DWORD flags=devices[i].dwFlags;
        if (!devices[i].usUsagePage || ((flags&RIDEV_INPUTSINK) && !devices[i].hwndTarget) ||
            ((flags&RIDEV_REMOVE) && devices[i].hwndTarget)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        if (devices[i].hwndTarget && !IsWindow(devices[i].hwndTarget)) {
            SetLastError(ERROR_INVALID_WINDOW_HANDLE);
            return FALSE;
        }
    }
    EnterCriticalSection(&raw_lock);
    DWORD error=ERROR_NOT_ENOUGH_MEMORY;
    UINT n=raw_count;
    SIZE_T bytes;
    if (count>UINT_MAX-n || __builtin_mul_overflow((SIZE_T)(n+count),sizeof(RAWINPUTDEVICE),&bytes)) goto done;
    RAWINPUTDEVICE *next=HeapAlloc(GetProcessHeap(),0,bytes);
    if (!next) goto done;
    if (n) __builtin_memcpy(next,raw_devices,n*sizeof(*next));
    for (UINT i=0;i<count;i++) {
        UINT index=0,key=raw_key(devices+i);
        while (index<n && raw_key(next+index)<key) index++;
        BOOL found=index<n && raw_key(next+index)==key;
        if (devices[i].dwFlags&RIDEV_REMOVE) {
            if (found) { n--; for (UINT j=index;j<n;j++) next[j]=next[j+1]; }
        } else {
            if (!found) { for (UINT j=n;j>index;j--) next[j]=next[j-1]; n++; }
            next[index]=devices[i];
        }
    }
    unsigned args[4]={0,RIDEV_REMOVE,0,RIDEV_REMOVE};
    for (UINT i=0;i<n;i++) {
        if (next[i].usUsagePage!=1) continue;
        const UINT usage=next[i].usUsage;
        if (usage!=2 && usage!=6) continue;
        UINT slot=usage==2 ? 0 : 2;
        args[slot]=(UINT_PTR)next[i].hwndTarget;
        args[slot+1]=next[i].dwFlags;
    }
    error=GuiRequest(NULL,GUI_REGISTER_RAW_INPUT,0,args);
    if (!error) {
        if (raw_devices) HeapFree(GetProcessHeap(),0,raw_devices);
        raw_devices=next;
        raw_count=n;
    } else HeapFree(GetProcessHeap(),0,next);
done:
    LeaveCriticalSection(&raw_lock);
    if (error) SetLastError(error);
    return !error;
}

UINT WINAPI GetRegisteredRawInputDevices(RAWINPUTDEVICE *out,UINT *count,UINT size)
{
    if (!count || size!=sizeof(*out) || (out && !*count)) return raw_error(ERROR_INVALID_PARAMETER);
    EnterCriticalSection(&raw_lock);
    UINT n=raw_count,capacity=out ? *count : 0;
    if (out && n && capacity>=n) __builtin_memcpy(out,raw_devices,n*sizeof(*out));
    LeaveCriticalSection(&raw_lock);
    *count=n;
    if (!out) return 0;
    return capacity>=n ? n : raw_error(ERROR_INSUFFICIENT_BUFFER);
}

static void remember_raw_message(const MSG *msg,const unsigned *packet)
{
    struct guest_user_thread *state=get_guest_user_thread(TRUE);
    if (!state) return;
    const UINT bytes=packet[0]==RIM_TYPEMOUSE ? sizeof(RAWMOUSE) : sizeof(RAWKEYBOARD);
    state->raw_handle=(HRAWINPUT)msg->lParam;
    state->raw.header=(RAWINPUTHEADER){packet[0],sizeof(RAWINPUTHEADER)+bytes,(HANDLE)(UINT_PTR)(packet[0]+1),msg->wParam};
    __builtin_memcpy(&state->raw.data,packet+1,bytes);
}

UINT WINAPI GetRawInputData(HRAWINPUT handle,UINT command,void *out,UINT *size,UINT header)
{
    struct guest_user_thread *state=get_guest_user_thread(FALSE);
    if (!state || !handle || handle!=state->raw_handle) return raw_error(ERROR_INVALID_HANDLE);
    if (!size || header!=sizeof(RAWINPUTHEADER) || (command!=RID_INPUT && command!=RID_HEADER))
        return raw_error(ERROR_INVALID_PARAMETER);
    UINT n=command==RID_HEADER ? header : state->raw.header.dwSize;
    if (!out) { *size=n; return 0; }
    if (*size<n) return raw_error(ERROR_INSUFFICIENT_BUFFER);
    __builtin_memcpy(out,&state->raw,n);
    return n;
}
