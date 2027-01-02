#include <gtest/gtest.h>
#include <algorithm>
#include <array>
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

namespace
{
struct FormatProbe : RichTextCRDT<int>
{
	using Base = RichTextCRDT<int>;
	using Base::Base;
	using Base::formatTrees;
	using Base::deletions;

	size_t pieceCount() const
	{
		size_t count = 0;
		for (auto it = begin(), last = end(); it != last; ++it)
			++count;
		return count;
	}

	bool paint(StyleKey key, size_t begin, size_t end, std::optional<int> value)
	{
		return format(Formatting<int>(id(), stamp(), key,
			FormatRange(reversedAnchor(begin), reversedAnchor(end)), value));
	}

	struct Winner
	{
		bool is_left;
		uint32_t cur;
		uint32_t winner;
		TagStatus status;
		bool operator==(const Winner &other) const
		{
			return is_left == other.is_left && cur == other.cur &&
				   winner == other.winner && status == other.status;
		}
	};

	std::vector<Winner> winners(StyleKey key) const
	{
		std::vector<Winner> result;
		auto found = formatTrees().find(key);
		if (found == formatTrees().end())
			return result;
		for (auto it = found->second->begin(), last = found->second->end(); it != last; ++it)
			result.push_back({it->is_left, it->cur->stamp, it->winner ? it->winner->stamp : 0, it->status});
		return result;
	}
};
}

TEST(FormatInsertionTest, FormattingDoesNotSplitPieces)
{
	FormatProbe doc;
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(0), "abcdef")));
	const auto pieces = doc.pieceCount();
	ASSERT_TRUE(doc.paint(1, 1, 5, 7));
	ASSERT_TRUE(doc.paint(1, 2, 4, 8));
	EXPECT_EQ(doc.pieceCount(), pieces);
	EXPECT_EQ(doc.explicitStyle(1, 1), 7);
	EXPECT_EQ(doc.explicitStyle(1, 2), 8);
	ASSERT_TRUE(doc.paint(1, 2, 4, std::nullopt));
	EXPECT_EQ(doc.pieceCount(), pieces);
	EXPECT_FALSE(doc.explicitStyle(1, 2));
	EXPECT_EQ(doc.explicitStyle(1, 1), 7);
}

TEST(FormatInsertionTest, OnlyDeletionSplitsAtRangeBoundaries)
{
	FormatProbe doc;
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(0), "abcdef")));
	const auto pieces = doc.pieceCount();
	const OperationID style{doc.id(), doc.stamp()};
	ASSERT_TRUE(doc.paint(1, 1, 5, 7));
	ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), style)));
	ASSERT_TRUE(doc.redo(RedoOperation(doc.id(), doc.stamp(), style)));
	EXPECT_EQ(doc.pieceCount(), pieces);

	const OperationID deletion{doc.id(), doc.stamp()};
	ASSERT_TRUE(doc.del(Deletion(doc.id(), deletion.stamp, doc.reversedAnchor(2), doc.anchor(4))));
	EXPECT_EQ(doc.pieceCount(), pieces + 2);
	EXPECT_EQ(doc.toString(), "abef");
	EXPECT_EQ(doc.explicitStyle(1, 2), 7);
	ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), deletion)));
	EXPECT_EQ(doc.toString(), "abcdef");
	ASSERT_TRUE(doc.redo(RedoOperation(doc.id(), doc.stamp(), deletion)));
	EXPECT_EQ(doc.pieceCount(), pieces + 2);
	EXPECT_EQ(doc.toString(), "abef");
}

TEST(FormatInsertionTest, DetachedRangesExportAndRedoAfterTextEdits)
{
	FormatProbe doc;
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(0), "abcdef")));
	const OperationID style{doc.id(), doc.stamp()};
	ASSERT_TRUE(doc.paint(1, 1, 5, 7));
	const OperationID deletion{doc.id(), doc.stamp()};
	ASSERT_TRUE(doc.del(Deletion(doc.id(), deletion.stamp, doc.reversedAnchor(2), doc.anchor(4))));
	auto *format = doc.formatTrees().at(1)->begin()->cur;
	auto *del = doc.deletions.begin()->cur;
	for (auto target : {style, deletion})
		ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), target)));
	for (auto *op : {format, del})
	{
		EXPECT_EQ(op->left, nullptr);
		EXPECT_EQ(op->right, nullptr);
	}
	EXPECT_EQ(doc.deletions.size(), 0u);
	EXPECT_TRUE(doc.winners(1).empty());
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(3), "X")));
	FormatProbe peer(doc.origin());
	peer.apply(doc.diff({}));
	EXPECT_EQ(peer.toString(), "abcXdef");
	EXPECT_EQ(peer.deletions.size(), 0u);
	EXPECT_TRUE(peer.winners(1).empty());

	for (auto target : {style, deletion})
	{
		ASSERT_TRUE(doc.redo(RedoOperation(doc.id(), doc.stamp(), target)));
		ASSERT_TRUE(doc.redo(RedoOperation(doc.id(), doc.stamp(), target)));
	}
	peer.apply(doc.diff(peer.frontline()));
	for (auto *copy : {&doc, &peer})
	{
		EXPECT_EQ(copy->toString(), "abXef");
		EXPECT_EQ(copy->deletions.size(), 2u);
		EXPECT_EQ(copy->winners(1).size(), 2u);
		EXPECT_FALSE(copy->explicitStyle(1, 0));
		EXPECT_EQ(copy->explicitStyle(1, 2), 7);
		EXPECT_FALSE(copy->explicitStyle(1, 4));
	}
}

