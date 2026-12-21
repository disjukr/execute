import solid from "@solidjs/vite-plugin";
import { windowsShellIcons } from "./dev/windows-shell-icons.ts";
import { defineConfig } from "vite";

const headers = {
  "Cross-Origin-Opener-Policy": "same-origin",
  "Cross-Origin-Embedder-Policy": "require-corp",
};

export default defineConfig({
  plugins: [solid(), {
    name: "local-windows-shell-icons",
    apply: "serve",
    configureServer(server) {
      let icons: Promise<string> | undefined;
      server.middlewares.use("/@execute/shell-icons", (req, res, next) => {
        const peer = req.socket.remoteAddress;
        if (req.method !== "GET" || req.headers["sec-fetch-site"] !== "same-origin" ||
            (peer !== "127.0.0.1" && peer !== "::1" && peer !== "::ffff:127.0.0.1")) return next();
        icons ??= windowsShellIcons().then(value => JSON.stringify(value));
        res.setHeader("Content-Type", "application/json");
        res.setHeader("Cross-Origin-Resource-Policy", "same-origin");
        icons.then(data => res.end(data), next);
      });
    },
  }],
  publicDir: "build/web-public",
  // The demo consumes the packaged runtime. Watching every object file and
  // vendored Wine source can stall the first page request on Windows.
  server: { headers, watch: { ignored: ["**/build/**", "**/vendor/**"] } },
  optimizeDeps: { entries: ["index.html", "dev/windows-host.html"] },
  preview: { headers },
  build: { target: "esnext" },
});
