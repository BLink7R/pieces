#include <gtest/gtest.h>
#include "text.hpp"

TEST(FormatInsertionTest, InteriorSharesFormatsAndClearHistory)
{
	RichText<int> doc;
	doc.insert(0, "abcdef");
	doc.format(1, 0, 6, 7);
	doc.format(2, 0, 6, 8);
	doc.clearStyle(2, 1, 5);
	doc.insert(3, "XY");
	for (size_t pos : {3u, 4u})
	{
		EXPECT_EQ(doc.explicitStyle(1, pos), 7);
		EXPECT_FALSE(doc.explicitStyle(2, pos));
	}
	doc.undo(); // insertion
	doc.undo(); // clear
	doc.redo(); // clear
	doc.redo(); // insertion
	EXPECT_EQ(doc.explicitStyle(1, 3), 7);
	EXPECT_FALSE(doc.explicitStyle(2, 3));
}

TEST(FormatInsertionTest, BoundarySemantics)
{
	for (size_t position : {1u, 2u, 3u})
	{
		SCOPED_TRACE(::testing::Message() << "position=" << position);
		RichText<int> doc;
		doc.insert(0, "abcd");
		doc.format(1, 1, 3, 7);
		doc.insert(position, "X");
		bool inherits = position == 2 || position == 3;
		EXPECT_EQ(doc.explicitStyle(1, position), inherits ? std::optional<int>(7) : std::nullopt);
	}
}

TEST(FormatInsertionTest, SharedRightBoundaryExtendsStyleButNotDeletion)
{
	RichText<int> doc;
	doc.insert(0, "abcd");
	doc.format(1, 0, 2, 7);
	doc.format(1, 2, 4, 8);
	auto gap = doc.toAnchor(2);
	Deletion del(generateReplicaID(), 10, doc.toClosedRange(0, 2));
	ASSERT_TRUE(doc.apply(del));
	// The hidden left neighbor supplies the style, but its deletion ends here.
	ASSERT_TRUE(doc.apply(Insertion<char>(generateReplicaID(), 9, gap, "X")));
	EXPECT_EQ(doc.toString(), "Xcd");
	EXPECT_EQ(doc.explicitStyle(1, 0), 7);
	EXPECT_EQ(doc.explicitStyle(1, 1), 8);

	RichText<int> replay(doc.origin());
	replay.apply(doc.diff()); // insertion before deletion
	EXPECT_EQ(replay.toString(), doc.toString());
	EXPECT_EQ(replay.explicitStyle(1, 0), 7);
}

TEST(FormatInsertionTest, InheritsLatestFormatAtSharedRightBoundary)
{
	RichText<int> doc;
	doc.insert(0, "abcdef");
	doc.format(1, 0, 6, 1);
	doc.format<OpenedRange>(1, 1, 4, 2);
	doc.format<OpenedRange>(1, 2, 4, 3);
	doc.insert(4, "X");
	EXPECT_EQ(doc.explicitStyle(1, 4), 3);
	EXPECT_EQ(doc.explicitStyle(1, 3), 3);
	doc.insert(4, "Y");
	EXPECT_EQ(doc.explicitStyle(1, 4), 3);
}

TEST(FormatInsertionTest, ConcurrentInsertAndFormatConverge)
{
	for (size_t position : {0u, 1u, 2u, 3u, 4u})
	{
		SCOPED_TRACE(::testing::Message() << "position=" << position);
		RichText<int> a;
		a.insert(0, "abcd");
		RichText<int> b(a.origin());
		b.apply(a.diff());
		a.format(1, 1, 3, 7);
		b.insert(position, "XY");
		auto da = a.diff(b.frontline());
		auto db = b.diff(a.frontline());
		a.apply(db);
		b.apply(da);
		ASSERT_EQ(a.toString(), b.toString());
		bool inherits = position == 2 || position == 3;
		EXPECT_EQ(a.explicitStyle(1, position), inherits ? std::optional<int>(7) : std::nullopt);
		for (size_t i = 0; i < a.size(); ++i)
			EXPECT_EQ(a.explicitStyle(1, i), b.explicitStyle(1, i));
		a.undo();
		b.apply(a.diff(b.frontline()));
		for (size_t i = 0; i < a.size(); ++i)
		{
			EXPECT_FALSE(a.explicitStyle(1, i));
			EXPECT_FALSE(b.explicitStyle(1, i));
		}
		a.redo();
		b.apply(a.diff(b.frontline()));
		for (size_t i = 0; i < a.size(); ++i)
			EXPECT_EQ(a.explicitStyle(1, i), b.explicitStyle(1, i));
	}
}

