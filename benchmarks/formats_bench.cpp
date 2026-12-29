// Run one scenario per process: existing CRDT tree teardown does not free all
// nodes, so in-process repetitions would contaminate subsequent memory samples.
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef PIECES_BENCH_ALLOCATIONS
namespace allocation_meter
{
struct Counters
{
    uint64_t allocations = 0;
    uint64_t bytes = 0;
    int64_t live = 0;
    int64_t peak = 0;
};
Counters counters;
struct Header { void *base; size_t size; };

void *allocate(size_t size, size_t alignment)
{
    alignment = std::max(alignment, alignof(Header));
    const size_t extra = sizeof(Header) + alignment - 1;
    if (size > std::numeric_limits<size_t>::max() - extra)
        throw std::bad_alloc();
    void *base = std::malloc(size + extra);
    if (!base) throw std::bad_alloc();
    auto start = reinterpret_cast<uintptr_t>(base) + sizeof(Header);
    auto address = (start + alignment - 1) & ~(static_cast<uintptr_t>(alignment) - 1);
    auto *header = reinterpret_cast<Header *>(address) - 1;
    header->base = base;
    header->size = size;
    ++counters.allocations;
    counters.bytes += size;
    counters.live += static_cast<int64_t>(size);
    counters.peak = std::max(counters.peak, counters.live);
    return reinterpret_cast<void *>(address);
}
void release(void *pointer) noexcept
{
    if (!pointer) return;
    auto *header = static_cast<Header *>(pointer) - 1;
    counters.live -= static_cast<int64_t>(header->size);
    std::free(header->base);
}
}
void *operator new(size_t n) { return allocation_meter::allocate(n, alignof(std::max_align_t)); }
void *operator new[](size_t n) { return ::operator new(n); }
void operator delete(void *p) noexcept { allocation_meter::release(p); }
void operator delete[](void *p) noexcept { allocation_meter::release(p); }
void operator delete(void *p, size_t) noexcept { allocation_meter::release(p); }
void operator delete[](void *p, size_t) noexcept { allocation_meter::release(p); }
void *operator new(size_t n, std::align_val_t a) { return allocation_meter::allocate(n, static_cast<size_t>(a)); }
void *operator new[](size_t n, std::align_val_t a) { return ::operator new(n, a); }
void operator delete(void *p, std::align_val_t) noexcept { allocation_meter::release(p); }
void operator delete[](void *p, std::align_val_t) noexcept { allocation_meter::release(p); }
void operator delete(void *p, size_t, std::align_val_t) noexcept { allocation_meter::release(p); }
void operator delete[](void *p, size_t, std::align_val_t) noexcept { allocation_meter::release(p); }
#endif

#include "format.hpp"
#include "richtextcrdt.hpp"

