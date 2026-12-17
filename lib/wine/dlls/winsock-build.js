import {wineSpec} from "../spec.js";
import {copyFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {readText,indexOf,runCommand} from "../../build-tools.js";

// Keep both ABIs on the same socket implementation and Wine export ordinals.
export function prepareWinsock(wine,work,amd64) {
  function wineFunction(src, name) {
    const m = new RegExp("^\\w[\\w \\t*]*\\b" + name + "\\s*\\(", "m").exec(src);
    return src.slice(m.index, indexOf(src, "\n}", m.index + m[0].length) + 2);
  }
  const sockets=readText(join(wine,"dlls/ws2_32/socket.c"));
  const protocol=readText(join(wine,"dlls/ws2_32/protocol.c"));
  const socketFns=["WSAStartup","WSACleanup","WSAGetLastError","WSASetLastError",
    "__WSAFDIsSet","WSAIsBlocking","WSACancelBlockingCall","socket",
    "recv","recvfrom","send","sendto","WSARecv","WSARecvFrom","WSASend","WSASendTo",
    "WSASendDisconnect","WSARecvDisconnect"];
  if (amd64) socketFns.push("WSACreateEvent","WSACloseEvent");
  const protocolFns=["htonl","htons","ntohl","ntohs","inet_addr","getaddrinfo","freeaddrinfo"];
  if (amd64) protocolFns.push("inet_pton","inet_ntop");
  writeFileSync(join(work,"wine-winsock.inc"),[
    ...socketFns.map(n=>wineFunction(sockets,n)
      .replace("get_per_thread_data()->opentype ? 0 : WSA_FLAG_OVERLAPPED","WSA_FLAG_OVERLAPPED")
      .replace("CloseHandle(SOCKET2HANDLE(socket_list[i]));","if (socket_list[i]) close_endpoint(i);")),
    wineFunction(sockets,"add_fd_to_set"),
    ...protocolFns.map(n=>wineFunction(protocol,n)
      // The bracketed literal is a bounded span. The x86 kernel has no lstrcpynA.
      .replace("lstrcpynA( nodev6, node + 1, close_bracket - node );",
        "memcpy(nodev6,node+1,close_bracket-node-1); nodev6[close_bracket-node-1]=0;")
      .replace("RtlIpv4StringToAddressA(addr, TRUE, &terminator","RtlIpv4StringToAddressA(addr, TRUE, (char **)&terminator")
      .replace("inet_ntop( int family, void *addr","inet_ntop( int family, const void *addr"))
  ].join("\n"));
  const socketSpec=readText(join(wine,"dlls/ws2_32/ws2_32.spec"));
  const socketOrdinals=new Map(), winsock={};
  const endpoints=["WSASocketA","WSASocketW","bind","getsockname","getpeername","closesocket",
    "ioctlsocket","setsockopt","getsockopt","listen","connect","shutdown","accept","select"];
  for (const n of [...socketFns,...protocolFns,...endpoints,"gethostname","gethostbyname"]) {
    const [,ord,args]=new RegExp("^(\\d+|@)\\s+stdcall\\s+"+n+"\\s*\\(([^)]*)\\)","m").exec(socketSpec);
    socketOrdinals.set(n,ord==="@" ? "" : " @"+ord);
    winsock[n]=args ? args.trim().split(/\s+/).length : 0;
  }
  return {socketOrdinals,winsock};
}

export function buildWinsock(zig, wine, work, out, wineFunction) {
  const {socketOrdinals}=prepareWinsock(wine,work,true);
  const entries=Array.from(socketOrdinals,([name,ord])=>name+ord);
  entries.push("WSAResetEvent=kernel32.ResetEvent","WSASetEvent=kernel32.SetEvent",
               "WSAWaitForMultipleEvents=kernel32.WaitForMultipleObjectsEx");
  writeFileSync(join(work,"ws2_32.def"),"LIBRARY ws2_32.dll\nEXPORTS\n"+entries.join("\n")+"\n");
  const run=(...args)=>runCommand([zig,...args],work);
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-iquote",work,"-c",join(import.meta.dirname,"ws2_32.c"),"-o","ws2_32.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
      "/out:ws2_32.dll","/def:ws2_32.def","ws2_32.obj","guest-gui.obj","kernel32.lib","msvcrt.lib","ntdll.lib");
  copyFileSync(join(work,"ws2_32.dll"),join(out,"ws2_32.dll"));

  // Winsock 1 uses its own IP option numbers. All other shared entries
  // forward to the process's Winsock 2 state, including by ordinal.
  const legacy=[];
  for (const [key,{name,target,ordinal}] of wineSpec(join(wine,"dlls"),"wsock32",false)) {
    if (key!==name || !socketOrdinals.has(name)) continue;
    if (target==="ws2_32."+name || target==="WS1_getsockopt" || target==="WS1_setsockopt")
      legacy.push(name+"="+target+(ordinal==="@" ? "" : " @"+ordinal));
  }
  writeFileSync(join(work,"wsock32.def"),"LIBRARY wsock32.dll\nEXPORTS\n"+legacy.join("\n")+"\n");
  writeFileSync(join(work,"wine-wsock32.inc"),["_remap_optname","WS1_getsockopt","WS1_setsockopt"]
    .map(n=>wineFunction(join(wine,"dlls/wsock32/socket.c"),n)).join("\n"));
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-iquote",work,"-c",join(import.meta.dirname,"wsock32.c"),"-o","wsock32.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
      "/out:wsock32.dll","/def:wsock32.def","wsock32.obj","ws2_32.lib");
  copyFileSync(join(work,"wsock32.dll"),join(out,"wsock32.dll"));
}
