use std::env;

fn main() {
    if env::var("TARGET").as_deref() != Ok("wasm32-unknown-emscripten") {
        return;
    }

    for argument in [
        "-sMODULARIZE=1",
        "-sEXPORT_ES6=1",
        "-sEXPORT_NAME=createPiecesModule",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sENVIRONMENT=web",
        "-sFILESYSTEM=0",
        "-sEXPORTED_RUNTIME_METHODS=['HEAPU8']",
        "-sEXPORTED_FUNCTIONS=['_pieces_wasm_alloc','_pieces_wasm_dealloc','_pieces_wasm_document_new','_pieces_wasm_document_free','_pieces_wasm_document_size','_pieces_wasm_document_read','_pieces_wasm_document_insert','_pieces_wasm_document_delete','_pieces_wasm_document_undo','_pieces_wasm_document_redo','_pieces_wasm_document_sync_from','_main']",
    ] {
        println!("cargo:rustc-link-arg={argument}");
    }
}
