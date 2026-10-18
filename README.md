# Pieces

Pieces is a Rust workspace built around a C++20 plain-text CRDT core. The
native implementation lives inside the `pieces-core-sys` crate and is compiled
into a static library by Cargo.

## Repository layout

```text
crates/
  pieces-core-sys/
    build.rs              CMake integration
    src/lib.rs            Raw Rust FFI declarations
    native/
      include/pieces.h    Stable C ABI
      src/                C++ CRDT implementation
      tests/              Native C++ tests
      wasm/               Existing WebAssembly adapter
```

The workspace is ready for additional Rust crates without moving the native
core again.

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
