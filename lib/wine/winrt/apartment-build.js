import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf } from "../../build-tools.js";

export function writeApartmentSources(work,guid) {
  const spyFunction=name=>{
    const start=indexOf(guid,name);
    return guid.slice(start,indexOf(guid,"\n}",start)+2);
  };
  writeFileSync(join(work,"wine-initialize-spy.inc"),guid.slice(0,indexOf(guid,"#include"))+
    [spyFunction("static struct init_spy *get_spy_entry("),spyFunction("HRESULT WINAPI CoRegisterInitializeSpy("),
     spyFunction("HRESULT WINAPI CoRevokeInitializeSpy(")].join("\n")
      .replaceAll("struct tlsdata","struct spy_state").replaceAll("com_get_tlsdata","get_spy_state")
      .replaceAll("IID_IInitializeSpy","guest_spy_iid").replaceAll("cookie->u.","cookie->").replaceAll("cookie.u.","cookie.")
      .replace("    IInitializeSpy_Release(spy->spy);","    IInitializeSpy *revoked=spy->spy;")
      .replace("        free(spy);\n    }","        free(spy);\n    }\n    discard_empty_spies(tlsdata);\n    IInitializeSpy_Release(revoked);"));
  const impersonateStart=indexOf(guid,"HRESULT WINAPI CoImpersonateClient(void)");
  const revertStart=indexOf(guid,"HRESULT WINAPI CoRevertToSelf(void)");
  writeFileSync(join(work,"wine-com-call-security.inc"),
    guid.slice(0,indexOf(guid,"#include"))+guid.slice(impersonateStart,indexOf(guid,"\n}",revertStart)+2)+
    ["CoDisableCallCancellation","CoEnableCallCancellation"].map(name=>{
      const start=indexOf(guid,"HRESULT WINAPI "+name+"(");
      return "\n"+guid.slice(start,indexOf(guid,"\n}",start)+2);
    }).join(""));
}
