import { build } from "vite";
import solid from "@solidjs/vite-plugin";
import { rmSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, join } from "node:path";

import { runCommand } from "./build-tools.js";

export async function buildDesktop(out, withTests) {
  const compiler = join(
    dirname(createRequire(import.meta.url).resolve("typescript/package.json")),
    "bin/tsc",
  );
  // tsc leaves declarations behind when an input disappears from the graph.
  // Clean only our package output, never a caller-supplied test directory.
  const types = join(out, "types");
  if (out === join(import.meta.dirname, "dist")) rmSync(types, { recursive: true, force: true });
  runCommand(
    [
      process.execPath,
      compiler,
      "-p",
      "tsconfig.json",
      "--outDir",
      types,
    ],
    import.meta.dirname,
  );
  const shared = {
    configFile: false,
    root: import.meta.dirname,
    publicDir: false,
    logLevel: "warn",
  };
  const output = { target: "esnext", outDir: out, emptyOutDir: false };
  await build({
    ...shared, plugins: [solid()],
    build: {
      ...output,
      lib: { entry: join(import.meta.dirname, "browser/index.tsx"), formats: ["es"], fileName: () => "index.js", cssFileName: "style" },
      rolldownOptions: { external: [/^solid-js(?:\/|$)/, /^@solidjs\/web(?:\/|$)/] },
    },
  });
  await build({
    ...shared,
    build: {
      ...output, outDir: join(out,"assets"),
      lib: { entry: {
        "shell-watch-broker": join(import.meta.dirname,"browser/shell-watch-broker.ts"),
        "d3d9-broker": join(import.meta.dirname,"browser/graphics/d3d9-broker.js"),
      }, formats:["es"], fileName: (_,name) => name + ".js" },
    },
  });
  await build({
    ...shared, base: "./", plugins: [solid()],
    build: { ...output, assetsDir: "demo", rolldownOptions: {input: withTests ? ["index.html", "tests/bundled-dlls.html", "tests/windows-shell.html", "tests/file-system.html", "tests/graphics-target.html", "tests/windows-chrome.html", "tests/windows-apps.html", "tests/registry.html", "tests/delay-import.html", "tests/shell-reveal.html", "tests/shell-known-folders.html", "tests/shell-exec.html", "tests/shell-items.html", "tests/shell-recent.html"].map(path=>join(import.meta.dirname,path)) : undefined} },
  });
}
