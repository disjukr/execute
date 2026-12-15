import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

// Keep the A/W COM layouts and the callback conversions in sync with Wine.
// Host raw input hooks are not installed. Device state comes from guest USER32.
export function prepareDirectInput(wine,work,wineFunction) {
  const src=file=>join(wine,"dlls/dinput",file+".c");
  const methods=(file,names)=>names.split(" ").map(name=>wineFunction(src(file),name));
  const ansi=readFileSync(src("ansi"),"utf8").replaceAll("\r","");
  const header=readFileSync(join(wine,"include/dinput.h"),"utf8").replaceAll("\r","");
  const block=(text,marker)=>{
    const start=text.indexOf(marker),end=text.indexOf("\n};",start);
    if (start<0 || end<0) throw Error("Missing DirectInput definition "+marker);
    return text.slice(start,end+3);
  };
  const enumerate=wineFunction(src("dinput"),"dinput8_EnumDevices");
  const hid=enumerate.indexOf("    if (device_class == DI8DEVCLASS_ALL || device_class == DI8DEVCLASS_GAMECTRL)");
  if (hid<0) throw Error("Wine DirectInput HID branch changed");
  writeFileSync(join(work,"wine-dinput8.inc"),[
    ...methods("mouse","mouse_enum_device"),
    ...methods("keyboard","get_keyboard_subtype keyboard_enum_device map_dik_code"),
    ...methods("device","dinput_device_GetCapabilities dinput_device_GetDeviceInfo dinput_device_SetCooperativeLevel"),
    ...methods("dinput","try_enum_device dinput8_Initialize"),
    // No host HID passthrough in the process worker.
    enumerate.slice(0,hid)+"    return DI_OK;\n}",
    block(ansi,"struct enum_devices_wtoa_params\n"),
    ...methods("ansi","dideviceinstance_wtoa enum_devices_wtoa_callback dinput8_a_EnumDevices dinput8_a_GetDeviceStatus dinput8_a_Initialize dinput8_a_QueryInterface dinput8_a_AddRef dinput8_a_Release"),
    ...methods("dinput","DirectInput8Create"),
  ].join("\n"));
  const vtables=[];
  for (const dev of [true,false]) for (const suffix of ["W","A"]) {
    const type="IDirectInput"+(dev?"Device":"")+"8"+suffix;
    const table=block(header,"DECLARE_INTERFACE_("+type+",");
    const slots=[];
    const prefix=(dev?"dinput_device":"dinput8")+(suffix==="A"?"_a":"");
    const shared=dev ? ["Acquire","Unacquire","GetDeviceState","GetCapabilities","Poll","SetDataFormat",
      "SetCooperativeLevel","SetProperty","GetProperty","GetDeviceData","SetEventNotification"] : [];
    const present=dev ? [...shared,"QueryInterface","AddRef","Release","GetDeviceInfo"] :
      ["QueryInterface","AddRef","Release","Initialize","EnumDevices","GetDeviceStatus","CreateDevice"];
    for (const [,ret,name,params] of table.matchAll(/STDMETHOD_?\((?:(\w+),\s*)?(\w+)\)\(THIS_?\s*([^)]*)\) PURE;/g)) {
      const method=prefix+"_"+name;
      slots.push(method);
      let body;
      if (!present.includes(name)) body="return DIERR_UNSUPPORTED;";
      else if (suffix==="A" && shared.includes(name)) {
        const args=params ? params.split(",").map(p=>p.trim().match(/\w+$/)[0]) : [];
        body="return dinput_device_"+name+"(device_w(iface)"+args.map(a=>","+a).join("")+");";
      }
      if (body) vtables.push("static "+(ret||"HRESULT")+" WINAPI "+method+"("+type+" *iface"+
        (params ? ","+params : "")+") { "+body+" }");
    }
    if (slots.length!==(dev?32:11)) throw Error("Unexpected DirectInput vtable "+type);
    vtables.push("static const "+type+"Vtbl "+prefix+"_vtbl={\n  "+slots.join(",\n  ")+"\n};");
  }
  writeFileSync(join(work,"dinput8-vtables.inc"),vtables.join("\n")+"\n");
}
