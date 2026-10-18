import { readFile } from "node:fs/promises";
import createPiecesModule from "../src/generated/pieces-wasm.js";

const wasmBinary = await readFile(new URL("../src/generated/pieces_wasm.wasm", import.meta.url));
const module = await createPiecesModule({ wasmBinary });
const encoder = new TextEncoder();
const decoder = new TextDecoder();

function insert(document, text) {
  const bytes = encoder.encode(text);
  const pointer = module._pieces_wasm_alloc(bytes.length);
  module.HEAPU8.set(bytes, pointer);
  const status = module._pieces_wasm_document_insert(document, 0, pointer, bytes.length);
  module._pieces_wasm_dealloc(pointer, bytes.length);
  if (status !== 0) throw new Error(`insert failed with status ${status}`);
}

function read(document) {
  const length = module._pieces_wasm_document_size(document);
  const pointer = module._pieces_wasm_alloc(length);
  const status = module._pieces_wasm_document_read(document, pointer, length);
  if (status !== 0) throw new Error(`read failed with status ${status}`);
  const text = decoder.decode(module.HEAPU8.slice(pointer, pointer + length));
  module._pieces_wasm_dealloc(pointer, length);
  return text;
}

const left = module._pieces_wasm_document_new();
const right = module._pieces_wasm_document_new();
insert(left, "hello 世界");

const cursor = module._pieces_wasm_document_sync_from(right, left, 0);
if (cursor !== encoder.encode("hello 世界").length || read(right) !== "hello 世界") {
  throw new Error("Rust WASM document synchronization failed");
}

if (module._pieces_wasm_document_undo(left) !== 0) throw new Error("undo failed");
module._pieces_wasm_document_sync_from(right, left, encoder.encode("hello 世界").length);
if (read(right) !== "") throw new Error("undo synchronization failed");

if (module._pieces_wasm_document_redo(left) !== 0) throw new Error("redo failed");
module._pieces_wasm_document_sync_from(right, left, 0);
if (read(right) !== "hello 世界") throw new Error("redo synchronization failed");

module._pieces_wasm_document_free(left);
module._pieces_wasm_document_free(right);
console.log("Rust WASM smoke test passed");
