# COW and range-format benchmarks

The `formats_*` microbenchmarks exercise the legacy `Formats` table in isolation.
The `document_*` workloads use the current RangeTree-based rich-text implementation.
They are opt-in and are not registered as timing-sensitive CTest tests.

## Build and run

Using an existing Windows build (MSVC multi-config):

```powershell
cmake -S . -B build/x64-windows -DPIECES_BUILD_BENCHMARKS=ON
cmake --build build/x64-windows --config Release --target formats_bench formats_memory_bench
python benchmarks/run.py --bin-dir build/x64-windows/benchmarks/Release --output build/benchmarks/baseline
```

For a single-config native build, configure with `-DCMAKE_BUILD_TYPE=Release`
and `-DPIECES_BUILD_BENCHMARKS=ON`, and point `--bin-dir` at its `benchmarks`
directory. Existing project prerequisites (C++20, CMake, vcpkg) still apply.
The runner uses Python's standard library only. Debug binaries reject execution.

Example parameter sweep:

```powershell
python benchmarks/run.py --bin-dir build/x64-windows/benchmarks/Release --pieces 10000 --keys 1 8 32 --operations 100 --repeats 7 --output build/benchmarks/large
```

Each invocation produces JSON (metadata and every timing sample), CSV, and a
Markdown summary. Compare the same scenario, key count, piece count, and edit
count on the same machine/toolchain. Use the median and inspect min/max rather
than treating small differences as significant. No hard performance thresholds
are asserted.

## Scenarios

| Scenario | Measured work |
|---|---|
| `formats_copy` | Assign a shared attribute table to each preallocated empty table handle. |
| `formats_shared_update` | Replace one key in each handle, initially sharing one table. |
| `formats_unique_update` | Replace one key in each independently allocated table. |
| `formats_same_update` | Set the exact same operation pointer again. |
| `formats_missing_remove` | Remove a key which does not exist. |
| `document_shared` | Repeatedly format the entire fragmented document, starting with uniform styles. |
| `document_diverse` | Same edits with a distinct unrelated winning operation per piece. Requires at least two keys. |
| `document_overlap_undo_redo` | Deterministic overlapping ranges and clears, followed by undo in reverse order and redo in original order. |

`--pieces` is the table-handle count for microbenchmarks and initial one-character
piece count for document workloads. `--operations` is the number of range edits;
it does not change microbenchmark iteration counts. The overlap case performs
three times that count (edits + undo + redo). Seed and generated ranges are fixed.

## Measurement boundaries

- `formats_bench` uses the normal allocator and measures only the workload using
  `steady_clock`. Setup, validation, output and teardown are excluded.
- `formats_memory_bench` replaces global C++ new/delete (including arrays, sized
  deletes and aligned allocations), counting requested bytes. Its elapsed time
  is deliberately ignored. The tracker is single-threaded, like these workloads.
- `allocations` and `allocated_bytes` are allocation traffic during the workload.
- `setup_live_bytes` is heap still live at the start, relative to before setup.
- `peak_extra_bytes` is the maximum additional live requested bytes above that
  setup baseline. Add it to `setup_live_bytes` for the workload's live-heap peak
  relative to the pre-setup baseline.
- `end_live_delta_bytes` is the net change in live bytes during the workload.
- `retained_after_teardown_bytes` includes both setup and workload allocations
  remaining after fixture destruction. This exposes incomplete destruction in
  the existing tree implementation; do not attribute it all to `Formats`.

This measures requested C++ heap bytes, not process RSS/private bytes. Allocator
metadata, instrumentation headers/alignment padding, stack space and direct
malloc allocations are excluded. No production source instrumentation is added.
The custom allocator is a profiling tool, not a sanitizer or an allocator
correctness test.

Every warmup, timing sample, and memory sample runs in a separate process.
Consequently, unreleased document tree allocations cannot accumulate across
samples. Warmups warm executable/filesystem caches, not a persistent document.
The runner checks semantic checksums agree between both builds, and microbenchmark
fixtures must return to their initial live-byte count after destruction.
