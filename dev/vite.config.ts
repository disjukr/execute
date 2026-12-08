import { defineConfig, mergeConfig } from "vite";
import appConfig from "../vite.config.ts";
import { windowsHostPlugin } from "./windows-host.ts";

export default mergeConfig(appConfig, defineConfig({
  plugins: [windowsHostPlugin()],
  server: { host: "127.0.0.1", cors: false },
}));
