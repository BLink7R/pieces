#include <gtest/gtest.h>

#include "simpletext.hpp"
#include "text.hpp"

namespace
{
struct TrackedTreeValue
{
	static inline int live = 0;
	size_t width{1};

	TrackedTreeValue() { ++live; }
	TrackedTreeValue(const TrackedTreeValue &other) : width(other.width) { ++live; }
	TrackedTreeValue(TrackedTreeValue &&other) noexcept : width(other.width) { ++live; }
	~TrackedTreeValue() { --live; }

	size_t size() const { return width; }
};

struct TrackedTreeKey
{
	static inline int live = 0;
	int value{0};

	TrackedTreeKey() { ++live; }
	explicit TrackedTreeKey(int value) : value(value) { ++live; }
	TrackedTreeKey(const TrackedTreeKey &other) : value(other.value) { ++live; }
	TrackedTreeKey(TrackedTreeKey &&other) noexcept : value(other.value) { ++live; }
	~TrackedTreeKey() { --live; }

	bool operator<(const TrackedTreeKey &other) const { return value < other.value; }
};
}

TEST(PlainTextTest, InsertDeleteAndSlice)
{
	PlainText<> text;
	text.insert(0, "hello");
	text.insert(5, " world");
	EXPECT_EQ(text.slice(3, 8), "lo wo");
	text.del(5, 6);
	EXPECT_EQ(text.toString(), "helloworld");
}

TEST(PlainTextTest, UndoRedoInsertion)
{
	PlainText<> text;
	text.insert(0, "abc");
	text.undo();
	EXPECT_TRUE(text.empty());
	text.redo();
	EXPECT_EQ(text.toString(), "abc");
}

TEST(PlainTextTest, ReplicasConverge)
{
	PlainText<> a;
	a.insert(0, "hello");
	PlainText<> b(a.origin());
	b.apply(a.diff());

	a.insert(5, " A");
	b.insert(5, " B");
	a.apply(b.diff(a.frontline()));
	b.apply(a.diff(b.frontline()));
	EXPECT_EQ(a.toString(), b.toString());
}

TEST(PlainTextTest, DeleteUndoAcrossReplicas)
{
	PlainText<> a;
	a.insert(0, "abcdef");
	PlainText<> b(a.origin());
	b.apply(a.diff());
	b.del(2, 4);
	a.apply(b.diff(a.frontline()));
	EXPECT_EQ(a.toString(), "abef");
	b.undo();
	a.apply(b.diff(a.frontline()));
	EXPECT_EQ(a.toString(), "abcdef");
}

TEST(PlainTextTest, Utf16)
{
	PlainText<char16_t> text;
	text.insert(0, u"hello");
	text.insert(0, u"\U0001F600");
	EXPECT_EQ(text.size(), 7);
	text.del(0, 2);
	EXPECT_EQ(text.toString(), u"hello");
}

TEST(PlainTextTest, StableAnchor)
{
	PlainText<> text;
	text.insert(0, "abcd");
	Anchor anchor = text.toAnchor(2);
	text.insert(0, "x");
	EXPECT_EQ(text.toOffset(anchor), 3);
}

TEST(TreeLifetimeTest, DestroysLeafValuesAfterNodeSplits)
{
	TrackedTreeValue::live = 0;
	{
		Sequence<size_t, TrackedTreeValue, 4> sequence;
		for (int i = 0; i < 100; ++i)
			sequence.insertBefore(sequence.end(), TrackedTreeValue{});
		EXPECT_EQ(TrackedTreeValue::live, 100);
	}
	EXPECT_EQ(TrackedTreeValue::live, 0);

	TrackedTreeKey::live = 0;
	{
		OrderedSet<TrackedTreeKey, 4> set;
		for (int i = 0; i < 100; ++i)
			set.insert(TrackedTreeKey{i});
		EXPECT_EQ(TrackedTreeKey::live, 100);
	}
	EXPECT_EQ(TrackedTreeKey::live, 0);
}