namespace
{
using Clock = std::chrono::steady_clock;
struct Sample
{
    uint64_t allocations = 0, allocated_bytes = 0;
    int64_t live = 0;
};
Sample snapshot()
{
#ifdef PIECES_BENCH_ALLOCATIONS
    const auto &c = allocation_meter::counters;
    return {c.allocations, c.bytes, c.live};
#else
    return {};
#endif
}
void resetPeak()
{
#ifdef PIECES_BENCH_ALLOCATIONS
    allocation_meter::counters.peak = allocation_meter::counters.live;
#endif
}
int64_t peak()
{
#ifdef PIECES_BENCH_ALLOCATIONS
    return allocation_meter::counters.peak;
#else
    return 0;
#endif
}
void require(bool ok) { if (!ok) throw std::runtime_error("benchmark correctness check failed"); }

class BenchDoc : public RichTextCRDT<int>
{
public:
    void append(char c)
    {
        require(insert(Insertion<char>(id(), stamp(), insertAnchor(size()), std::string(1, c))));
    }
    uint32_t set(int key, size_t begin, size_t end, std::optional<int> value)
    {
        uint32_t next = stamp();
        require(format(Formatting<int>(id(), next, key,
            FormatRange(reversedAnchor(begin), reversedAnchor(end)), value)));
        return next;
    }
    size_t pieceCount() const
    {
        size_t count = 0;
        for (auto it = begin(); it != end(); ++it) ++count;
        return count - 1; // exclude EOF
    }
};

struct Fixture
{
    std::vector<StoredFormat<int>> ops;
    Formats seed;
    std::vector<Formats> tables;
    std::unique_ptr<BenchDoc> doc;
    std::vector<uint32_t> history;
};

bool isMicro(const std::string &scenario) { return scenario.rfind("formats_", 0) == 0; }
void setup(Fixture &f, const std::string &scenario, size_t pieces, size_t keys, size_t operations)
{
    if (isMicro(scenario))
    {
        f.ops.reserve(keys + 1);
        std::vector<std::pair<int, StoredRangeOp *>> entries;
        for (size_t k = 0; k < keys; ++k)
        {
            f.ops.emplace_back(static_cast<int>(k), static_cast<int>(k));
            entries.emplace_back(static_cast<int>(k), &f.ops.back());
        }
        f.ops.emplace_back(0, 999);
        f.seed = Formats(entries);
        f.tables.reserve(pieces);
        for (size_t i = 0; i < pieces; ++i)
        {
            if (scenario == "formats_copy") f.tables.emplace_back();
            else if (scenario == "formats_unique_update") f.tables.emplace_back(entries);
            else f.tables.push_back(f.seed);
        }
        return;
    }
    f.doc = std::make_unique<BenchDoc>();
    // Separate insertion segments keep the document fragmented under uniform styles.
    for (size_t i = 0; i < pieces; ++i) f.doc->append('x');
    for (size_t k = 0; k < keys; ++k) f.doc->set(static_cast<int>(k), 0, pieces, 1);
    if (scenario == "document_diverse")
    {
        // Same displayed value, distinct winning operations for key 1 while editing key 0.
        for (size_t i = 0; i < pieces; ++i) f.doc->set(1, i, i + 1, 1);
    }
    f.history.reserve(operations);
}

uint64_t workload(Fixture &f, const std::string &scenario, size_t pieces, size_t keys, size_t operations)
{
    if (isMicro(scenario))
    {
        for (auto &table : f.tables)
        {
            if (scenario == "formats_copy") table = f.seed;
            else if (scenario == "formats_same_update") table.set(0, &f.ops[0]);
            else if (scenario == "formats_missing_remove") table.remove(static_cast<int>(keys + 1));
            else table.set(0, &f.ops.back());
        }
        return pieces;
    }
    if (scenario != "document_overlap_undo_redo")
    {
        for (size_t i = 0; i < operations; ++i) f.doc->set(0, 0, pieces, static_cast<int>(i + 2));
        return operations;
    }
    uint32_t state = 0x12345678;
    auto random = [&state]() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; };
    for (size_t i = 0; i < operations; ++i)
    {
        size_t begin = random() % pieces;
        size_t end = begin + 1 + random() % (pieces - begin);
        auto value = i % 4 == 0 ? std::optional<int>{} : std::optional<int>{static_cast<int>(i)};
        f.history.push_back(f.doc->set(static_cast<int>(i % keys), begin, end, value));
    }
    for (auto it = f.history.rbegin(); it != f.history.rend(); ++it)
        require(f.doc->undo(UndoOperation(f.doc->id(), f.doc->stamp(), {f.doc->id(), *it})));
    for (auto id : f.history)
        require(f.doc->redo(RedoOperation(f.doc->id(), f.doc->stamp(), {f.doc->id(), id})));
    return operations * 3;
}

uint64_t validate(const Fixture &f, const std::string &scenario, size_t pieces, size_t keys, size_t operations)
{
    uint64_t checksum = 0;
    if (isMicro(scenario))
    {
        bool changed = scenario == "formats_shared_update" || scenario == "formats_unique_update";
        for (const auto &table : f.tables)
        {
            require(table.size() == keys);
            require(table[0] == (changed ? &f.ops.back() : &f.ops[0]));
            checksum += table.size() + static_cast<const StoredFormat<int> *>(table[0])->value.value();
        }
    }
    else
    {
        require(f.doc->size() == pieces);
        if (scenario != "document_overlap_undo_redo")
        {
            for (size_t offset = 0; offset < pieces; ++offset)
            {
                require(f.doc->explicitStyle(0, offset) == static_cast<int>(operations + 1));
                checksum += static_cast<uint64_t>(operations + 2);
                if (keys > 1)
                {
                    require(f.doc->explicitStyle(1, offset) == 1);
                    checksum += 2;
                }
            }
        }
        else
        {
            // Independently replay the final set/clear values after all redos.
            std::vector<std::optional<int>> expected(keys * pieces, 1);
            uint32_t state = 0x12345678;
            auto random = [&state]() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; };
            for (size_t i = 0; i < operations; ++i)
            {
                size_t begin = random() % pieces;
                size_t end = begin + 1 + random() % (pieces - begin);
                for (size_t offset = begin; offset < end; ++offset)
                    expected[(i % keys) * pieces + offset] = i % 4 == 0 ? std::optional<int>{} : std::optional<int>{static_cast<int>(i)};
            }
            for (size_t offset = 0; offset < pieces; ++offset)
                for (size_t key = 0; key < keys; ++key)
                {
                    auto value = f.doc->explicitStyle(static_cast<int>(key), offset);
                    require(value == expected[key * pieces + offset]);
                    checksum += value ? static_cast<uint64_t>(*value + 1) : 0;
                }
        }
    }
    return checksum;
}
}

