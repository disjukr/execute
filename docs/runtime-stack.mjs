// Run node docs/runtime-stack.mjs to update the SVG used by the root README.
import {readFileSync,writeFileSync} from "node:fs";

function runtimeStack() {
  const rows = [];
  function box(x,y,w,h,r,fill,stroke="none") {
    rows.push(`<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="${fill}" stroke="${stroke}" stroke-width="1.5"/>`);
  }
  function text(x,y,label,size=18,color="#43556c",weight=400,anchor="start",style="") {
    rows.push(`<text x="${x}" y="${y}" text-anchor="${anchor}" font-size="${size}" font-weight="${weight}" fill="${color}"${style}>${label.replaceAll("&","&amp;")}</text>`);
  }
  function icon(x,y,color,d) {
    rows.push(`<path transform="translate(${x} ${y})" fill="none" stroke="${color}" stroke-width="2.3" stroke-linejoin="round" stroke-linecap="round" d="${d}"/>`);
  }
  function arrow(d,both=false) {
    rows.push(`<path fill="none" stroke="#5a728d" stroke-width="2.5" d="${d}" ${both?'marker-start="url(#tip)" ':''}marker-end="url(#tip)"/>`);
  }
  const ink="#152c46", blue="#2c58bc", teal="#00675e", line="#c7d5e1";
  const mono=' font-family="Consolas, monospace"';
  const caption=' letter-spacing="1.6"';
  const paper="#fff";
  box(0,0,1120,956,24,"#f3f6fa");

  // Windows images and loader.
  box(28,26,1064,90,16,ink);
  icon(54,52,"#92e9d7","M4 1H23L33 11V37H4Z M22 2V12H32 M11 20H26 M11 27H22");
  text(109,80,"Windows program",28,paper,650);
  text(383,79,"EXE and guest DLLs",20,"#c7d7e8");
  for (const [x,mode] of [[666,"PE32  ·  i386"],[858,"PE32+  ·  AMD64"]]) {
    box(x,48,x===666?176:210,46,10,"#25445e","#46637c");
    text(x+(x===666?88:105),78,mode,19,paper,600,"middle");
  }
  arrow("M374 116V151");

  // The guest thread keeps one CPU frame across tiers.
  box(28,160,692,490,18,paper,line);
  icon(53,184,blue,"M1 1H29V25H1Z M1 8H29 M7 14L11 17L7 20 M15 20H22");
  text(98,206,"Guest thread",24,ink,650);
  text(692,204,"Web Worker",19,"#586d81",500,"end");
  box(50,230,648,254,14,"#e3f6f2","#8ecac0");
  icon(70,250,teal,"M4 4H26V26H4Z M10 10H20V20H10Z M10 0V4 M20 0V4 M10 26V30 M20 26V30 M0 10H4 M0 20H4 M26 10H30 M26 20H30");
  text(115,275,"Pulmu",29,teal,700);
  text(677,273,"x86 decoder and Wasm dispatcher",19,teal,500,"end");
  const tiers=["Interpreter","Baseline JIT","Optimizing JIT","AOT"];
  for (const [n,label] of tiers.entries()) {
    const x=68+n*155;
    box(x,299,147,82,10,paper,"#a8d9cf");
    text(x+73.5,328,`TIER ${n}`,15,teal,700,"middle",caption);
    text(x+73.5,359,label,18,ink,600,"middle");
    rows.push(`<path stroke="#308b81" stroke-width="2.5" d="M${x+73.5} 381v25"/>`);
  }
  box(68,405,612,57,10,teal);
  text(374,441,"One CPU frame in shared Memory64",21,paper,600,"middle");
  arrow("M374 491V516",true);
  box(50,523,648,105,13,"#f0f5ff","#b9ccef");
  text(71,561,"Windows services",23,ink,650);
  text(676,560,"process.wasm",19,blue,600,"end",mono);
  text(71,599,"Wine NTDLL, heap and virtual memory",20);

  // Asynchronous compilation and pack delivery enter through page checks.
  box(769,160,323,324,18,paper,line);
  text(792,205,"Compiled code",24,ink,650);
  icon(789,236,blue,"M9 2L1 11L9 20 M23 2L31 11L23 20 M18 0L14 22");
  text(837,254,"Compiler workers",20,ink,600);
  text(792,286,"Tier 1 and Tier 3 at runtime",18);
  rows.push('<path stroke="#d6e0eb" stroke-width="1.5" d="M792 306H1068"/>');
  icon(790,325,blue,"M1 6L15 0L29 6L15 12Z M1 6V20L15 27L29 20V6 M15 12V27 M8 3L22 9V15");
  text(837,347,"DLL packs",20,ink,600);
  text(792,379,"Tier 4 at build time",18);
  box(787,405,287,57,10,"#e9effd");
  text(930.5,440,"Check live code bytes",19,blue,600,"middle");
  arrow("M787 433H706");
  box(769,508,323,142,18,paper,line);
  text(792,548,"Wine server",23,ink,650);
  text(792,581,"process-server.wasm",19,blue,600,"start",mono);
  text(792,619,"Processes, handles and waits",18);
  arrow("M728 576H761",true);

  // Host services and graphics.
  arrow("M374 657V687",true);
  arrow("M930 657V687",true);
  box(28,694,1064,238,16,ink);
  text(53,738,"Browser",24,paper,650);
  text(1067,737,"JavaScript, storage, network and input",19,"#d7e4ef",400,"end");
  const graphics = [
    ["Direct3D 7–9", "DirectDraw and WGL"],
    ["Direct3D 10–11", "DXGI and Direct2D"],
    ["Direct3D 12", "Command lists and queues"],
    ["Vulkan", "unkernel driver and renderer"],
  ];
  for (const [i,[api,detail]] of graphics.entries()) {
    const x=52+i*257;
    box(x,757,245,81,10,"#25445e","#46637c");
    text(x+122.5,790,api,21,paper,650,"middle");
    text(x+122.5,819,detail,17,"#d7e4ef",400,"middle");
    rows.push(`<path stroke="${i===0?"#96bdfc":"#77d6c7"}" stroke-width="2.5" d="M${x+122.5} 838v21"/>`);
  }
  box(52,857,245,52,10,"#c8ddff");
  text(174.5,891,"WebGL2",21,"#163d75",700,"middle");
  box(309,857,759,52,10,"#92e9d7");
  text(688.5,891,"WebGPU",21,"#074940",700,"middle");
  return `<svg xmlns="http://www.w3.org/2000/svg" width="1120" height="956" viewBox="0 0 1120 956" role="img" aria-labelledby="title desc">
  <title id="title">Execute runtime architecture</title>
  <desc id="desc">Pulmu runs i386 and AMD64 Windows code in a browser worker. The interpreter, baseline and optimizing JITs, and precompiled DLL pages share a CPU frame. The process module supplies Windows services, and the Wine server manages shared objects and waits. DirectDraw, Direct3D 7–9 and WGL use WebGL2. Direct3D 10–12, Direct2D and Vulkan use WebGPU. The Vulkan driver and renderer come from unkernel.</desc>
  <defs>
    <marker id="tip" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="3.8" markerHeight="3.8" orient="auto-start-reverse"><path fill="#5a728d" d="M0 0L10 5L0 10Z"/></marker>
  </defs>
  <g font-family="Segoe UI, Arial, sans-serif">
    ${rows.join("\n    ")}
  </g>
</svg>
`;
}

const output = new URL("./runtime-stack.svg",import.meta.url);
const svg = runtimeStack();
if (process.argv.includes("--check")) {
  if (readFileSync(output,"utf8").replaceAll("\r\n","\n")!==svg)
    throw Error("Regenerate docs/runtime-stack.svg with node docs/runtime-stack.mjs");
} else writeFileSync(output,svg);
