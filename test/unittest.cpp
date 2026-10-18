#include <gtest/gtest.h>

#include "simpletext.hpp"
#include "text.hpp"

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
