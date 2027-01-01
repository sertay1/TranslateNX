import tailwindcss from "@tailwindcss/vite";
import react from "@vitejs/plugin-react";
import {defineConfig} from "vite";

// Sayfa programın içinden file:// ile açılır: yollar göreli, dış istek yok
const csp = "default-src 'none'; script-src 'self' file: app: 'unsafe-inline' 'unsafe-eval'; style-src 'self' file: app: 'unsafe-inline'; " +
  "font-src 'self' file: app: data:; img-src 'self' file: app: data:; connect-src 'none'";

export default defineConfig({
  base: "./",
  plugins: [
    react(),
    tailwindcss(),
    {
      name: "csp",
      apply: "build",
      transformIndexHtml: () => [{tag: "meta", attrs: {"http-equiv": "Content-Security-Policy", content: csp}, injectTo: "head-prepend"}],
    },
  ],
  build: {target: ["chrome122", "safari17"], chunkSizeWarningLimit: 2000, assetsInlineLimit: 0},
});
