import solid from "@solidjs/vite-plugin";
import { defineConfig } from "vite";
import { windowsHostPlugin } from "./dev/windows-host.ts";

const headers = {
  "Cross-Origin-Opener-Policy": "same-origin",
  "Cross-Origin-Embedder-Policy": "require-corp",
};

export default defineConfig(({ mode }) => ({
  plugins: [solid(), windowsHostPlugin()],
  publicDir: "build/web-public",
  server: { headers, ...(mode === "windows-host" ? { host: "127.0.0.1", cors: false } : {}) },
  preview: { headers },
  build: { target: "esnext" },
}));
