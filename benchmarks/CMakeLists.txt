find_package(stduuid CONFIG REQUIRED)

# Keep allocation instrumentation out of the timing binary.
foreach(target formats_bench formats_memory_bench)
    add_executable(${target} formats_bench.cpp)
    target_include_directories(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src)
    target_link_libraries(${target} PRIVATE stduuid)
endforeach()
target_compile_definitions(formats_memory_bench PRIVATE PIECES_BENCH_ALLOCATIONS=1)
