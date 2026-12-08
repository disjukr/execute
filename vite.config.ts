import solid from "@solidjs/vite-plugin";
import { defineConfig } from "vite";

const headers = {
  "Cross-Origin-Opener-Policy": "same-origin",
  "Cross-Origin-Embedder-Policy": "require-corp",
};

export default defineConfig({
  plugins: [solid()],
  publicDir: "build/web-public",
  server: { headers },
  preview: { headers },
  build: { target: "esnext" },
});