TEST(FormatInsertionTest, ConcurrentClearAndInsertConverge)
{
	RichText<int> a;
	a.insert(0, "abcdef");
	a.format(1, 0, 6, 9);
	RichText<int> b(a.origin());
	b.apply(a.diff());
	a.clearStyle(1, 1, 5);
	b.insert(3, "X");
	auto da = a.diff(b.frontline());
	auto db = b.diff(a.frontline());
	a.apply(db);
	b.apply(da);
	EXPECT_FALSE(a.explicitStyle(1, 3));
	EXPECT_FALSE(b.explicitStyle(1, 3));
	a.undo();
	b.apply(a.diff(b.frontline()));
	EXPECT_EQ(a.explicitStyle(1, 3), 9);
	EXPECT_EQ(b.explicitStyle(1, 3), 9);
}

TEST(FormatInsertionTest, ObjectsAndUtf16UseTheSameInheritance)
{
	RichText<int, char16_t> doc;
	doc.insert(0, u"abcdef");
	doc.format(1, 0, 6, 5);
	doc.insert(2, u"\u4e2d\u6587");
	doc.insertObject(3, "image");
	doc.insertParagraphHead(4);
	for (size_t i = 0; i < doc.size(); ++i)
		EXPECT_EQ(doc.explicitStyle(1, i), 5);
}

TEST(FormatInsertionTest, DeterministicEditsMatchRangeOracle)
{
	struct Record
	{
		size_t stamp;
		FormatRange range;
		int key;
		std::optional<int> value;
		bool active = true;
	};
	for (uint32_t seed : {1u, 42u, 123456u})
	{
		RichText<int> doc;
		doc.insert(0, "abcdefgh");
		std::vector<Record> history;
		uint32_t state = seed;
		auto random = [&]() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; };
		for (int step = 0; step < 100; ++step)
		{
			SCOPED_TRACE(::testing::Message() << "seed=" << seed << " step=" << step);
			auto choice = random() % 10;
			if (choice < 5)
			{
				auto pos = random() % (doc.size() + 1);
				doc.insert(pos, "X");
			}
			else if (choice < 9 || history.empty())
			{
				size_t begin = random() % doc.size();
				size_t end = begin + 1 + random() % (doc.size() - begin);
				FormatRange range = doc.toOpenedRange(begin, end);
				int key = random() % 3;
				std::optional<int> value = random() % 4 ? std::optional<int>(step) : std::nullopt;
				auto stamp = value ? doc.format(key, range, *value) : doc.clearStyle(key, range);
				ASSERT_NE(stamp, 0u);
				history.push_back({stamp, range, key, value});
			}
			else
			{
				auto &record = history[random() % history.size()];
				OperationID target{doc.replicaID(), static_cast<uint32_t>(record.stamp)};
				ASSERT_NE(record.active ? doc.undoSpecific(target) : doc.redoSpecific(target), 0u);
				record.active = !record.active;
			}
			// Independent oracle: highest-stamp active operation whose current
			// anchor interval covers each character, including clear operations.
			for (size_t offset = 0; offset < doc.size(); ++offset)
				for (int key = 0; key < 3; ++key)
				{
					std::optional<int> expected;
					for (const auto &record : history)
						if (record.active && record.key == key &&
							doc.toOffset(record.range.begin) <= offset && offset < doc.toOffset(record.range.end))
							expected = record.value;
					ASSERT_EQ(doc.explicitStyle(key, offset), expected) << "key=" << key << " offset=" << offset;
				}
		}
		RichText<int> fresh(doc.origin());
		fresh.apply(doc.diff());
		ASSERT_EQ(fresh.toString(), doc.toString());
		for (size_t offset = 0; offset < doc.size(); ++offset)
			for (int key = 0; key < 3; ++key)
				EXPECT_EQ(fresh.explicitStyle(key, offset), doc.explicitStyle(key, offset));
	}
}