TEST(FormatInsertionTest, SyntheticDeletionReusesHistoryWithoutAccumulatingTags)
{
	FormatProbe doc;
	const OperationID insertion{doc.id(), doc.stamp()};
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), insertion.stamp, doc.insertAnchor(0), "abc")));
	for (int i = 0; i < 20; ++i)
	{
		ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), insertion)));
		ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), insertion)));
		EXPECT_EQ(doc.deletions.size(), 2u);
		EXPECT_EQ(doc.toString(), "");
		ASSERT_TRUE(doc.redo(RedoOperation(doc.id(), doc.stamp(), insertion)));
		EXPECT_EQ(doc.deletions.size(), 0u);
		EXPECT_EQ(doc.toString(), "abc");
	}
}

TEST(FormatInsertionTest, CoveredTagsStayIndexedUntilExplicitUndo)
{
	FormatProbe doc;
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(0), "abcdef")));
	const OperationID outer{doc.id(), 10};
	ASSERT_TRUE(doc.format(Formatting<int>(outer.replica, outer.stamp, 1,
		FormatRange(doc.reversedAnchor(0), doc.reversedAnchor(6)), 7)));
	const OperationID inner{generateReplicaID(), 3};
	ASSERT_TRUE(doc.format(Formatting<int>(inner.replica, inner.stamp, 1,
		FormatRange(doc.reversedAnchor(1), doc.reversedAnchor(5)), 8)));
	auto tags = doc.winners(1);
	ASSERT_EQ(tags.size(), 4u);
	EXPECT_EQ(tags[1].status, TagStatus::UnUsed);
	ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), inner)));
	EXPECT_EQ(doc.winners(1).size(), 2u);
	ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), outer)));
	EXPECT_TRUE(doc.winners(1).empty());
	EXPECT_FALSE(doc.explicitStyle(1, 2));
	ASSERT_TRUE(doc.redo(RedoOperation(doc.id(), doc.stamp(), inner)));
	EXPECT_EQ(doc.explicitStyle(1, 2), 8);
}

TEST(FormatInsertionTest, WinnerTracksCoincidentEndpointsAcrossUndo)
{
	FormatProbe doc;
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(0), "abcde")));
	ASSERT_TRUE(doc.paint(1, 0, 5, 1)); // stamp 3
	ASSERT_TRUE(doc.paint(1, 1, 4, 2)); // stamp 4
	ASSERT_TRUE(doc.paint(1, 1, 4, 3)); // stamp 5
	using W = FormatProbe::Winner;
	const auto active = TagStatus::Active;
	const std::vector<W> activeWinners{
		{true, 3, 3, active}, {true, 5, 5, active}, {true, 4, 5, active},
		{false, 4, 5, active}, {false, 5, 3, active}, {false, 3, 0, active}};
	EXPECT_EQ(doc.winners(1), activeWinners);

	ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), {doc.id(), 5})));
	EXPECT_EQ(doc.winners(1), (std::vector<W>{
		{true, 3, 3, active}, {true, 4, 4, active},
		{false, 4, 3, active}, {false, 3, 0, active}}));
	EXPECT_EQ(doc.explicitStyle(1, 0), 1);
	EXPECT_EQ(doc.explicitStyle(1, 1), 2);
	EXPECT_EQ(doc.explicitStyle(1, 3), 2);
	EXPECT_EQ(doc.explicitStyle(1, 4), 1);

	ASSERT_TRUE(doc.redo(RedoOperation(doc.id(), doc.stamp(), {doc.id(), 5})));
	EXPECT_EQ(doc.winners(1), activeWinners);
	EXPECT_EQ(doc.explicitStyle(1, 1), 3);
	EXPECT_EQ(doc.explicitStyle(1, 3), 3);
	EXPECT_EQ(doc.explicitStyle(1, 0), 1);
	EXPECT_EQ(doc.explicitStyle(1, 4), 1);
}

