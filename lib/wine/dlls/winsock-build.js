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
  const ipHelper=readText(join(wine,"dlls/iphlpapi/iphlpapi_main.c"));
  // Keep Wine's address list ownership, sorting and pointer relocation.
  // The input records come from the process network adapter rather than NSI.
  writeFileSync(join(work,"wine-adapter-addresses.inc"),
    ipHelper.slice(indexOf(ipHelper,"static void address_entry_free("),
      indexOf(ipHelper,"static BOOL sockaddr_is_loopback("))
      // Match the size pass when the PE32 caller supplies a four-byte aligned buffer.
      .replace("ptr = (char *)(((UINT_PTR)ptr + align) & ~align);",
               "ptr = (char *)dst + ((ptr - (char *)dst + align) & ~align);")+
    wineFunction(ipHelper,"GetAdaptersAddresses").replace("DECLSPEC_HOTPATCH ",""));
  const networkParams=wineFunction(ipHelper,"GetNetworkParams");
  // The guest has a registry but no native DnsQueryConfig or IP statistics
  // provider. Snapshot its TCP/IP configuration once for both size and fill.
  writeFileSync(join(work,"wine-network-params.inc"),networkParams
    .replace("DWORD needed = sizeof(*info), dns_size, err;", "DWORD needed = sizeof(*info), count, err;")
    .replace("MIB_IPSTATS ip_stats;", "struct network_settings settings;")
    .replace(/    if \(get_dns_server_list\( NULL, NULL, NULL,[^\n]*\n[^\n]*/,
      "    count = read_settings(&settings);\n    if (count > 1) needed += (count - 1) * sizeof(IP_ADDR_STRING);")
    .replace("    get_dns_server_list( NULL, &info->DnsServerList, (IP_ADDR_STRING *)(info + 1), &dns_size );",
      "    copy_servers(info, &settings, count);")
    .replace(/    if \(!GetIpStatistics\( &ip_stats \)\)\n[^\n]*/, "    info->EnableRouting = settings.routing;"));
  const sockets=readText(join(wine,"dlls/ws2_32/socket.c"));
  const protocol=readText(join(wine,"dlls/ws2_32/protocol.c"));
  // Keep Wine's protocol names, provider GUIDs and catalog IDs. Only the
  // TCP and UDP endpoints exist here. In particular our event handles
  // are not IFS socket handles and we do not implement out-of-band data.
  const catalog=indexOf(sockets,"static const WSAPROTOCOL_INFOW supported_protocols[]");
  const entries=sockets.slice(catalog,indexOf(sockets,"\n};",catalog))
    .match(/^    \{\n[\s\S]*?^    \},/gm)
    .filter(row=>/\.iAddressFamily = AF_INET6?,/.test(row) &&
                 /\.iProtocol = IPPROTO_(TCP|UDP),/.test(row))
    .map(row=>row.replace(/XP1_(IFS_HANDLES|EXPEDITED_DATA|SUPPORT_BROADCAST|SUPPORT_MULTIPOINT)\s*\|\s*/g,""));
  if (entries.length!==4) throw Error("Unexpected Wine TCP/IP protocol catalog");
  writeFileSync(join(work,"wine-protocols.inc"),[
    "static const WSAPROTOCOL_INFOW supported_protocols[] = {",...entries,"};",
    wineFunction(sockets,"protocol_matches_filter"),
  ].join("\n"));
  const socketFns=["WSAStartup","WSACleanup","WSAGetLastError","WSASetLastError",
    "__WSAFDIsSet","WSAIsBlocking","WSACancelBlockingCall","socket","WSAConnect",
    "recv","recvfrom","send","sendto","WSARecv","WSARecvFrom","WSASend","WSASendTo",
    "WSASendDisconnect","WSARecvDisconnect"];
  if (amd64) socketFns.push("WSACreateEvent","WSACloseEvent","WSAGetOverlappedResult");
  const protocolFns=["htonl","htons","ntohl","ntohs","inet_addr","getaddrinfo","freeaddrinfo"];
  if (amd64) {
    protocolFns.push("inet_pton","inet_ntop","FreeAddrInfoExW","FreeAddrInfoW");
    // Reuse Wine's IDN conversion, address materialization and list layout.
    // Guest work items own their arguments and complete through a cancellable
    // request instead of Wine's placeholder cancellation handle.
    const lookup=wineFunction(protocol,"getaddrinfoW");
    const sync=lookup.slice(0,indexOf(lookup,"    if (overlapped)"))+
      lookup.slice(indexOf(lookup,"    ret = getaddrinfo( nodenameA, servnameA, hints, &resA );"));
    writeFileSync(join(work,"wine-wide-resolver.inc"),[
      // MinGW declares the canonical name as const even on output records.
      wineFunction(protocol,"addrinfo_AtoW")
        .replace("-1, ret->ai_canonname, len","-1, (WCHAR *)ret->ai_canonname, len")
        .replace("free( ret->ai_canonname )","free( (void *)ret->ai_canonname )"),
      wineFunction(protocol,"addrinfo_list_AtoW"),
      sync.replace(/ADDRINFOEXW \*\*res, OVERLAPPED \*overlapped,\s+LPLOOKUPSERVICE_COMPLETION_ROUTINE completion_routine/,
                   "ADDRINFOEXW **res")
          .replace("*res = addrinfo_list_AtoW( resA );","if (!(*res = addrinfo_list_AtoW( resA ))) ret = EAI_MEMORY;"),
    ].join("\n"));
  }
  writeFileSync(join(work,"wine-winsock.inc"),[
    ...(amd64 ? [
      wineFunction(sockets,"socket_list_find").replaceAll("cs_socket_list","socket_cs"),
      wineFunction(sockets,"NtStatusToWSAError")
        .replace("ARRAY_SIZE(errors)","ARRAYSIZE(errors)")
        .replace("RtlNtStatusToDosErrorNoTeb(status)","ERROR_SUCCESS"),
    ] : []),
    ...socketFns.map(n=>wineFunction(sockets,n)
      .replace("ReadAcquire( (LONG *)&lpOverlapped->Internal )",
               "__atomic_load_n(&lpOverlapped->Internal,__ATOMIC_ACQUIRE)")
      .replace("lpOverlapped->hEvent ? lpOverlapped->hEvent : SOCKET2HANDLE(s)",
               "overlapped_event(s,lpOverlapped)")
      .replace("get_per_thread_data()->opentype ? 0 : WSA_FLAG_OVERLAPPED","WSA_FLAG_OVERLAPPED")
      .replace("CloseHandle(SOCKET2HANDLE(socket_list[i]));","if (socket_list[i]) close_endpoint(i);")),
    wineFunction(sockets,"add_fd_to_set"),
    ...protocolFns.map(n=>wineFunction(protocol,n)
      .replace("free( ai->ai_canonname )","free( (void *)ai->ai_canonname )")
      // The bracketed literal is a bounded span. The x86 kernel has no lstrcpynA.
      .replace("lstrcpynA( nodev6, node + 1, close_bracket - node );",
        "memcpy(nodev6,node+1,close_bracket-node-1); nodev6[close_bracket-node-1]=0;")
      .replace("RtlIpv4StringToAddressA(addr, TRUE, &terminator","RtlIpv4StringToAddressA(addr, TRUE, (char **)&terminator")
      .replace("inet_ntop( int family, void *addr","inet_ntop( int family, const void *addr"))
  ].join("\n"));
  const socketSpec=readText(join(wine,"dlls/ws2_32/ws2_32.spec"));
  const socketOrdinals=new Map(), winsock={};
  const endpoints=["WSASocketA","WSASocketW","WSAEnumProtocolsA","WSAEnumProtocolsW",
    "WSAEnumNameSpaceProvidersA","WSAEnumNameSpaceProvidersW",
    "WSALookupServiceBeginA","WSALookupServiceBeginW","WSALookupServiceNextA","WSALookupServiceNextW","WSALookupServiceEnd",
    "WSCEnumProtocols","WSCGetProviderPath","bind","getsockname","getpeername","closesocket",
    "ioctlsocket","setsockopt","getsockopt","listen","connect","shutdown","accept","select"];
  if (amd64) endpoints.push("WSAIoctl","WSAEventSelect","WSAEnumNetworkEvents",
                            "GetAddrInfoW","GetAddrInfoExW","GetAddrInfoExCancel","GetAddrInfoExOverlappedResult");
  for (const n of [...socketFns,...protocolFns,...endpoints,"gethostname","GetHostNameW","gethostbyname"]) {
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
