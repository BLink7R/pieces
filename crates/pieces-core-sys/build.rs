use std::{env, path::PathBuf};

fn main() {
    let mut config = cmake::Config::new("native");
    config
        .define("PIECES_BUILD_TESTS", "OFF")
        .define("PIECES_BUILD_WASM", "OFF")
        .define("PIECES_RUST_MSVCRT", "ON");

    if let Some(include_dir) = env::var_os("PIECES_STDUUID_INCLUDE_DIR") {
        config.define("STDUUID_INCLUDE_DIR", PathBuf::from(include_dir));
    }

    if let Some(vcpkg_root) = env::var_os("VCPKG_ROOT") {
        let toolchain = PathBuf::from(vcpkg_root)
            .join("scripts")
            .join("buildsystems")
            .join("vcpkg.cmake");
        config.define("CMAKE_TOOLCHAIN_FILE", toolchain);
    }

    let destination = config.build();

    println!(
        "cargo:rustc-link-search=native={}",
        destination.join("lib").display()
    );
    println!("cargo:rustc-link-lib=static=pieces_core");

    if env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("gnu") {
        println!("cargo:rustc-link-lib=dylib=stdc++");
    }
    if env::var("CARGO_CFG_TARGET_VENDOR").as_deref() == Ok("apple") {
        println!("cargo:rustc-link-lib=dylib=c++");
    }

    println!("cargo:rerun-if-changed=native/CMakeLists.txt");
    println!("cargo:rerun-if-changed=native/include/pieces.h");
    println!("cargo:rerun-if-changed=native/src");
    println!("cargo:rerun-if-env-changed=PIECES_STDUUID_INCLUDE_DIR");
    println!("cargo:rerun-if-env-changed=VCPKG_ROOT");
}
