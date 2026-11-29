import { defineHostConfig } from "@pocketjs/framework/host-config";
import product from "./product.json";

export default defineHostConfig({
  host: "./pocket.host.portrait.json",
  app: {
    id: "dev.espp4a.macropad",
    title: product.name,
    version: "0.1.0",
    entry: "main.tsx",
    output: "macropad",
    framework: "solid",
    viewport: { fixed: { logical: [480, 854], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
  },
});