TEST(FormatInsertionTest, CoincidentRightAnchorsStayOrderedAfterInsert)
{
	RichText<int> doc;
	doc.insert(0, "abcd");
	auto older = doc.format<OpenedRange>(1, 0, 2, 7);
	auto newer = doc.format<OpenedRange>(1, 0, 2, 9);
	doc.insert(2, "X");
	EXPECT_EQ(doc.explicitStyle(1, 1), 9);
	EXPECT_EQ(doc.explicitStyle(1, 2), 9);
	doc.undoSpecific({doc.replicaID(), static_cast<uint32_t>(newer)});
	EXPECT_EQ(doc.explicitStyle(1, 1), 7);
	EXPECT_EQ(doc.explicitStyle(1, 2), 7);
	doc.redoSpecific({doc.replicaID(), static_cast<uint32_t>(newer)});
	EXPECT_EQ(doc.explicitStyle(1, 1), 9);
	EXPECT_EQ(doc.explicitStyle(1, 2), 9);
	doc.undoSpecific({doc.replicaID(), static_cast<uint32_t>(older)});
	EXPECT_EQ(doc.explicitStyle(1, 1), 9);
	EXPECT_EQ(doc.explicitStyle(1, 2), 9);
}

TEST(FormatInsertionTest, NewerAdjacentStyleDoesNotBlockUndoOrRedo)
{
	for (bool clear : {false, true})
	{
		SCOPED_TRACE(::testing::Message() << "clear=" << clear);
		RichText<int> doc;
		doc.insert(0, "abcd");
		if (clear)
			doc.format(1, 0, 4, 5);
		const std::optional<int> original = clear ? std::optional<int>(5) : std::nullopt;
		const std::optional<int> value = clear ? std::nullopt : std::optional<int>(7);
		Formatting<int> left(generateReplicaID(), 10, 1, doc.toOpenedRange(0, 2), value);
		Formatting<int> right(generateReplicaID(), 20, 1, doc.toOpenedRange(2, 4), 8);
		// Deliver the newer operation first. It starts at, not inside, the left range.
		ASSERT_TRUE(doc.apply(right));
		ASSERT_TRUE(doc.apply(left));
		EXPECT_EQ(doc.explicitStyle(1, 1), value);
		const OperationID target{left.replica, left.stamp};
		ASSERT_TRUE(doc.apply(UndoOperation(left.replica, 30, target)));
		EXPECT_EQ(doc.explicitStyle(1, 0), original);
		EXPECT_EQ(doc.explicitStyle(1, 1), original);
		EXPECT_EQ(doc.explicitStyle(1, 2), 8);

		doc.insert(2, "X");
		EXPECT_EQ(doc.explicitStyle(1, 2), original);
		RichText<int> replay(doc.origin());
		replay.apply(doc.diff()); // Lamport order: left, then right
		for (size_t i = 0; i < doc.size(); ++i)
			EXPECT_EQ(doc.explicitStyle(1, i), replay.explicitStyle(1, i));

		ASSERT_TRUE(doc.apply(RedoOperation(left.replica, 40, target)));
		EXPECT_EQ(doc.explicitStyle(1, 2), value);
		EXPECT_EQ(doc.explicitStyle(1, 3), 8);
		ASSERT_TRUE(doc.apply(UndoOperation(left.replica, 50, target)));
		EXPECT_EQ(doc.explicitStyle(1, 2), original);
	}
}

