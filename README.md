# Pieces

Pieces is a C++20 plain-text CRDT. It supports concurrent insertion and deletion,
stable position anchors, replica synchronization, and selective undo/redo.

Text inserted by one operation is stored as a segment and split into pieces as
later edits arrive. A B+ tree indexes visible and historical positions, while
anchors continue to identify positions after concurrent edits and deletions.

## Build and test

The project uses CMake and vcpkg. Configure with one of the presets in
`CMakePresets.json`, build it, then run CTest. For example on Windows:

```powershell
cmake --preset x64-windows
cmake --build build/x64-windows
ctest --test-dir build/x64-windows -C Debug --output-on-failure
```

The WebAssembly target and CodeMirror demo expose the same plain-text API.
