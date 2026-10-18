import { copyFile, mkdir, rm } from "node:fs/promises";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const here = dirname(fileURLToPath(import.meta.url));
const demo = resolve(here, "..");
const release = resolve(demo, "..", "..", "target", "wasm32-unknown-emscripten", "release");
const output = resolve(demo, "src", "generated");
const oldOutput = resolve(demo, "public");

await mkdir(output, { recursive: true });
await Promise.all([
  rm(resolve(oldOutput, "pieces-wasm.js"), { force: true }),
  rm(resolve(oldOutput, "pieces-wasm.mjs"), { force: true }),
  rm(resolve(oldOutput, "pieces-wasm.d.ts"), { force: true }),
  rm(resolve(oldOutput, "pieces-wasm.wasm"), { force: true }),
  rm(resolve(oldOutput, "pieces_wasm.wasm"), { force: true }),
]);
await copyFile(resolve(release, "pieces-wasm.js"), resolve(output, "pieces-wasm.js"));
await copyFile(resolve(release, "pieces_wasm.wasm"), resolve(output, "pieces_wasm.wasm"));