TEST(FormatInsertionTest, ConcurrentEditingMatchesRangeOracle)
{
	struct Record { OperationID id; FormatRange range; int key; std::optional<int> value; };
	RichText<int> a;
	a.insert(0, "abcdefgh");
	RichText<int> b(a.origin());
	b.apply(a.diff());
	std::vector<Record> records;
	uint32_t state = 1321;
	auto random = [&]() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; };
	for (int round = 0; round < 40; ++round)
	{
		SCOPED_TRACE(round);
		for (auto *doc : {&a, &b})
		{
			doc->insert(random() % (doc->size() + 1), "X");
			auto begin = random() % doc->size();
			auto end = begin + 1 + random() % (doc->size() - begin);
			FormatRange range = doc->toOpenedRange(begin, end);
			int key = random() % 3;
			std::optional<int> value = random() % 4 ? std::optional<int>(round) : std::nullopt;
			auto stamp = value ? doc->format(key, range, *value) : doc->clearStyle(key, range);
			ASSERT_NE(stamp, 0u);
			records.push_back({{doc->replicaID(), static_cast<uint32_t>(stamp)}, range, key, value});
		}
		auto da = a.diff(b.frontline());
		auto db = b.diff(a.frontline());
		a.apply(db);
		b.apply(da);
		ASSERT_EQ(a.toString(), b.toString());
		std::sort(records.begin(), records.end(), [](const auto &x, const auto &y) {
			return x.id.stamp != y.id.stamp ? x.id.stamp < y.id.stamp : x.id.replica < y.id.replica;
		});
		for (size_t offset = 0; offset < a.size(); ++offset)
			for (int key = 0; key < 3; ++key)
			{
				std::optional<int> expected;
				for (const auto &record : records)
					if (record.key == key && a.toOffset(record.range.begin) <= offset && offset < a.toOffset(record.range.end))
						expected = record.value;
				ASSERT_EQ(a.explicitStyle(key, offset), expected) << "A key=" << key << " offset=" << offset;
				ASSERT_EQ(b.explicitStyle(key, offset), expected) << "B key=" << key << " offset=" << offset;
			}
	}
}

TEST(FormatInsertionTest, RejectsInvalidStyleAnchorsWithoutConsumingOperation)
{
	static_assert(!std::is_constructible_v<FormatRange, ClosedRange>);
	RichText<int> doc;
	doc.insert(0, "abcd");
	auto valid = doc.toOpenedRange(1, 3);
	auto closed = doc.toClosedRange(1, 3);
	for (const auto &range : {FormatRange(valid.begin, closed.end),
	                          FormatRange(closed.end, valid.end),
	                          FormatRange(valid.begin, Anchor{})})
	{
		EXPECT_EQ(doc.format(1, range, 9), 0u);
		EXPECT_EQ(doc.clearStyle(1, range), 0u);
		auto replica = generateReplicaID();
		Formatting<int> invalid(replica, 10, 1, range, 9);
		EXPECT_FALSE(doc.apply(invalid));
		Formatting<int> corrected(replica, 10, 1, valid, 7);
		EXPECT_TRUE(doc.apply(corrected));
		EXPECT_EQ(doc.explicitStyle(1, 2), 7);
	}
}

TEST(FormatInsertionTest, DeletionRequiresClosedBoundaries)
{
	RichText<int> doc;
	doc.insert(0, "abcd");
	auto opened = doc.toOpenedRange(1, 3);
	auto closed = doc.toClosedRange(1, 3);
	auto replica = generateReplicaID();
	Deletion invalid(replica, 10, opened.begin, opened.end);
	EXPECT_FALSE(doc.apply(invalid));
	EXPECT_EQ(doc.toString(), "abcd");
	Deletion corrected(replica, 10, closed);
	ASSERT_TRUE(doc.apply(corrected));
	EXPECT_EQ(doc.toString(), "ad");
	doc.insert(closed.begin, "L");
	doc.insert(closed.end, "R");
	EXPECT_EQ(doc.toString(), "aLRd");
	doc.undoSpecific({replica, 10});
	EXPECT_EQ(doc.toString(), "aLbcRd");
	doc.redoSpecific({replica, 10});
	EXPECT_EQ(doc.toString(), "aLRd");
}
