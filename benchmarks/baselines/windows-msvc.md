# Formats benchmark baseline

- UTC: 2026-09-22T07:48:55.148929+00:00
- Platform: Windows-10-10.0.22631-SP0
- CPU: AMD Ryzen 9 7950X 16-Core Processor
- Compiler: MSVC 194435217
- Core commit: `e833ab5f2ff4667a2bdf12cc9dbadc017495170b`
- Pieces: 2000; document edits: 50; timing samples: 5; warmups: 1
- Release workload timing and requested heap bytes are measured in separate binaries.
- Setup/validation/teardown excluded from timing. Each sample uses a fresh process.

| Scenario | Keys | Median ms | ns/op | Allocations | Allocated KiB | Setup KiB | Peak extra KiB | Retained after teardown KiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| formats_copy | 1 | 0.002 | 0.9 | 0 | 0.0 | 15.8 | 0.0 | 0.0 |
| formats_shared_update | 1 | 0.136 | 68.1 | 4000 | 93.8 | 15.8 | 62.5 | 0.0 |
| formats_unique_update | 1 | 0.112 | 56.2 | 4000 | 93.8 | 78.3 | 0.0 | 0.0 |
| formats_same_update | 1 | 0.137 | 68.5 | 4000 | 93.8 | 15.8 | 62.5 | 0.0 |
| formats_missing_remove | 1 | 0.175 | 87.4 | 4000 | 93.8 | 15.8 | 62.5 | 0.0 |
| document_shared | 1 | 7.148 | 142956.0 | 100330 | 4703.6 | 541.9 | 105.3 | 552.7 |
| document_overlap_undo_redo | 1 | 7.511 | 50076.0 | 91800 | 4368.4 | 541.9 | 101.6 | 558.3 |
| formats_copy | 8 | 0.002 | 1.1 | 0 | 0.0 | 16.3 | 0.0 | 0.0 |
| formats_shared_update | 8 | 0.959 | 479.4 | 4000 | 468.8 | 16.3 | 218.9 | 0.0 |
| formats_unique_update | 8 | 0.172 | 86.2 | 4000 | 468.8 | 235.1 | 0.2 | 0.0 |
| formats_same_update | 8 | 0.887 | 443.6 | 4000 | 468.8 | 16.3 | 218.9 | 0.0 |
| formats_missing_remove | 8 | 0.457 | 228.3 | 4000 | 468.8 | 16.3 | 218.9 | 0.0 |
| document_shared | 8 | 7.447 | 148950.0 | 100330 | 4713.0 | 544.3 | 105.5 | 554.7 |
| document_diverse | 8 | 26.037 | 520744.0 | 300230 | 28138.8 | 1257.3 | 105.5 | 1267.7 |
| document_overlap_undo_redo | 8 | 7.808 | 52054.0 | 91796 | 5004.4 | 544.3 | 108.9 | 567.5 |
| formats_copy | 32 | 0.002 | 0.9 | 0 | 0.0 | 18.1 | 0.0 | 0.0 |
| formats_shared_update | 32 | 1.990 | 995.2 | 4000 | 1781.2 | 18.1 | 781.8 | 0.0 |
| formats_unique_update | 32 | 0.312 | 156.1 | 4000 | 1781.2 | 799.4 | 0.9 | 0.0 |
| formats_same_update | 32 | 0.764 | 382.1 | 4000 | 1781.2 | 18.1 | 781.8 | 0.0 |
| formats_missing_remove | 32 | 2.954 | 1477.2 | 4000 | 1781.2 | 18.1 | 781.8 | 0.0 |
| document_shared | 32 | 6.812 | 136240.0 | 100330 | 4745.8 | 553.5 | 106.1 | 561.5 |
| document_diverse | 32 | 30.023 | 600468.0 | 300230 | 93763.8 | 1828.8 | 106.1 | 1836.8 |
| document_overlap_undo_redo | 32 | 7.538 | 50254.0 | 91775 | 7228.9 | 553.5 | 134.2 | 598.9 |

Allocation bytes exclude profiler headers, allocator overhead, stack and direct malloc allocations; these are not RSS measurements.
Retained bytes include setup and workload allocations still live after fixture destruction, not just the COW array.
`formats_*` ns/op counts one table operation; document ns/op counts one range edit/undo/redo. These units are not interchangeable.