TEST(FormatInsertionTest, EqualStampWinnersSpanMultipleLeaves)
{
	FormatProbe doc;
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(0), "abcd")));
	const auto pieces = doc.pieceCount();
	const FormatRange range(doc.reversedAnchor(1), doc.reversedAnchor(3));
	// Each group of 16 coincident events exceeds the seven slots in a leaf.
	constexpr int count = 16;
	std::array<ReplicaID, count> authors;
	std::generate(authors.begin(), authors.end(), generateReplicaID);
	std::sort(authors.begin(), authors.end());
	for (int i = count - 1; i >= 0; --i)
	{
		auto value = i % 2 ? std::optional<int>{} : std::optional<int>{7};
		ASSERT_TRUE(doc.format(Formatting<int>(authors[i], 3, 0, range, value)));
	}

	// Only authors [0, top] are enabled. Check identities, not just equal values or clears.
	auto check = [&](int top)
	{
		SCOPED_TRACE(top);
		const auto &tree = *doc.formatTrees().at(0);
		const int enabled = top + 1;
		ASSERT_EQ(tree.size(), 2 * enabled);
		int event = 0;
		for (const auto &tag : tree)
		{
			const bool left = event < enabled;
			const int author = left ? top - event : event - enabled;
			EXPECT_EQ(tag.is_left, left);
			EXPECT_EQ(tag.cur->replica->id, authors[author]);
			// Left events run newest first; right events run oldest first.
			if (left || author < top)
			{
				ASSERT_NE(tag.winner, nullptr);
				EXPECT_EQ(tag.winner->replica->id, authors[top]);
			}
			else
				EXPECT_EQ(tag.winner, nullptr);
			++event;
		}
		EXPECT_EQ(doc.explicitStyle(0, 1), top >= 0 && top % 2 == 0 ? std::optional<int>{7} : std::nullopt);
		EXPECT_FALSE(doc.explicitStyle(0, 3));
		EXPECT_EQ(doc.pieceCount(), pieces);
	};
	check(count - 1);
	for (int i = count - 1; i >= 0; --i)
	{
		ASSERT_TRUE(doc.undo(UndoOperation(doc.id(), doc.stamp(), {authors[i], 3})));
		check(i - 1);
	}
	for (int i = 0; i < count; ++i)
	{
		ASSERT_TRUE(doc.redo(RedoOperation(doc.id(), doc.stamp(), {authors[i], 3})));
		check(i);
	}
}

TEST(FormatInsertionTest, HiddenGapInsertAndFormatConvergeAcrossCausalOrders)
{
	RichText<int> source;
	source.insert(0, "abcd");
	const auto initial = source.diff();
	Deletion hide(generateReplicaID(), 3, source.toClosedRange(1, 2));
	Formatting<int> color(generateReplicaID(), 3, 0, source.toOpenedRange(1, 2), 7);
	ASSERT_TRUE(source.apply(hide));
	// X goes after hidden b, before the event that ends its style at c.
	Insertion<char> insert(generateReplicaID(), 4, source.toAnchor(1), "X");
	UndoOperation restore(generateReplicaID(), 4, {hide.replica, hide.stamp});
	const std::array<const Operation *, 4> ops{&hide, &color, &insert, &restore};
	std::array<int, 4> order{0, 1, 2, 3};
	int schedules = 0;
	do
	{
		// Both insert and restore depend on hide, while color is independent.
		if (order[0] != 0 && !(order[0] == 1 && order[1] == 0))
			continue;
		SCOPED_TRACE(::testing::PrintToString(order));
		RichText<int> doc(source.origin());
		doc.apply(initial);
		for (int i : order)
			ASSERT_TRUE(doc.apply(*ops[i]));
		ASSERT_EQ(doc.toString(), "abXcd");
		EXPECT_FALSE(doc.explicitStyle(0, 0));
		EXPECT_EQ(doc.explicitStyle(0, 1), 7);
		EXPECT_EQ(doc.explicitStyle(0, 2), 7);
		EXPECT_FALSE(doc.explicitStyle(0, 3));
		++schedules;
	} while (std::next_permutation(order.begin(), order.end()));
	EXPECT_EQ(schedules, 8);
}

TEST(FormatInsertionTest, HiddenTextStillMapsVisibleOffsetsToHistoryStyles)
{
	RichText<int> doc;
	doc.insert(0, "abcd");
	doc.format(1, 1, 3, 9); // b and c
	doc.del(1, 2);          // hide b only
	ASSERT_EQ(doc.toString(), "acd");
	EXPECT_FALSE(doc.explicitStyle(1, 0));
	EXPECT_EQ(doc.explicitStyle(1, 1), 9); // c
	EXPECT_FALSE(doc.explicitStyle(1, 2)); // d
	doc.undo(); // restore b
	EXPECT_EQ(doc.toString(), "abcd");
	EXPECT_EQ(doc.explicitStyle(1, 1), 9);
	EXPECT_EQ(doc.explicitStyle(1, 2), 9);
}

TEST(FormatInsertionTest, MissingTreeAndEndPositionsAreSafe)
{
	FormatProbe doc;
	EXPECT_FALSE(doc.explicitStyle(1, 0));
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(0), "abc")));
	EXPECT_FALSE(doc.explicitStyle(1, 3));
	EXPECT_FALSE(doc.explicitStyle(42, 0));
	ASSERT_TRUE(doc.paint(1, 1, 3, 7));
	EXPECT_FALSE(doc.explicitStyle(1, 0));
	EXPECT_EQ(doc.explicitStyle(1, 1), 7);
	EXPECT_EQ(doc.explicitStyle(1, 2), 7);
	EXPECT_FALSE(doc.explicitStyle(1, 3));
}
