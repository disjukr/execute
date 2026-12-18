import {join} from "node:path";
import {writeFileSync} from "node:fs";
import {readText} from "../../build-tools.js";

// Use the same pinned libpng and zlib sources as Wine's PE image decoders.
// No stdio, PNG writer, additional CRT or guest DLL search is involved.
export function buildPngReader(wine,work,runZig,arch) {
  const png=join(wine,"libs/png"),zlib=join(wine,"libs/zlib");
  const config=readText(join(png,"pnglibconf.h"));
  const omit=Array.from(config.matchAll(/^#define (PNG_(?:SIMPLIFIED_)?WRITE_\w+)/gm),m=>"#undef "+m[1]);
  writeFileSync(join(work,"pngusr.h"),readText(join(import.meta.dirname,"png-read-config.h"))+"\n"+omit.join("\n")+"\n");
  writeFileSync(join(work,"wine-png.h"),`#include "${join(png,"png.h").replaceAll("\\","/")}"\n`);
  const output=[];
  function compile(dir,files,options) {
    for (const name of files.split(" ")) {
      const object="gdip-"+arch+"-"+name+".obj";
      runZig("cc","-target",arch+"-windows-gnu","-O2","-ffunction-sections","-fdata-sections",
        "-ffreestanding","-fno-stack-protector",...options,"-c",join(dir,name+".c"),"-o",object);
      output.push(object);
    }
  }
  compile(png,"png pngerror pngget pngmem pngread pngrio pngrtran pngrutil pngset pngtrans",
    ["-DPNG_USER_CONFIG","-DPNG_ARM_NEON_OPT=0","-iquote",work,"-I",zlib]);
  compile(zlib,"adler32 crc32 inffast inflate inftrees zutil",["-DZ_SOLO"]);
  if (arch==="x86") compile(join(wine,"libs/compiler-rt/lib/builtins"),"umoddi3 udivmoddi4",[]);
  const registers=readText(join(wine,"libs/winecrt0/setjmp.c"));
  const x86=arch==="x86";
  const start=registers.indexOf("__ASM_GLOBAL_FUNC( __wine_setjmpex,",
    registers.indexOf(x86 ? "#if defined(__i386__)" : "#elif defined(__x86_64__)"));
  const end=registers.indexOf("\n#elif",start);
  if (start<0 || end<0) throw Error("Wine jump register code moved");
  const prefix=x86 ? "_" : "";
  writeFileSync(join(work,"gdip-png-jump.c"),
    `#define __ASM_GLOBAL_FUNC(name,code) __asm__(".text\\n.globl ${prefix}" #name "\\n${prefix}" #name ":\\n\\t" code "\\n");\n`+
    registers.slice(start,end));
  compile(work,"gdip-png-jump",[]);
  return output;
}
