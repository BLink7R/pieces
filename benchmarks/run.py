#!/usr/bin/env python3
"""Run each sample in a fresh process and keep timing separate from heap tracking."""
import argparse
import csv
import hashlib
import json
import platform
from pathlib import Path
import statistics
import subprocess
import sys
from datetime import datetime, timezone

SCENARIOS = ["formats_copy", "formats_shared_update", "formats_unique_update",
             "formats_same_update", "formats_missing_remove", "document_shared",
             "document_diverse", "document_overlap_undo_redo"]


def positive(value):
    value = int(value)
    if value < 1 or value > 1000000:
        raise argparse.ArgumentTypeError("must be in [1, 1000000]")
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin-dir", type=Path, required=True)
    parser.add_argument("--pieces", type=positive, default=2000)
    parser.add_argument("--keys", type=positive, nargs="+", default=[1, 8, 32])
    parser.add_argument("--operations", type=positive, default=50)
    parser.add_argument("--repeats", type=positive, default=5)
    parser.add_argument("--warmups", type=int, default=1)
    parser.add_argument("--scenarios", choices=SCENARIOS, nargs="+", default=SCENARIOS)
    parser.add_argument("--output", type=Path, default=Path("build/benchmarks/baseline"))
    args = parser.parse_args()
    if args.warmups < 0:
        parser.error("warmups cannot be negative")
    suffix = ".exe" if sys.platform == "win32" else ""
    speed = (args.bin_dir / ("formats_bench" + suffix)).resolve()
    memory = (args.bin_dir / ("formats_memory_bench" + suffix)).resolve()
    for binary in [speed, memory]:
        if not binary.is_file():
            parser.error(f"missing binary: {binary}")
    root = Path(__file__).resolve().parent.parent
    def git(*params):
        return subprocess.check_output(["git", "-C", str(root), *params], text=True).strip()
    sources = [root / "benchmarks/formats_bench.cpp", root / "benchmarks/CMakeLists.txt", Path(__file__).resolve()]
    source_hash = hashlib.sha256(b"".join(path.read_bytes() for path in sources)).hexdigest()
    metadata = {
        "utc": datetime.now(timezone.utc).isoformat(),
        "platform": platform.platform(), "processor": platform.processor(),
        "python": platform.python_version(), "commit": git("rev-parse", "HEAD"),
        "working_tree_status": git("status", "--short"),
        "benchmark_sources_sha256": source_hash,
        "timing_binary_sha256": hashlib.sha256(speed.read_bytes()).hexdigest(),
        "memory_binary_sha256": hashlib.sha256(memory.read_bytes()).hexdigest(),
        "pieces": args.pieces, "operations": args.operations,
        "warmups": args.warmups, "repeats": args.repeats,
        "memory_metric": "requested C++ new/new[] bytes; excludes allocator overhead, malloc-only allocations, stack and RSS",
        "timing_metric": "Release, steady_clock, workload only; uninstrumented binary; fresh process per sample",
    }
    def run(binary, scenario, keys):
        result = subprocess.run([str(binary), scenario, str(args.pieces), str(keys), str(args.operations)],
                                capture_output=True, text=True, timeout=120, check=True)
        return json.loads(result.stdout)
    # Record the CPU model where available, without requiring third-party modules.
    try:
        if sys.platform == "win32":
            cpu = subprocess.check_output(["powershell", "-NoProfile", "-Command",
                "(Get-CimInstance Win32_Processor).Name"], text=True, timeout=15).strip()
            if cpu: metadata["processor"] = cpu
        elif sys.platform.startswith("linux"):
            for line in Path("/proc/cpuinfo").read_text().splitlines():
                if line.startswith("model name"):
                    metadata["processor"] = line.split(":", 1)[1].strip()
                    break
    except (OSError, subprocess.SubprocessError):
        pass
    rows = []
    for keys in args.keys:
        for scenario in args.scenarios:
            if scenario == "document_diverse" and keys < 2:
                continue
            for _ in range(args.warmups):
                run(speed, scenario, keys)
            samples = [run(speed, scenario, keys) for _ in range(args.repeats)]
            heap = run(memory, scenario, keys)
            metadata["compiler"] = heap.get("compiler", "unknown")
            assert heap["instrumented"] and all(not x["instrumented"] for x in samples)
            assert all(x["checksum"] == heap["checksum"] for x in samples), "speed/memory workloads disagree"
            assert heap["allocations"] >= 0 and heap["allocated_bytes"] >= heap["peak_extra_bytes"] >= 0
            if scenario.startswith("formats_"):
                assert heap["retained_after_teardown_bytes"] == 0, "Formats fixture leaked requested heap bytes"
            times = [x["elapsed_ns"] for x in samples]
            median = statistics.median(times)
            row = {k: v for k, v in heap.items() if k not in ("elapsed_ns", "instrumented", "compiler")}
            row.update(median_ns=median, min_ns=min(times), max_ns=max(times),
                       ns_per_operation=median / heap["operations"], samples_ns=times)
            rows.append(row)
            print(f"{scenario:28} keys={keys:2} {median/1e6:9.3f} ms  "
                  f"alloc={heap['allocations']:8} peak+={heap['peak_extra_bytes']/1024:10.1f} KiB", flush=True)
    prefix = args.output
    prefix.parent.mkdir(parents=True, exist_ok=True)
    prefix.with_suffix(".json").write_text(json.dumps({"metadata": metadata, "results": rows}, indent=2) + "\n", encoding="utf-8")
    fields = [key for key in rows[0] if key != "samples_ns"]
    with prefix.with_suffix(".csv").open("w", encoding="utf-8", newline="") as output:
        writer = csv.DictWriter(output, fieldnames=fields, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(rows)
    lines = ["# Formats benchmark baseline", "", f"- UTC: {metadata['utc']}",
             f"- Platform: {metadata['platform']}", f"- CPU: {metadata['processor']}", f"- Compiler: {metadata['compiler']}",
             f"- Core commit: `{metadata['commit']}`",
             f"- Pieces: {args.pieces}; document edits: {args.operations}; timing samples: {args.repeats}; warmups: {args.warmups}",
             "- Release workload timing and requested heap bytes are measured in separate binaries.",
             "- Setup/validation/teardown excluded from timing. Each sample uses a fresh process.", "",
             "| Scenario | Keys | Median ms | ns/op | Allocations | Allocated KiB | Setup KiB | Peak extra KiB | Retained after teardown KiB |",
             "|---|---:|---:|---:|---:|---:|---:|---:|---:|"]
    for r in rows:
        lines.append(f"| {r['scenario']} | {r['keys']} | {r['median_ns']/1e6:.3f} | {r['ns_per_operation']:.1f} | "
                     f"{r['allocations']} | {r['allocated_bytes']/1024:.1f} | {r['setup_live_bytes']/1024:.1f} | "
                     f"{r['peak_extra_bytes']/1024:.1f} | {r['retained_after_teardown_bytes']/1024:.1f} |")
    lines += ["", "Allocation bytes exclude profiler headers, allocator overhead, stack and direct malloc allocations; these are not RSS measurements.",
              "Retained bytes include setup and workload allocations still live after fixture destruction, not just the COW array.",
              "`formats_*` ns/op counts one table operation; document ns/op counts one range edit/undo/redo. These units are not interchangeable.", ""]
    prefix.with_suffix(".md").write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {prefix}.json/.csv/.md")


if __name__ == "__main__":
    main()
