import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf } from "../../build-tools.js";

// The x86 port exports these through netutils/wkscli. AMD64 provides them
// directly from netapi32, using the same local account and buffer layout.
export function prepareNetapi(wine,work,extract) {
  const buffers={NetApiBufferAllocate:2,NetApiBufferReallocate:3,NetApiBufferSize:2,NetApiBufferFree:1};
  const netutils=join(wine,"dlls/netutils/main.c"), netapi=join(wine,"dlls/netapi32/netapi32.c");
  writeFileSync(join(work,"wine-netutils.inc"),Object.keys(buffers).map(n=>extract(netutils,n)).join("\n"));
  writeFileSync(join(work,"wine-netapi-local.inc"),extract(netapi,"NETAPI_IsLocalComputer"));
  const wksta=extract(netapi,"NetWkstaGetInfo");
  const pack=wksta.slice(indexOf(wksta,"size = sizeof(WKSTA_INFO_102)"),indexOf(wksta,"LsaFreeMemory(DomainInfo)"));
  writeFileSync(join(work,"wine-netapi-wksta.inc"),pack.replace("DomainInfo->DomainName.Buffer","computerName"));
  return buffers;
}