int main(int argc, char **argv)
{
    try
    {
#ifndef NDEBUG
        throw std::runtime_error("Use a Release build for benchmarks");
#endif
        if (argc != 5) throw std::runtime_error("usage: formats_bench SCENARIO PIECES KEYS OPERATIONS");
        std::string scenario(argv[1]);
        const std::vector<std::string> allowed = {"formats_copy", "formats_shared_update", "formats_unique_update",
            "formats_same_update", "formats_missing_remove", "document_shared", "document_diverse", "document_overlap_undo_redo"};
        require(std::find(allowed.begin(), allowed.end(), scenario) != allowed.end());
        auto parse = [](const char *text)
        {
            std::string input(text);
            size_t consumed = 0;
            auto value = std::stoull(input, &consumed);
            if (consumed != input.size() || input.empty() || input[0] == '-' || value == 0 || value > 1000000)
                throw std::runtime_error("counts must be in [1, 1000000]");
            return static_cast<size_t>(value);
        };
        size_t pieces = parse(argv[2]), keys = parse(argv[3]), operations = parse(argv[4]);
        // document_diverse uses key 1 to keep unrelated histories different.
        if (scenario == "document_diverse" && keys < 2) throw std::runtime_error("document_diverse needs at least 2 keys");
#ifdef PIECES_BENCH_ALLOCATIONS
        // Calibrate accounting and aligned allocation before measuring fixtures.
        const auto calibration = snapshot();
        void *normal = ::operator new(123);
        void *aligned = ::operator new[](234, std::align_val_t(64));
        require(reinterpret_cast<uintptr_t>(aligned) % 64 == 0);
        require(snapshot().allocations - calibration.allocations == 2);
        require(snapshot().live - calibration.live == 357);
        ::operator delete(normal);
        ::operator delete[](aligned, std::align_val_t(64));
        require(snapshot().live == calibration.live);
#endif
        auto before_setup = snapshot();
        Sample before, after;
        int64_t peak_bytes = 0, elapsed_ns = 0;
        uint64_t count = 0, checksum = 0;
        size_t actual_pieces = pieces;
        {
            Fixture fixture;
            setup(fixture, scenario, pieces, keys, operations);
            before = snapshot();
            resetPeak();
            auto start = Clock::now();
            count = workload(fixture, scenario, pieces, keys, operations);
            auto end = Clock::now();
            after = snapshot();
            peak_bytes = peak() - before.live;
            elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
            // Validation and result serialization are outside measurement.
            checksum = validate(fixture, scenario, pieces, keys, operations);
            if (fixture.doc) actual_pieces = fixture.doc->pieceCount();
        }
        auto after_teardown = snapshot();
        std::cout << "{\"scenario\":\"" << scenario << "\",\"pieces\":" << pieces
            << ",\"actual_pieces\":" << actual_pieces << ",\"keys\":" << keys << ",\"operations\":" << count
            << ",\"elapsed_ns\":" << elapsed_ns
            << ",\"allocations\":" << after.allocations - before.allocations
            << ",\"allocated_bytes\":" << after.allocated_bytes - before.allocated_bytes
            << ",\"setup_live_bytes\":" << before.live - before_setup.live
            << ",\"peak_extra_bytes\":" << peak_bytes
            << ",\"end_live_delta_bytes\":" << after.live - before.live
            << ",\"retained_after_teardown_bytes\":" << after_teardown.live - before_setup.live
            << ",\"checksum\":" << checksum
#if defined(_MSC_FULL_VER)
            << ",\"compiler\":\"MSVC " << _MSC_FULL_VER << "\""
#elif defined(__clang__)
            << ",\"compiler\":\"Clang " << __clang_version__ << "\""
#elif defined(__GNUC__)
            << ",\"compiler\":\"GCC " << __VERSION__ << "\""
#endif
#ifdef PIECES_BENCH_ALLOCATIONS
            << ",\"instrumented\":true"
#else
            << ",\"instrumented\":false"
#endif
            << "}\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
