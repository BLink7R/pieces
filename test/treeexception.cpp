#include <gtest/gtest.h>
#include <cstdlib>

#include <new>
#include "gb+tree.hpp"
#include "format.hpp"
#include "storedop.hpp"

// Kept in a separate executable so fault injection cannot affect other suites.
namespace { thread_local int allocationsBeforeFailure = -1; }
void *operator new(std::size_t size)
{
    if (allocationsBeforeFailure == 0) {
        allocationsBeforeFailure = -1;
        throw std::bad_alloc();
    }
    if (allocationsBeforeFailure > 0) --allocationsBeforeFailure;
    if (auto *p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

namespace {
struct Value {
    inline static int live = 0;
    int key;
    explicit Value(int key) : key(key) { ++live; }
    Value(Value &&v) noexcept : key(v.key) { ++live; }
    Value(const Value &) = delete;
    ~Value() { --live; }
    bool operator<(const Value &v) const { return key < v.key; }
    size_t size() const { return 1; }
};

template<class Tree, class Insert>
void exercise(Insert insert)
{
    int maxFailures = 0;
    for (bool front : {false, true}) {
        Tree tree;
        for (int count = 0; count < 160; ++count) {
            const int key = front ? -count : count;
            auto saved = count ? tree.begin() : tree.end();
            const int savedKey = count ? saved->key : 0;
            bool succeeded = false;
            for (int budget = 0; budget < 32; ++budget) {
                bool failed = false;
                allocationsBeforeFailure = budget;
                try { insert(tree, key, front); }
                catch (const std::bad_alloc &) { failed = true; }
                allocationsBeforeFailure = -1;
                if (!failed) { succeeded = true; break; }
                maxFailures = std::max(maxFailures, budget + 1);
                ASSERT_EQ(tree.size(), static_cast<size_t>(count));
                ASSERT_EQ(Value::live, count);
                if (count) {
                    EXPECT_EQ(saved->key, savedKey);
                    int expected = front ? -(count - 1) : 0;
                    int seen = 0;
                    for (auto it = tree.begin(); it != tree.end(); ++it) {
                        ASSERT_EQ(it->key, expected);
                        if constexpr (requires { tree.end().position(); }) {
                            EXPECT_EQ(tree.find(static_cast<size_t>(seen))->key, expected);
                            EXPECT_EQ(tree.end().position(), static_cast<size_t>(count));
                        } else {
                            Value query(expected);
                            EXPECT_EQ(tree.find(query)->key, expected);
                        }
                        ++expected;
                        ++seen;
                    }
                    ASSERT_EQ(seen, count);
                }
            }
            ASSERT_TRUE(succeeded);
            ASSERT_EQ(tree.size(), static_cast<size_t>(count + 1));
        }
    }
    EXPECT_EQ(Value::live, 0);
    // Cell, leaf, and multiple internal-node allocations were exercised.
    EXPECT_GE(maxFailures, 5);
}
}
TEST(TreeExceptionTest, OrderedSetAllocationFailuresLeaveTreeUnchanged)
{
    exercise<OrderedSet<Value, 2>>([](auto &tree, int key, bool) {
        tree.insert(Value(key));
    });
}
TEST(TreeExceptionTest, SequenceAllocationFailuresLeaveTreeUnchanged)
{
    exercise<Sequence<size_t, Value, 2>>([](auto &tree, int key, bool front) {
        tree.insertBefore(front && tree.size() ? tree.begin() : tree.end(), Value(key));
    });
}

TEST(FormatsExceptionTest, FailedUpdatesPreserveSharedStorage)
{
    StoredDeletion a, b;
    for (bool batch : {false, true}) {
        bool succeeded = false;
        for (int budget = 0; budget < 32; ++budget) {
            Formats original({{1, &a}, {2, &a}});
            Formats copy = original;
            auto *storage = original.raw();
            bool failed = false;
            allocationsBeforeFailure = budget;
            try {
                if (batch) copy.add({{1, &b}, {2, nullptr}, {3, &b}});
                else copy.set(1, &b);
            } catch (const std::bad_alloc &) { failed = true; }
            allocationsBeforeFailure = -1;
            EXPECT_EQ(original.raw(), storage);
            EXPECT_EQ(original[1], &a);
            EXPECT_EQ(original[2], &a);
            if (failed) {
                EXPECT_EQ(copy.raw(), storage);
                EXPECT_EQ(copy.size(), 2u);
                EXPECT_EQ(copy[1], &a);
                EXPECT_EQ(copy[2], &a);
            } else {
                EXPECT_EQ(copy[1], &b);
                EXPECT_EQ(copy[2], batch ? nullptr : &a);
                succeeded = true;
                break;
            }
        }
        EXPECT_TRUE(succeeded);
    }
}

TEST(FormatsExceptionTest, NoOpAndUniqueReplacementDoNotAllocate)
{
    StoredDeletion a, b;
    Formats original({{1, &a}});
    Formats shared = original;
    auto *storage = shared.raw();
    bool failed = false;
    allocationsBeforeFailure = 0;
    try { shared.set(1, &a); shared.remove(2); }
    catch (const std::bad_alloc &) { failed = true; }
    allocationsBeforeFailure = -1;
    EXPECT_FALSE(failed);
    EXPECT_EQ(shared.raw(), storage);
    original.clear();
    allocationsBeforeFailure = 0;
    try { shared.set(1, &b); }
    catch (const std::bad_alloc &) { failed = true; }
    allocationsBeforeFailure = -1;
    EXPECT_FALSE(failed);
    EXPECT_EQ(shared.raw(), storage);
    EXPECT_EQ(shared[1], &b);
}
