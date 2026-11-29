import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

// Dev server proxies the API to the bridge (tools/bridge.py on 127.0.0.1:8080). Production: the bridge serves dist/.
export default defineConfig({
  plugins: [react()],
  server: { host: "127.0.0.1", proxy: { "/api": "http://127.0.0.1:8080" } },
  build: { outDir: "dist", sourcemap: false },
});
