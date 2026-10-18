# Pieces

Pieces is a Rust workspace built around a C++20 plain-text CRDT core. The
native implementation lives inside the `pieces-core-sys` crate and is compiled
into a static library by Cargo.

## Repository layout

```text
crates/
  pieces-core/          Safe async Rust API
  pieces-core-sys/
    build.rs              CMake integration
    src/lib.rs            Raw Rust FFI declarations
    native/
      include/pieces.h    Stable C ABI
      src/                C++ CRDT implementation
      tests/              Native C++ tests
  pieces-wasm/
    src/main.rs           Rust browser exports

examples/
  pieces-codemirror/      CodeMirror demo using Rust WASM
```

The workspace is ready for additional Rust crates without moving the native
core again.

`pieces-core` is the API intended for Rust callers. Documents are cloneable
handles backed by an asynchronous reader/writer lock: reads may overlap, while
editing and synchronization acquire exclusive access.

```rust,no_run
# async fn example() -> pieces_core::Result<()> {
let document = pieces_core::Document::new()?;
document.write().await.insert(0, "hello")?;

let reader = document.read().await;
assert_eq!(reader.text()?, "hello");
# Ok(())
# }
```

## Build and test

The native build requires the header-only `stduuid` dependency. Point Cargo at
its include directory directly:

```powershell
$env:PIECES_STDUUID_INCLUDE_DIR = "C:\path\to\include"
cargo test --workspace
```

Alternatively, set `VCPKG_ROOT`; the crate passes its CMake toolchain to the
native build, which uses the manifest at
`crates/pieces-core-sys/native/vcpkg.json`.

Native C++ tests remain available through the nested CMake project by enabling
`PIECES_BUILD_TESTS`.

## CodeMirror demo

The demo links the native C++ core into a Rust `wasm32-unknown-emscripten`
binary. Install that Rust target, initialize EMSDK, and provide the stduuid
include directory before building:

```powershell
rustup target add wasm32-unknown-emscripten
$env:EMSDK = "C:\path\to\emsdk"
$env:PIECES_STDUUID_INCLUDE_DIR = "C:\path\to\wasm\include"
cd examples/pieces-codemirror
npm run build
```
