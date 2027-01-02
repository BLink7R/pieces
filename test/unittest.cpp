#include <gtest/gtest.h>
#include "../wasm/richtext.hpp"
#include <variant>

#include "simpletext.hpp"
#include "text.hpp"

TEST(PlainTextTest, InsertAndToString)
{
	PlainText<> text;
	text.insert(0, "hello");
	text.insert(5, " world");
	EXPECT_EQ(text.toString(), "hello world");
}

TEST(PlainTextTest, DeleteRange)
{
	PlainText<> text;
	text.insert(0, "abcdef");
	// delete "cd"
	text.del(2, 4);
	EXPECT_EQ(text.toString(), "abef");
}

TEST(PlainTextTest, RejectsEmptyAndReversedDeletionsWithoutChangingHistory)
{
	PlainText<> doc;
	doc.insert(0, "abc");
	const auto before = doc.frontline();
	EXPECT_EQ(doc.del(1, 1), 0u);
	EXPECT_EQ(doc.del(2, 1), 0u);
	EXPECT_EQ(doc.del(3, 3), 0u);
	EXPECT_EQ(doc.toString(), "abc");
	EXPECT_TRUE(doc.diff(before).empty());
	doc.undo();
	EXPECT_TRUE(doc.empty());
}

TEST(RichTextTest, ValidatesRemoteDeletionAcrossSegmentsInHistoryOrder)
{
	RichText<int> doc;
	doc.insert(0, "ab");
	doc.insert(2, "cd");
	const auto peer = generateReplicaID();
	EXPECT_FALSE(doc.apply(Deletion(peer, 10, doc.toClosedRange(2, 2))));
	EXPECT_FALSE(doc.apply(Deletion(peer, 10, doc.toClosedRange(3, 1))));

	// A concurrent deletion of the same text is still valid after it becomes invisible.
	const auto range = doc.toClosedRange(1, 3);
	ASSERT_NE(doc.del(range), 0u);
	ASSERT_TRUE(doc.apply(Deletion(peer, 10, range)));
	doc.undo();
	EXPECT_EQ(doc.toString(), "ad");
}

TEST(DeletionInsertionTest, OperationOrderNotDeliveryOrderDeterminesVisibility)
{
	const auto low = *ReplicaID::from_string("00000000-0000-0000-0000-000000000001");
	const auto high = *ReplicaID::from_string("00000000-0000-0000-0000-000000000002");
	// Unequal stamps override UUID order; equal stamps use UUID order.
	struct Case
	{
		ReplicaID insertID, deleteID;
		uint32_t insertStamp;
		bool insertionWins;
	};
	const Case cases[] = {{high, low, 9, false}, {low, high, 11, true}, {low, high, 10, false}, {high, low, 10, true}};
	for (const auto &[insertID, deleteID, insertStamp, insertionWins] : cases)
	{
		for (size_t pos : {1u, 2u, 4u})
		{
			SCOPED_TRACE(::testing::Message() << "stamp=" << insertStamp << " insertionWins=" << insertionWins << " pos=" << pos);
			PlainText<> a;
			a.insert(0, "abcde");
			PlainText<> b(a.origin());
			b.apply(a.diff());
			Insertion<char> ins(insertID, insertStamp, a.toAnchor(pos), "XY");
			Deletion del(deleteID, 10, a.toClosedRange(1, 4));
			ASSERT_TRUE(a.apply(del));
			ASSERT_TRUE(b.apply(ins));
			auto da = a.diff(b.frontline());
			auto db = b.diff(a.frontline());
			a.apply(db);
			b.apply(da);
			PlainText<> replay(a.origin());
			replay.apply(a.diff());
			const std::string expected = pos == 2 && !insertionWins ? "ae" : "aXYe";
			for (auto *doc : {&a, &b, &replay})
			{
				EXPECT_EQ(doc->toString(), expected);
				EXPECT_EQ(doc->size(), expected.size());
				ASSERT_TRUE(doc->apply(UndoOperation(del.replica, 12, {del.replica, del.stamp})));
				EXPECT_EQ(doc->toString(), std::string("abcde").insert(pos, "XY"));
				ASSERT_TRUE(doc->apply(RedoOperation(del.replica, 13, {del.replica, del.stamp})));
				EXPECT_EQ(doc->toString(), expected);
			}
		}
	}
}

TEST(DeletionInsertionTest, VisibleNeighborStillCarriesCoveringDeletion)
{
	PlainText<> doc;
	doc.insert(0, "abc");
	auto gap = doc.toAnchor(1);
	Deletion del(generateReplicaID(), 10, doc.toClosedRange(0, 3));
	ASSERT_TRUE(doc.apply(del));
	ASSERT_TRUE(doc.apply(Insertion<char>(generateReplicaID(), 11, gap, "X")));
	ASSERT_TRUE(doc.apply(Insertion<char>(generateReplicaID(), 9, gap, "Y")));
	EXPECT_EQ(doc.toString(), "X");
	EXPECT_EQ(doc.size(), 1u);
	ASSERT_TRUE(doc.apply(UndoOperation(del.replica, 12, {del.replica, del.stamp})));
	EXPECT_EQ(doc.toString(), "aXYbc");
}

TEST(DeletionInsertionTest, ClosedRightEdgeUncoversOuterDeletion)
{
	PlainText<> doc;
	doc.insert(0, "abcd");
	auto anchor = doc.toAnchor(2);
	Deletion outer(generateReplicaID(), 20, doc.toClosedRange(0, 4));
	Deletion inner(generateReplicaID(), 30, doc.toClosedRange(1, 2));
	ASSERT_TRUE(doc.apply(outer));
	ASSERT_TRUE(doc.apply(inner));
	ASSERT_TRUE(doc.apply(Insertion<char>(generateReplicaID(), 15, anchor, "X")));
	EXPECT_TRUE(doc.empty());
	ASSERT_TRUE(doc.apply(UndoOperation(outer.replica, 31, {outer.replica, outer.stamp})));
	EXPECT_EQ(doc.toString(), "aXcd");
	ASSERT_TRUE(doc.apply(RedoOperation(outer.replica, 32, {outer.replica, outer.stamp})));
	EXPECT_EQ(doc.toString(), "");
}

TEST(DeletionInsertionTest, UndoInsertionHidesOnlyItsOwnSegment)
{
	PlainText<> a;
	a.insert(0, "abc");
	PlainText<> b(a.origin());
	b.apply(a.diff());
	b.insert(1, "X");
	a.undo();
	a.apply(b.diff(a.frontline()));
	b.apply(a.diff(b.frontline()));
	EXPECT_EQ(a.toString(), "X");
	EXPECT_EQ(b.toString(), "X");
	a.redo();
	b.apply(a.diff(b.frontline()));
	EXPECT_EQ(a.toString(), "aXbc");
	EXPECT_EQ(b.toString(), "aXbc");
}

TEST(DeletionInsertionTest, ObjectsAndParagraphHeadsRespectDeletionOrder)
{
	RichText<int, char16_t> doc;
	doc.insert(0, u"abc");
	auto first = doc.toAnchor(1);
	auto second = doc.toAnchor(2);
	Deletion del(generateReplicaID(), 10, doc.toClosedRange(0, 3));
	ASSERT_TRUE(doc.apply(del));
	ASSERT_TRUE(doc.apply(InlineObjectInsert(generateReplicaID(), 8, first, "image")));
	ASSERT_TRUE(doc.apply(ParagraphHeadInsert(generateReplicaID(), 9, second)));
	EXPECT_EQ(doc.size(), 0u);
	ASSERT_TRUE(doc.apply(UndoOperation(del.replica, 11, {del.replica, del.stamp})));
	EXPECT_EQ(doc.toString(), u"a\ufffcb\nc");
}

TEST(PlainTextTest, ConcurrentPrependKeepsLeftSubtreeTogether)
{
	PlainText<> a;
	PlainText<> b(a.origin());
	// At equal stamps the larger replica ID goes first for reversed anchors.
	auto &first = a.replicaID() < b.replicaID() ? b : a;
	auto &second = a.replicaID() < b.replicaID() ? a : b;
	second.insert(0, "AB");
	second.insert(0, "x");
	second.insert(0, "y");
	first.insert(0, "B");
	second.apply(first.diff(second.frontline()));
	first.apply(second.diff(first.frontline()));
	EXPECT_EQ(first.toString(), "ByxAB");
	EXPECT_EQ(second.toString(), "ByxAB");
}

TEST(PlainTextTest, ConcurrentUndoOfInsertionKeepsNewestVersion)
{
	PlainText<> doc;
	const OperationID target{doc.replicaID(), static_cast<uint32_t>(doc.insert(0, "abc"))};
	const auto peer = generateReplicaID();
	ASSERT_TRUE(doc.apply(UndoOperation(peer, 10, target)));
	ASSERT_TRUE(doc.apply(UndoOperation(generateReplicaID(), 12, target)));
	// The second undo must supersede a late redo even though both undos hide the same text.
	ASSERT_TRUE(doc.apply(RedoOperation(peer, 11, target)));
	EXPECT_TRUE(doc.empty());
	ASSERT_TRUE(doc.apply(RedoOperation(peer, 13, target)));
	EXPECT_EQ(doc.toString(), "abc");
}

TEST(PlainTextTest, ConcurrentRedoOfDeletionKeepsNewestVersion)
{
	PlainText<> doc;
	doc.insert(0, "abc");
	const OperationID target{doc.replicaID(), static_cast<uint32_t>(doc.del(1, 2))};
	doc.undo();
	const auto peer = generateReplicaID();
	ASSERT_TRUE(doc.apply(RedoOperation(peer, 10, target)));
	ASSERT_TRUE(doc.apply(RedoOperation(generateReplicaID(), 12, target)));
	ASSERT_TRUE(doc.apply(UndoOperation(peer, 11, target)));
	EXPECT_EQ(doc.toString(), "ac");
	ASSERT_TRUE(doc.apply(UndoOperation(peer, 13, target)));
	EXPECT_EQ(doc.toString(), "abc");
}

TEST(RichTextTest, ConcurrentRedoOfFormatRestoresPreviousStyleOnUndo)
{
	RichText<int> doc;
	doc.insert(0, "abc");
	doc.format(1, 0, 3, 7);
	const OperationID target{doc.replicaID(), static_cast<uint32_t>(doc.format(1, 1, 2, 9))};
	doc.undo();
	doc.redo();
	ASSERT_TRUE(doc.apply(RedoOperation(generateReplicaID(), 10, target)));
	EXPECT_EQ(doc.explicitStyle(1, 1), 9);
	doc.undo();
	EXPECT_EQ(doc.explicitStyle(1, 1), 7);
}

TEST(PlainTextTest, UndoRedoInsertion)
{
	PlainText<> text;
	text.insert(0, "12345");
	PlainText<> text2(text.replicaID());
	text2.apply(text.diff());

	text2.del(0, 5);
	text.apply(text2.diff(text.frontline()));
	EXPECT_EQ(text.toString(), "");

	text.insert(0, "aaa");
	text.undo();
	text2.apply(text.diff(text2.frontline()));
	EXPECT_EQ(text2.toString(), "");

	text2.insert(0, "bbb");
	text2.undo();
	EXPECT_EQ(text2.toString(), "");
	text2.redo();
	EXPECT_EQ(text2.toString(), "bbb");
}

TEST(PlainTextTest, InsertOnEOF)
{
	PlainText<> text;
	text.insert(0, "aaa");
	text.insert(0, "bbb");
	Anchor anchor = text.toAnchor(3);
	text.undo();
	text.undo();

	text.apply(Insertion<char>{generateReplicaID(), 10, anchor, "ccc"});
	EXPECT_EQ(text.toString(), "ccc");

	text.redo();
	EXPECT_EQ(text.toString(), "cccaaa");
}

TEST(PlainTextTest, InsertUndoOnEOF)
{
	PlainText<> doc;
	doc.insert(0, "12345678901234567890");
	doc.del(0, 20);
	doc.insert(0, "aaa");

	PlainText<> doc2(doc.origin());
	doc2.apply(doc.diff(doc2.frontline()));
	doc2.insert(3, "bbb");

	auto anchor = doc.toAnchor(3);
	doc.apply(doc2.diff(doc.frontline()));
	EXPECT_EQ(doc.toOffset(anchor), 3);
	EXPECT_EQ(doc.toString(), "aaabbb");

	// only undo the last operation made by self
	doc.undo();
	EXPECT_EQ(doc.toString(), "bbb");
}

TEST(RangeTreeTest, VisitsOnlyChangedRunsAndSeparatesDifferentFallbacks)
{
	struct Probe : TextCRDT<char>
	{
		using TextCRDT<char>::piece_tree;
	} doc;
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), 2, doc.insertAnchor(0), "abcdefgh")));
	auto *seg = doc.begin()->seg;
	StoredDeletion older, newer, outer, hidden;
	RangeTree<2> tree;
	using Span = std::tuple<size_t, size_t, uint32_t>;
	std::vector<Span> spans;
	auto visit = [&](RangeTag *left, RangeTag *right, StoredRangeOp *winner)
	{
		spans.emplace_back(doc.piece_tree.historyOffset(left->anchor()),
						   doc.piece_tree.historyOffset(right->anchor()), winner ? winner->stamp : 0);
	};
	auto apply = [&](StoredDeletion &op, uint32_t stamp, int begin, int end)
	{
		op.replica = seg->replica;
		op.stamp = stamp;
		op.begin = StoredAnchor(seg, begin - seg->size);
		op.end = StoredAnchor(seg, end);
		doc.piece_tree.splitAt(op.begin);
		doc.piece_tree.splitAt(op.end);
		tree.apply(&op, doc.piece_tree, begin, end);
		tree.seedOld(op.left, tree.winnerAt(begin, doc.piece_tree, true));
		tree.seedOld(op.right, tree.winnerAt(end, doc.piece_tree, false));
		tree.redoRangeOp(&op, visit);
	};
	apply(older, 3, 1, 2);
	apply(newer, 10, 4, 6);
	spans.clear();
	apply(outer, 6, 0, 8);
	EXPECT_EQ(spans, (std::vector<Span>{{0, 4, 6}, {6, 8, 6}}));
	spans.clear();
	apply(hidden, 4, 4, 6);
	EXPECT_TRUE(spans.empty());
	EXPECT_EQ(hidden.left->winner, &newer);
	EXPECT_TRUE(tree.undoRangeOp(&hidden, visit).empty());
	tree.removeTags(&hidden);
	EXPECT_TRUE(spans.empty());
	EXPECT_TRUE(tree.undoRangeOp(&outer, visit).empty());
	EXPECT_EQ(spans, (std::vector<Span>{{0, 1, 0}, {1, 2, 3}, {2, 4, 0}, {6, 8, 0}}));
}

TEST(ViewPatchTest, DeletionSkipsNewerRangeWithVisibleInsertion)
{
	PlainText<> doc;
	doc.insert(0, "abcdef");
	auto middle = doc.toClosedRange(2, 4);
	auto whole = doc.toClosedRange(0, 6);
	auto gap = doc.toAnchor(3);
	auto author = generateReplicaID();
	ASSERT_TRUE(doc.apply(Deletion(generateReplicaID(), 20, middle)));
	ASSERT_TRUE(doc.apply(Insertion<char>(generateReplicaID(), 30, gap, "X")));
	ASSERT_EQ(doc.toString(), "abXef");
	std::vector<ViewPatch> events;
	doc.onChange([&](const ViewPatch &patch) { events.push_back(patch); });
	ASSERT_TRUE(doc.apply(Deletion(author, 10, whole)));
	EXPECT_EQ(doc.toString(), "X");
	EXPECT_EQ(doc.size(), 1u);
	ASSERT_TRUE(doc.apply(UndoOperation(author, 31, {author, 10})));
	EXPECT_EQ(doc.toString(), "abXef");
	EXPECT_EQ(doc.size(), 5u);
	ASSERT_EQ(events.size(), 2u);
	EXPECT_EQ(events[0].splices, (std::vector<ViewPatch::Splice>{{0, 2, 0, 0}, {3, 2, 0, 1}}));
	EXPECT_EQ(events[1].splices, (std::vector<ViewPatch::Splice>{{0, 0, 2, 0}, {1, 0, 2, 3}}));
}

TEST(PlainTextTest, UndoRangeVisitsEachPieceOnceAtSharedClosedEnd)
{
	struct Probe : TextCRDT<char>
	{
		using TextCRDT<char>::deletions;
		using TextCRDT<char>::DeletionUpdater;
		using TextCRDT<char>::piece_tree;
	} doc;
	ASSERT_TRUE(doc.insert(Insertion<char>(doc.id(), 2, doc.insertAnchor(0), "abcd")));
	// Both inner deletions end after 'b'. Undoing the outer one restores [a][b][cd].
	Deletion ab(doc.id(), 3, doc.reversedAnchor(0), doc.anchor(2));
	Deletion b(doc.id(), 4, doc.reversedAnchor(1), doc.anchor(2));
	Deletion outer(doc.id(), 5, doc.reversedAnchor(0), doc.anchor(4));
	ASSERT_TRUE(doc.del(ab));
	ASSERT_TRUE(doc.del(b));
	ASSERT_TRUE(doc.del(outer));

	auto *target = doc.begin()->tombStone;
	ASSERT_NE(target, nullptr);
	ASSERT_EQ(target->stamp, outer.stamp);
	using Visit = std::pair<uint32_t, uint32_t>; // segment offset, restored deletion stamp
	std::vector<Visit> visits;
	Probe::DeletionUpdater updater(doc.piece_tree, nullptr);
	doc.deletions.undoRangeOp(target, [&](RangeTag *left, RangeTag *right, StoredRangeOp *newest)
	{
		auto start = doc.piece_tree.find(left->anchor());
		if (!left->anchor().isReversed())
			++start;
		updater(left, right, newest);
		for (; start != updater.piece; ++start)
			visits.emplace_back(start->seg_offset, start->tombStone ? start->tombStone->stamp : 0);
	});
	const std::vector<Visit> expected{{0, ab.stamp}, {1, b.stamp}, {2, 0}};
	EXPECT_EQ(visits, expected);
}

TEST(PlainTextTest, OldTag)
{
	PieceCRDTValidator doc;
	uint32_t op_stamp = 2;

	std::string initial("Hello, this is a test string for old tag testing.");
	Anchor init_anchor = doc.insertAnchor(0);
	Insertion ins(doc.id(), op_stamp++, init_anchor, initial);
	doc.insert(ins);

	auto id1 = op_stamp;
	{
		ClosedRange range = doc.historyRange(0, 20);
		Deletion del1(doc.id(), op_stamp++, range.begin, range.end);
		doc.del(del1);
	}

	auto id2 = op_stamp;
	{
		ClosedRange range = doc.historyRange(5, 15);
		Deletion del1(doc.id(), op_stamp++, range.begin, range.end);
		doc.del(del1);
	}

	UndoOperation uop(doc.id(), op_stamp++, OperationID{doc.id(), id2});
	doc.undo(uop);
	EXPECT_EQ(doc.toString(), "t string for old tag testing.");
	EXPECT_TRUE(doc.validate());
	UndoOperation uop2(doc.id(), op_stamp++, OperationID{doc.id(), id1});
	doc.undo(uop2);
	EXPECT_EQ(doc.toString(), "Hello, this is a test string for old tag testing.");
	EXPECT_TRUE(doc.validate());
	RedoOperation rop(doc.id(), op_stamp++, OperationID{doc.id(), id2});
	doc.redo(rop);
	EXPECT_EQ(doc.toString(), "Helloa test string for old tag testing.");
	EXPECT_TRUE(doc.validate());
}

TEST(RichTextTest, Undo)
{
	RichText<int> doc;
	std::string text = "12345678901234567890";
	doc.insert(0, text);

	doc.apply(Formatting<int>(doc.replicaID(), 8, 42, doc.toOpenedRange(6, 8), 2));
	doc.apply(Formatting<int>(doc.replicaID(), 9, 42, doc.toOpenedRange(12, 14), 3));
	doc.apply(Formatting<int>(doc.replicaID(), 10, 42, doc.toOpenedRange(5, 15), 4));

	// covered op
	doc.apply(Formatting<int>(generateReplicaID(), 7, 42, doc.toOpenedRange(7, 13), 1));

	doc.undoSpecific(OperationID(doc.replicaID(), 10));

	EXPECT_EQ(doc.explicitStyle(42, 5).value_or(-1), -1);
	EXPECT_EQ(doc.explicitStyle(42, 6).value_or(-1), 2);
	EXPECT_EQ(doc.explicitStyle(42, 7).value_or(-1), 2);
	EXPECT_EQ(doc.explicitStyle(42, 8).value_or(-1), 1);
	EXPECT_EQ(doc.explicitStyle(42, 9).value_or(-1), 1);
	EXPECT_EQ(doc.explicitStyle(42, 10).value_or(-1), 1);
	EXPECT_EQ(doc.explicitStyle(42, 11).value_or(-1), 1);
	EXPECT_EQ(doc.explicitStyle(42, 12).value_or(-1), 3);
	EXPECT_EQ(doc.explicitStyle(42, 13).value_or(-1), 3);
	EXPECT_EQ(doc.explicitStyle(42, 14).value_or(-1), -1);
}

TEST(RichTextTest, CoveredOp)
{
	RichText<int> doc;
	std::string text = "12345678901234567890";
	doc.insert(0, text);

	doc.apply(Formatting<int>(doc.replicaID(), 10, 42, doc.toOpenedRange(5, 15), 3));

	// covered op
	doc.apply(Formatting<int>(generateReplicaID(), 5, 42, doc.toOpenedRange(7, 13), 1));

	doc.undoSpecific(OperationID(doc.replicaID(), 10));

	EXPECT_EQ(doc.explicitStyle(42, 5).value_or(-1), -1);
	EXPECT_EQ(doc.explicitStyle(42, 6).value_or(-1), -1);
	EXPECT_EQ(doc.explicitStyle(42, 7).value_or(-1), 1);
	EXPECT_EQ(doc.explicitStyle(42, 12).value_or(-1), 1);
	EXPECT_EQ(doc.explicitStyle(42, 13).value_or(-1), -1);
	EXPECT_EQ(doc.explicitStyle(42, 14).value_or(-1), -1);
}

TEST(RichTextTest, InlineObject)
{
	const std::string obj_marker = "\xFF";
	RichText<int> text;
	text.insert(0, "hello");
	text.insertObject(5, "obj1");
	text.insert(6, " world");
	EXPECT_EQ(text.toString(), "hello" + obj_marker + " world");

	// undo removes the object insertion, redo restores it
	OperationID object_op(text.replicaID(), 3);
	text.undoSpecific(object_op);
	EXPECT_EQ(text.toString(), "hello world");
	text.redoSpecific(object_op);
	EXPECT_EQ(text.toString(), "hello" + obj_marker + " world");

	// delete the object
	text.del(5, 6);
	EXPECT_EQ(text.toString(), "hello world");
}

TEST(RichTextTest, InlineObjectSync)
{
	const std::string obj_marker = "\xFF";
	RichText<int> a;
	a.insert(0, "hello");
	a.insertObject(5, "img1");

	RichText<int> b(a.origin());
	b.apply(a.diff(b.frontline()));
	EXPECT_EQ(b.toString(), "hello" + obj_marker);

	// concurrent edit after the object converges
	b.insert(6, "X");
	a.apply(b.diff(a.frontline()));
	EXPECT_EQ(a.toString(), "hello" + obj_marker + "X");
	EXPECT_EQ(b.toString(), "hello" + obj_marker + "X");

	// undo of the object insertion converges across replicas
	OperationID object_op(a.replicaID(), 3);
	b.undoSpecific(object_op);
	EXPECT_EQ(b.toString(), "helloX");
	a.apply(b.diff(a.frontline()));
	EXPECT_EQ(a.toString(), "helloX");
}

TEST(PlainTextTest, Utf16)
{
	PlainText<char16_t> text;
	text.insert(0, u"hello");
	text.insert(5, u" world");
	EXPECT_EQ(text.toString(), u"hello world");
	EXPECT_EQ(text.size(), 11);

	// emoji is one code point but two char16 code units
	text.insert(0, u"\U0001F600");
	EXPECT_EQ(text.size(), 13);
	EXPECT_EQ(text.toString(), std::u16string(u"\U0001F600") + u"hello world");

	// delete the surrogate pair
	text.del(0, 2);
	EXPECT_EQ(text.toString(), u"hello world");
}

TEST(PlainTextTest, Utf16Sync)
{
	PlainText<char16_t> a;
	a.insert(0, u"hello");

	PlainText<char16_t> b(a.origin());
	b.apply(a.diff(b.frontline()));
	EXPECT_EQ(b.toString(), u"hello");

	b.insert(5, u"\U0001F600");
	a.apply(b.diff(a.frontline()));
	EXPECT_EQ(a.toString(), std::u16string(u"hello") + u"\U0001F600");
	EXPECT_EQ(b.toString(), std::u16string(u"hello") + u"\U0001F600");
}

TEST(RichTextTest, ParagraphHead)
{
	const std::string nl = "\n";
	RichText<int> doc;
	doc.insert(0, "first paragraph");
	// insert a paragraph head at the start of the document
	doc.insertParagraphHead(0);
	EXPECT_EQ(doc.toString(), nl + "first paragraph");

	// plain text only supports plain text insertion
	PlainText<> plain;
	plain.insert(0, "hello");
	EXPECT_EQ(plain.toString(), "hello");
}

TEST(RichTextTest, ParagraphHeadSync)
{
	const std::string nl = "\n";
	RichText<int> a;
	a.insert(0, "para text");
	a.insertParagraphHead(0);

	RichText<int> b(a.origin());
	b.apply(a.diff(b.frontline()));
	EXPECT_EQ(b.toString(), nl + "para text");

	// undo the paragraph head insertion converges across replicas
	OperationID head_op(a.replicaID(), 3);
	b.undoSpecific(head_op);
	EXPECT_EQ(b.toString(), "para text");
	a.apply(b.diff(a.frontline()));
	EXPECT_EQ(a.toString(), "para text");
}


TEST(RichTextValueTest, SparseIntegerKeysAndOwnedVariantValues)
{
	WasmRichText doc;
	doc.insert(0, u"abcdef");
	EXPECT_FALSE(doc.explicitStyle(7, 0));
	ASSERT_NE(doc.format(-7, 0, 4, WasmStyleValue(true)), 0u);
	ASSERT_NE(doc.format(1000000, 1, 5, WasmStyleValue(std::string("serif"))), 0u);
	ASSERT_NE(doc.format(0, 2, 6, WasmStyleValue(12.5)), 0u);
	EXPECT_EQ(std::get<bool>(*doc.explicitStyle(-7, 2)), true);
	EXPECT_EQ(std::get<std::string>(*doc.explicitStyle(1000000, 2)), "serif");
	EXPECT_EQ(std::get<double>(*doc.explicitStyle(0, 2)), 12.5);
	auto snapshot = doc.explicitStyle(1000000, 2);
	std::get<std::string>(*snapshot) = "changed";
	EXPECT_EQ(std::get<std::string>(*doc.explicitStyle(1000000, 2)), "serif");
	EXPECT_FALSE(doc.explicitStyle(-7, 5));
	EXPECT_FALSE(doc.explicitStyle(0, 6));
	EXPECT_EQ(doc.format(0, 4, 3, WasmStyleValue(false)), 0u);
	EXPECT_EQ(doc.clearStyle(0, 0, 7), 0u);
}

TEST(RichTextValueTest, ClearIsUndoableAndDistinctFromNullValue)
{
	using Value = std::variant<std::monostate, std::string>;
	RichText<Value> doc;
	doc.insert(0, "abcdef");
	doc.format(9, 0, 6, Value(std::string("red")));
	doc.format(9, 1, 5, Value(std::string("blue")));
	doc.clearStyle(9, 2, 4);
	EXPECT_FALSE(doc.explicitStyle(9, 2));
	EXPECT_EQ(std::get<std::string>(*doc.explicitStyle(9, 1)), "blue");
	doc.undo();
	EXPECT_EQ(std::get<std::string>(*doc.explicitStyle(9, 2)), "blue");
	doc.redo();
	EXPECT_FALSE(doc.explicitStyle(9, 2));
	doc.undo();
	doc.undo();
	EXPECT_EQ(std::get<std::string>(*doc.explicitStyle(9, 2)), "red");
	doc.format(9, 2, 4, Value(std::monostate{}));
	EXPECT_FALSE(doc.canRedo());
	ASSERT_TRUE(doc.explicitStyle(9, 2));
	EXPECT_TRUE(std::holds_alternative<std::monostate>(*doc.explicitStyle(9, 2)));
}

TEST(RichTextValueTest, FormatClearAndUndoRoundTrip)
{
	WasmRichText a;
	a.insert(0, u"abcdef");
	WasmRichText b(a.origin());
	b.apply(a.diff());
	a.format(2, 0, 6, WasmStyleValue(std::string("red")));
	b.apply(a.diff(b.frontline()));
	ASSERT_TRUE(b.explicitStyle(2, 2));
	EXPECT_EQ(std::get<std::string>(*b.explicitStyle(2, 2)), "red");
	b.format(2, 1, 5, WasmStyleValue(std::string("blue")));
	a.apply(b.diff(a.frontline()));
	a.clearStyle(2, 2, 4);
	b.apply(a.diff(b.frontline()));
	EXPECT_FALSE(b.explicitStyle(2, 2));
	a.undo();
	b.apply(a.diff(b.frontline()));
	EXPECT_EQ(std::get<std::string>(*b.explicitStyle(2, 2)), "blue");
	a.redo();
	b.apply(a.diff(b.frontline()));
	EXPECT_FALSE(b.explicitStyle(2, 2));
	WasmRichText fresh(a.origin());
	fresh.apply(a.diff());
	EXPECT_EQ(fresh.toString(), a.toString());
	for (size_t i = 0; i < a.size(); ++i)
		EXPECT_EQ(fresh.explicitStyle(2, i), a.explicitStyle(2, i));
	EXPECT_TRUE(fresh.diff(a.frontline()).empty());
	// Duplicate application is harmless.
	fresh.apply(a.diff());
	for (size_t i = 0; i < a.size(); ++i)
		EXPECT_EQ(fresh.explicitStyle(2, i), a.explicitStyle(2, i));
}

TEST(RichTextValueTest, ConcurrentFormatsAndClearConverge)
{
	RichText<int> a;
	a.insert(0, "abcdefghij");
	a.format(17, 0, 10, 1);
	RichText<int> b(a.origin());
	b.apply(a.diff());
	a.format(17, 1, 8, 2);
	b.clearStyle(17, 3, 9);
	auto from_a = a.diff(b.frontline());
	auto from_b = b.diff(a.frontline());
	a.apply(from_b);
	b.apply(from_a);
	for (size_t i = 0; i < a.size(); ++i)
		EXPECT_EQ(a.explicitStyle(17, i), b.explicitStyle(17, i));
	a.undo();
	b.apply(a.diff(b.frontline()));
	for (size_t i = 0; i < a.size(); ++i)
		EXPECT_EQ(a.explicitStyle(17, i), b.explicitStyle(17, i));
	b.undo();
	a.apply(b.diff(a.frontline()));
	for (size_t i = 0; i < a.size(); ++i)
	{
		EXPECT_EQ(a.explicitStyle(17, i), 1);
		EXPECT_EQ(b.explicitStyle(17, i), 1);
	}
}

TEST(RichTextValueTest, BoundaryDirectionsSurviveSync)
{
	RichText<int> a;
	a.insert(0, "abcd");
	a.format<OpenedRange>(1, 1, 3, 10);
	a.format<OpenedRange>(2, 1, 3, 20);
	RichText<int> b(a.origin());
	b.apply(a.diff());
	auto ops = b.diff();
	int formats = 0;
	for (const auto &op : ops)
	{
		if (op->type != OperationType::RangeFormat) continue;
		const auto *fmt = dynamic_cast<const Formatting<int> *>(op.get());
		ASSERT_NE(fmt, nullptr);
		EXPECT_TRUE(fmt->range.begin.isReversed());
		EXPECT_TRUE(fmt->range.end.isReversed());
		++formats;
	}
	EXPECT_EQ(formats, 2);
	b.insert(3, "X");
	a.apply(b.diff(a.frontline()));
	EXPECT_EQ(a.toString(), b.toString());
	for (size_t i = 0; i < a.size(); ++i)
		for (int key : {1, 2})
			EXPECT_EQ(a.explicitStyle(key, i), b.explicitStyle(key, i));
}

TEST(RichTextValueTest, RejectsWrongValueTypeWithoutConsumingOperation)
{
	RichText<int> doc;
	doc.insert(0, "abcd");
	auto replica = generateReplicaID();
	auto range = doc.toOpenedRange(0, 3);
	Formatting<std::string> wrong(replica, 10, 5, range, std::string("wrong"));
	EXPECT_FALSE(doc.apply(wrong));
	EXPECT_FALSE(doc.explicitStyle(5, 1));
	Formatting<int> right(replica, 10, 5, range, 42);
	EXPECT_TRUE(doc.apply(right));
	EXPECT_EQ(doc.explicitStyle(5, 1), 42);
}

TEST(RichTextValueTest, RepeatedRangeTreeSplitsAndReverseUndo)
{
	RichText<int> doc;
	doc.insert(0, std::string(200, 'a'));
	for (int i = 0; i < 80; ++i)
		ASSERT_NE(doc.format(400, i, 200 - i, i), 0u);
	for (int i = 0; i < 200; ++i)
		EXPECT_EQ(doc.explicitStyle(400, i), std::min({i, 199 - i, 79}));
	for (int i = 79; i >= 0; --i)
	{
		doc.undo();
		if (i == 0)
			EXPECT_FALSE(doc.explicitStyle(400, 100));
		else
			EXPECT_EQ(doc.explicitStyle(400, 100), i - 1);
	}
}

TEST(RichTextValueTest, ValueNeedsNeitherDefaultConstructionNorEquality)
{
	struct Value
	{
		int data;
		explicit Value(int data) : data(data) {}
	};
	RichText<Value> doc;
	doc.insert(0, "abc");
	doc.format(1, 0, 3, Value(7));
	EXPECT_EQ(doc.explicitStyle(1, 1)->data, 7);
	doc.clearStyle(1, 0, 3);
	EXPECT_FALSE(doc.explicitStyle(1, 1));
	doc.undo();
	EXPECT_EQ(doc.explicitStyle(1, 1)->data, 7);
	RichText<Value> other(doc.origin());
	other.apply(doc.diff());
	EXPECT_EQ(other.explicitStyle(1, 1)->data, 7);
}

TEST(RichTextValueTest, SnapshotOrdersCrossReplicaDependencies)
{
	RichText<int> source;
	const auto text_replica = *uuids::uuid::from_string("00000000-0000-0000-0000-000000000002");
	const auto format_replica = *uuids::uuid::from_string("00000000-0000-0000-0000-000000000001");
	ASSERT_TRUE(source.apply(Insertion<char>(text_replica, 2, source.toAnchor(0), "abc")));
	ASSERT_TRUE(source.apply(Formatting<int>(format_replica, 3, 8, source.toOpenedRange(0, 3), 99)));
	// Numeric replica ordering would put formatting before the text it references.
	auto snapshot = source.diff();
	ASSERT_EQ(snapshot.size(), 2u);
	EXPECT_EQ(snapshot[0]->type, OperationType::Insert);
	EXPECT_EQ(snapshot[1]->type, OperationType::RangeFormat);
	RichText<int> target(source.origin());
	target.apply(snapshot);
	EXPECT_EQ(target.toString(), "abc");
	EXPECT_EQ(target.explicitStyle(8, 1), 99);
}

TEST(RichTextValueTest, NewContentEditClearsFormatRedoHistory)
{
	for (int edit = 0; edit < 4; ++edit)
	{
		SCOPED_TRACE(edit);
		RichText<int> doc;
		doc.insert(0, "abcd");
		doc.format(1, 0, 4, 7);
		doc.undo();
		ASSERT_TRUE(doc.canRedo());
		size_t stamp = 0;
		switch (edit)
		{
		case 0: stamp = doc.insert(2, "X"); break;
		case 1: stamp = doc.insertObject(2, "image"); break;
		case 2: stamp = doc.insertParagraphHead(2); break;
		case 3: stamp = doc.del(1, 2); break;
		}
		ASSERT_NE(stamp, 0u);
		EXPECT_FALSE(doc.canRedo());
		auto content = doc.toString();
		doc.redo();
		EXPECT_EQ(doc.toString(), content);
		for (size_t pos = 0; pos < doc.size(); ++pos)
			EXPECT_FALSE(doc.explicitStyle(1, pos));
		doc.undo();
		EXPECT_EQ(doc.toString(), "abcd");
		ASSERT_TRUE(doc.canRedo());
		doc.redo();
		EXPECT_EQ(doc.toString(), content);
		EXPECT_FALSE(doc.canRedo());
	}
}

TEST(RichTextValueTest, RejectedInsertionPreservesFormatRedoHistory)
{
	RichText<int> doc;
	doc.insert(0, "abcd");
	doc.format(1, 0, 4, 7);
	doc.undo();
	ASSERT_TRUE(doc.canRedo());
	EXPECT_EQ(doc.insert(2, ""), 0u);
	EXPECT_TRUE(doc.canRedo());
	doc.redo();
	EXPECT_EQ(doc.explicitStyle(1, 2), 7);
}

template <typename Text>
static void checkSpecificUndoRedoHistory()
{
	for (bool redo : {false, true})
	{
		SCOPED_TRACE(redo);
		Text doc;
		Text peer(doc.origin());
		const auto local = doc.insert(0, "A");
		const auto remote = peer.insert(0, "B");
		ASSERT_EQ(local, remote); // Same stamp, different replicas.
		const OperationID target{peer.replicaID(), static_cast<uint32_t>(remote)};
		doc.apply(peer.diff());
		const auto both = doc.toString();
		if (redo)
		{
			peer.undo();
			doc.apply(peer.diff(doc.frontline()));
		}
		const auto before = doc.toString();
		doc.insert(0, "X");
		doc.undo();
		ASSERT_TRUE(doc.canRedo());
		const OperationID missing{peer.replicaID(), 1};
		EXPECT_EQ(redo ? doc.redoSpecific(missing) : doc.undoSpecific(missing), 0u);
		EXPECT_TRUE(doc.canRedo());

		ASSERT_NE(redo ? doc.redoSpecific(target) : doc.undoSpecific(target), 0u);
		EXPECT_FALSE(doc.canRedo());
		EXPECT_EQ(doc.toString(), redo ? both : "A");
		doc.undo();
		EXPECT_EQ(doc.toString(), before);
		doc.redo();
		EXPECT_EQ(doc.toString(), redo ? both : "A");
	}
}

TEST(PlainTextTest, SpecificUndoRedoRecordsLocalOperation)
{
	checkSpecificUndoRedoHistory<PlainText<>>();
}

TEST(RichTextTest, SpecificUndoRedoRecordsLocalOperation)
{
	checkSpecificUndoRedoHistory<RichText<int>>();
}

TEST(PlainTextTest, NewEditClearsRedoHistory)
{
	for (bool deletion : {false, true})
	{
		PlainText<> doc;
		doc.insert(0, "abcd");
		doc.insert(2, "X");
		doc.undo();
		ASSERT_TRUE(doc.canRedo());
		ASSERT_NE(deletion ? doc.del(1, 2) : doc.insert(2, "Y"), 0u);
		EXPECT_FALSE(doc.canRedo());
		auto content = doc.toString();
		doc.redo();
		EXPECT_EQ(doc.toString(), content);
		doc.undo();
		EXPECT_EQ(doc.toString(), "abcd");
		doc.redo();
		EXPECT_EQ(doc.toString(), content);
	}
}

namespace {
struct LifetimeValue
{
	inline static int live = 0;
	int key;
	explicit LifetimeValue(int key) : key(key) { ++live; }
	LifetimeValue(LifetimeValue &&other) noexcept : key(other.key) { ++live; }
	LifetimeValue(const LifetimeValue &) = delete;
	~LifetimeValue() { --live; }
	bool operator<(const LifetimeValue &other) const { return key < other.key; }
	size_t size() const { return 1; }
};
}

TEST(TreeLookupTest, EmptyTreesAndMovedFromTreesHaveNoFirstElement)
{
	OrderedSet<int, 2> set;
	EXPECT_EQ(set.begin(), set.end());
	EXPECT_EQ(set.find(1), set.end());
	EXPECT_EQ(set.lowerBound(1), set.end());
	EXPECT_EQ(set.upperBound(1), set.end());
	set.insert(1);
	auto movedSet = std::move(set);
	EXPECT_EQ(set.begin(), set.end());
	EXPECT_EQ(*movedSet.begin(), 1);

	Sequence<size_t, LifetimeValue, 2> seq;
	EXPECT_EQ(seq.begin(), seq.end());
	EXPECT_EQ(seq.begin().position(), 0u);
	seq.insertBefore(seq.end(), LifetimeValue(1));
	auto movedSeq = std::move(seq);
	EXPECT_EQ(seq.begin(), seq.end());
	EXPECT_EQ(movedSeq.begin()->key, 1);
}

TEST(TreeLookupTest, ExactLookupAndBoundsAcrossDuplicateLeaves)
{
	OrderedSet<int, 2> tree;
	tree.insert(2);
	tree.insert(6);
	for (int i = 0; i < 20; ++i)
		tree.insert(4);
	for (int missing : {1, 3, 5, 7})
		EXPECT_EQ(tree.find(missing), tree.end());
	EXPECT_EQ(*tree.lowerBound(3), 4);
	EXPECT_EQ(tree.find(4), tree.lowerBound(4));
	auto it = tree.lowerBound(4);
	for (int i = 0; i < 20; ++i, ++it)
	{
		ASSERT_NE(it, tree.end());
		EXPECT_EQ(*it, 4);
	}
	EXPECT_EQ(it, tree.upperBound(4));
	EXPECT_EQ(it, tree.find(6));
	EXPECT_EQ(tree.upperBound(6), tree.end());
}

TEST(TreeLifetimeTest, OverAlignedValueRecoversPinnedCellAfterSplits)
{
	struct alignas(32) Aligned
	{
		int key;
		bool operator<(const Aligned &other) const { return key < other.key; }
	};
	using Tree = OrderedSet<Aligned, 2>;
	Tree tree;
	auto pinned = tree.insert(Aligned{40});
	auto *value = &*pinned;
	for (int n = 0; n < 40; ++n)
		tree.insert(Aligned{n});
	Tree::Iterator recovered(value);
	ASSERT_EQ(recovered, pinned);
	EXPECT_EQ(recovered, tree.find(Aligned{40}));
	EXPECT_EQ((--recovered)->key, 39);
}

TEST(TreeLookupTest, SingleUpdatePropagatesAndPositionRefreshIsIdempotent)
{
	struct Item
	{
		size_t units;
		size_t size() const { return units; }
	};
	Sequence<size_t, Item, 2> seq;
	for (int n = 0; n < 32; ++n)
		seq.insertBefore(seq.end(), Item{1});
	auto pinned = seq.find(24);
	auto changed = seq.find(3);
	changed->units = 5;
	seq.update(changed);
	EXPECT_EQ(seq.end().position(), 36u);
	EXPECT_EQ(seq.find(7), changed);
	EXPECT_NE(seq.find(8), changed);
	pinned.update();
	EXPECT_EQ(pinned.position(), 28u);
	pinned.update();
	EXPECT_EQ(pinned.position(), 28u);
	EXPECT_EQ(seq.find(28), pinned);
}

TEST(TreeLifetimeTest, OrderedSetOwnsCellsAcrossSplitsAndMoves)
{
	using Tree = OrderedSet<LifetimeValue, 4>;
	static_assert(!std::is_copy_constructible_v<Tree>);
	static_assert(!std::is_copy_assignable_v<Tree>);
	ASSERT_EQ(LifetimeValue::live, 0);
	{
		Tree source;
		for (int i = 499; i >= 0; --i) source.insert(LifetimeValue(i));
		ASSERT_EQ(LifetimeValue::live, 500);
		auto pinned = source.begin();
		Tree moved(std::move(source));
		EXPECT_EQ(source.size(), 0u);
		EXPECT_EQ(pinned, moved.begin());
		source.insert(LifetimeValue(999));
		Tree destination;
		destination.insert(LifetimeValue(1000));
		destination = std::move(moved);
		EXPECT_EQ(LifetimeValue::live, 501);
		EXPECT_EQ(moved.size(), 0u);
		moved.insert(LifetimeValue(1001));
		int key = 0;
		for (auto it = destination.begin(); it != destination.end(); ++it)
			EXPECT_EQ(it->key, key++);
		EXPECT_EQ(key, 500);
		destination = std::move(destination);
		EXPECT_EQ(destination.size(), 500u);
	}
	EXPECT_EQ(LifetimeValue::live, 0);
}

TEST(TreeLifetimeTest, SequenceOwnsCellsAcrossSplitsAndMoves)
{
	using Tree = Sequence<size_t, LifetimeValue, 4>;
	static_assert(!std::is_copy_constructible_v<Tree>);
	ASSERT_EQ(LifetimeValue::live, 0);
	{
		Tree source;
		for (int i = 0; i < 500; ++i) source.insertBefore(source.end(), LifetimeValue(i));
		Tree moved(std::move(source));
		source.insertBefore(source.end(), LifetimeValue(999));
		Tree destination;
		destination.insertBefore(destination.end(), LifetimeValue(1000));
		destination = std::move(moved);
		EXPECT_EQ(LifetimeValue::live, 501);
		EXPECT_EQ(destination.end().position(), 500u);
		EXPECT_EQ(destination.find(250)->key, 250);
	}
	EXPECT_EQ(LifetimeValue::live, 0);
}

TEST(TreeLifetimeTest, EmptyTreesCanBeDestroyedAndMoved)
{
	OrderedSet<int, 4> source;
	OrderedSet<int, 4> destination(std::move(source));
	destination = std::move(source);
	EXPECT_EQ(destination.size(), 0u);
}

TEST(ReplicaStorageTest, MissingReplicaCannotAliasNextReplicaWithSameStamp)
{
	TextCRDT<> doc;
	const auto missing = ReplicaID::from_string("00000000-0000-0000-0000-000000000001").value();
	const auto author = ReplicaID::from_string("00000000-0000-0000-0000-000000000002").value();
	ASSERT_TRUE(doc.apply(Insertion<char>(author, 2, doc.insertAnchor(0), "abc")));
	const Anchor invalid(missing, 2, 1);
	EXPECT_EQ(doc.offset(invalid), std::string::npos);
	EXPECT_FALSE(doc.apply(Insertion<char>(author, 3, invalid, "X")));
	EXPECT_FALSE(doc.apply(UndoOperation(author, 3, {missing, 2})));
	EXPECT_EQ(doc.toString(), "abc");
	ASSERT_TRUE(doc.apply(UndoOperation(author, 3, {author, 2})));
	EXPECT_FALSE(doc.apply(RedoOperation(author, 4, {missing, 2})));
	EXPECT_EQ(doc.toString(), "");
	ASSERT_TRUE(doc.apply(RedoOperation(author, 4, {author, 2})));
	EXPECT_EQ(doc.toString(), "abc");
}

TEST(ReplicaStorageTest, SparseStampsUseDenseStorage)
{
	Replica replica;
	for (uint32_t stamp : {2u, 1000000u, 1000000000u})
	{
		auto op = std::make_unique<StoredDeletion>();
		op->stamp = stamp;
		replica.operations.push_back(std::move(op));
	}
	EXPECT_EQ(replica.operations.size(), 3u);
	EXPECT_EQ(replica.maxStamp(), 1000000000u);
	EXPECT_EQ(replica.findOperation(3), nullptr);
	EXPECT_EQ(replica.findOperation(1000000)->stamp, 1000000u);
	EXPECT_EQ((*replica.operationsAfter(2))->stamp, 1000000u);
	EXPECT_EQ(replica.operationsAfter(UINT32_MAX), replica.operations.cend());
}

TEST(ReplicaStorageTest, SparseStampsSupportAnchorsDiffAndUndo)
{
	RichText<int> doc;
	doc.insert(0, "abcd");
	auto replica = generateReplicaID();
	Insertion<char> inserted(replica, 1000000000, doc.toAnchor(2), "X");
	ASSERT_TRUE(doc.apply(inserted));
	EXPECT_FALSE(doc.apply(inserted));
	EXPECT_EQ(doc.toString(), "abXcd");
	EXPECT_FALSE(doc.apply(UndoOperation(replica, 1000000001, {replica, 500000000})));
	ASSERT_TRUE(doc.apply(UndoOperation(replica, 1000000001, {replica, 1000000000})));
	EXPECT_EQ(doc.toString(), "abcd");
	ASSERT_TRUE(doc.apply(RedoOperation(replica, 1000000002, {replica, 1000000000})));
	EXPECT_EQ(doc.toString(), "abXcd");
	auto delta = doc.diff({{replica, 1000000000}});
	size_t remote = 0;
	for (const auto &op : delta) if (op->replica == replica) ++remote;
	EXPECT_EQ(remote, 2u);
	RichText<int> copy(doc.origin());
	copy.apply(doc.diff());
	EXPECT_EQ(copy.toString(), doc.toString());
	EXPECT_TRUE(doc.diff(copy.frontline()).empty());
	EXPECT_TRUE(copy.diff(doc.frontline()).empty());
}

TEST(ViewPatchTest, NestedGroupAndHistoryPublishOneFinalView)
{
	PlainText<> doc;
	doc.insert(0, "abcdef");
	std::vector<ViewPatch> events;
	std::string mirror = doc.toString();
	PlainText<> peer(doc.origin());
	peer.apply(doc.diff());
	size_t batches = 0;
	doc.onLocalChange([&](const auto &ops)
	{
		++batches;
		EXPECT_EQ(ops.size(), 3u);
		peer.apply(ops);
		EXPECT_EQ(peer.toString(), doc.toString());
	});
	doc.onChange([&](const ViewPatch &patch)
	{
		events.push_back(patch);
		for (auto it = patch.splices.rbegin(); it != patch.splices.rend(); ++it)
			mirror.replace(it->offset, it->removed, doc.slice(it->newOffset, it->newOffset + it->inserted));
		EXPECT_EQ(mirror, doc.toString());
	});
	doc.beginGroup();
	doc.del(1, 3);
	doc.beginGroup();
	doc.insert(1, "XYZ");
	doc.endGroup();
	doc.insert(5, "!");
	EXPECT_TRUE(events.empty());
	doc.endGroup();
	ASSERT_EQ(events.size(), 1u);
	EXPECT_EQ(events[0].splices, (std::vector<ViewPatch::Splice>{{1, 2, 3, 1}, {4, 0, 1, 5}}));
	doc.undo();
	EXPECT_EQ(mirror, "abcdef");
	doc.redo();
	EXPECT_EQ(mirror, "aXYZd!ef");
	EXPECT_EQ(events.size(), 3u);
	EXPECT_EQ(batches, 3u);
}

TEST(ViewPatchTest, DeletionSkipsNewerInsertionAndHiddenHistory)
{
	PlainText<> doc;
	doc.insert(0, "abcd");
	auto gap = doc.toAnchor(2);
	Deletion outer(generateReplicaID(), 20, doc.toClosedRange(0, 4));
	Deletion inner(generateReplicaID(), 10, doc.toClosedRange(1, 2));
	doc.apply(Insertion<char>(generateReplicaID(), 30, gap, "X"));
	std::vector<ViewPatch> events;
	doc.onChange([&](const auto &p) { events.push_back(p); });
	doc.onLocalChange([](const auto &) { FAIL() << "remote echo"; });
	ASSERT_TRUE(doc.apply(outer));
	ASSERT_TRUE(doc.apply(inner));
	ASSERT_FALSE(doc.apply(inner));
	ASSERT_EQ(events.size(), 1u);
	EXPECT_EQ(events[0].splices, (std::vector<ViewPatch::Splice>{{0, 2, 0, 0}, {3, 2, 0, 1}}));
	ASSERT_TRUE(doc.apply(UndoOperation(outer.replica, 31, {outer.replica, 20})));
	EXPECT_EQ(doc.toString(), "aXcd");
	ASSERT_EQ(events.size(), 2u);
	EXPECT_EQ(events[1].splices, (std::vector<ViewPatch::Splice>{{0, 0, 1, 0}, {1, 0, 2, 2}}));
	ASSERT_TRUE(doc.apply(RedoOperation(outer.replica, 32, {outer.replica, 20})));
	ASSERT_EQ(events.size(), 3u);
	EXPECT_EQ(events[2].splices, (std::vector<ViewPatch::Splice>{{0, 1, 0, 0}, {2, 2, 0, 1}}));
}

TEST(ViewPatchTest, StyleWinnersAndRemoteBatch)
{
	RichText<int, char16_t> doc;
	doc.insert(0, u"abcdef");
	auto first = doc.format(0, 1, 6, 5);
	doc.format(0, 2, 4, 7);
	std::vector<ViewPatch> events;
	doc.onChange([&](const auto &p) { events.push_back(p); });
	doc.undoSpecific({doc.replicaID(), static_cast<uint32_t>(first)});
	ASSERT_EQ(events.size(), 1u);
	EXPECT_EQ(events.back().styles, (std::vector<ViewPatch::StyleRange>{{0, 1, 2}, {0, 4, 6}}));
	doc.beginGroup();
	doc.clearStyle(0, 2, 4);
	doc.insertObject(0, "picture");
	doc.insertParagraphHead(0);
	doc.endGroup();
	ASSERT_EQ(events.size(), 2u);
	EXPECT_EQ(events.back().styles, (std::vector<ViewPatch::StyleRange>{{0, 4, 6}}));
	EXPECT_EQ(events.back().splices, (std::vector<ViewPatch::Splice>{{0, 0, 2, 0}}));
	RichText<int, char16_t> peer(doc.origin());
	peer.onChange([&](const ViewPatch &p)
	{
		events.push_back(p);
		EXPECT_EQ(peer.toString(), doc.toString());
		EXPECT_EQ(p.splices, (std::vector<ViewPatch::Splice>{{0, 0, 8, 0}}));
	});
	peer.apply(doc.diff());
	peer.apply(doc.diff());
	EXPECT_EQ(events.size(), 3u);
}

TEST(ViewPatchTest, ReactivatedStylesOnlyInvalidatePreviouslyWinningSpans)
{
	RichText<int> doc;
	doc.insert(0, "abcdef");
	const auto outer = generateReplicaID();
	const auto inner = generateReplicaID();
	ASSERT_TRUE(doc.apply(Formatting<int>(outer, 20, 1, doc.toOpenedRange(0, 6), 7)));
	ASSERT_TRUE(doc.apply(Formatting<int>(inner, 10, 1, doc.toOpenedRange(1, 5), 8)));
	ASSERT_NE(doc.clearStyle(1, 2, 4), 0u);
	std::vector<ViewPatch> patches;
	doc.onChange([&](const ViewPatch &patch) { patches.push_back(patch); });
	const std::vector<ViewPatch::StyleRange> expected{{1, 0, 2}, {1, 4, 6}};
	ASSERT_TRUE(doc.apply(UndoOperation(outer, 30, {outer, 20})));
	ASSERT_EQ(patches.size(), 1u);
	EXPECT_EQ(patches.back().styles, expected);
	EXPECT_FALSE(doc.explicitStyle(1, 0));
	EXPECT_EQ(doc.explicitStyle(1, 1), 8);
	EXPECT_FALSE(doc.explicitStyle(1, 2));
	EXPECT_EQ(doc.explicitStyle(1, 4), 8);
	ASSERT_TRUE(doc.apply(RedoOperation(outer, 31, {outer, 20})));
	ASSERT_EQ(patches.size(), 2u);
	EXPECT_EQ(patches.back().styles, expected);
	EXPECT_EQ(doc.explicitStyle(1, 1), 7);
	EXPECT_FALSE(doc.explicitStyle(1, 3));
}

TEST(ViewPatchTest, LocalOperationsWithoutVisibleEffect)
{
	PlainText<> doc;
	doc.insert(0, "abc");
	auto range = doc.toClosedRange(0, 3);
	doc.del(range);
	size_t local = 0;
	doc.onLocalChange([&](const auto &ops) { local += ops.size(); });
	doc.onChange([](const auto &) { FAIL() << "no visible change"; });
	EXPECT_NE(doc.del(range), 0u);
	doc.undo();
	doc.redo();
	EXPECT_EQ(doc.insert(0, ""), 0u);
	EXPECT_EQ(local, 3u);
	doc.onChange({});
	doc.insert(0, "x");
	EXPECT_EQ(local, 4u);
}

TEST(ViewPatchTest, ComposedSplicesReconstructEachBatch)
{
	std::mt19937 random(381);
	PlainText<> doc;
	std::string mirror;
	doc.onChange([&](const ViewPatch &patch)
	{
		auto final = doc.toString();
		for (auto it = patch.splices.rbegin(); it != patch.splices.rend(); ++it)
		{
			ASSERT_LE(it->offset + it->removed, mirror.size());
			ASSERT_LE(it->newOffset + it->inserted, final.size());
			mirror.replace(it->offset, it->removed, final, it->newOffset, it->inserted);
		}
	});
	for (int i = 0; i < 50; ++i)
	{
		doc.beginGroup();
		for (int j = 0; j < 12; ++j)
		{
			size_t pos = random() % (doc.size() + 1);
			if (pos == doc.size() || random() % 2)
				doc.insert(pos, std::string(1 + random() % 5, 'a' + random() % 26));
			else
				doc.del(pos, pos + 1 + random() % (doc.size() - pos));
		}
		doc.endGroup();
		ASSERT_EQ(mirror, doc.toString());
		doc.undo();
		ASSERT_EQ(mirror, doc.toString());
		doc.redo();
		ASSERT_EQ(mirror, doc.toString());
	}
}

TEST(ViewPatchTest, FullyCoveredHistoryDoesNotPublishTemporaryRestoration)
{
	PlainText<> doc;
	doc.insert(0, "abcdef");
	auto range = doc.toClosedRange(0, 6);
	Deletion outer(generateReplicaID(), 20, range);
	Deletion older(generateReplicaID(), 10, range);
	doc.apply(outer);
	size_t count = 0;
	doc.onChange([&](const ViewPatch &patch)
	{
		++count;
		doc.onChange({});
		EXPECT_EQ(patch.splices, (std::vector<ViewPatch::Splice>{{0, 0, 6, 0}}));
	});
	doc.apply(older);
	doc.apply(UndoOperation(outer.replica, 21, {outer.replica, 20}));
	EXPECT_EQ(count, 0u);
	doc.apply(UndoOperation(older.replica, 22, {older.replica, 10}));
	doc.undo();
	EXPECT_EQ(count, 1u);
}

TEST(CRDTDispatchTest, PlainTextRejectsExtensionsWithoutRecordingThem)
{
	struct PlainDocument : TextCRDT<char> {} doc;
	ASSERT_TRUE(doc.apply(Insertion<char>(doc.id(), doc.stamp(), doc.insertAnchor(0), "abc")));
	const auto before = doc.frontline();
	const auto stamp = doc.stamp();
	const FormatRange range(doc.reversedAnchor(0), doc.reversedAnchor(2));
	EXPECT_FALSE(doc.apply(Formatting<int>(doc.id(), stamp, 0, range, 1)));
	EXPECT_FALSE(doc.apply(ParagraphHeadInsert(doc.id(), stamp, doc.insertAnchor(1))));
	EXPECT_FALSE(doc.apply(InlineObjectInsert(doc.id(), stamp, doc.insertAnchor(1), "image")));
	EXPECT_TRUE(doc.diff(before).empty());
	EXPECT_EQ(doc.stamp(), stamp);
	EXPECT_EQ(doc.toString(), "abc");
}

TEST(CRDTDispatchTest, RichDocumentPreservesExtensionsThroughBaseReference)
{
	struct RichDocument : RichTextCRDT<int> {} doc;
	TextCRDT<char> &base = doc;
	const auto id = base.id();
	ASSERT_TRUE(base.apply(Insertion<char>(id, base.stamp(), base.insertAnchor(0), "abc")));
	const FormatRange range(base.reversedAnchor(0), base.reversedAnchor(2));
	const auto style = base.stamp();
	ASSERT_FALSE(base.apply(Formatting<double>(id, style, 0, range, 1.5)));
	ASSERT_TRUE(base.apply(Formatting<int>(id, style, 0, range, 7)));
	ASSERT_TRUE(base.undo(UndoOperation(id, base.stamp(), {id, style})));
	EXPECT_FALSE(doc.explicitStyle(0, 1));
	ASSERT_TRUE(base.redo(RedoOperation(id, base.stamp(), {id, style})));
	EXPECT_EQ(doc.explicitStyle(0, 1), 7);

	const auto head = base.stamp();
	ASSERT_TRUE(base.apply(ParagraphHeadInsert(id, head, base.insertAnchor(0))));
	const auto image = base.stamp();
	ASSERT_TRUE(base.apply(InlineObjectInsert(id, image, base.insertAnchor(1), "img")));
	for (auto stamp : {head, image})
	{
		ASSERT_TRUE(base.undo(UndoOperation(id, base.stamp(), {id, stamp})));
		EXPECT_EQ(base.size(), 4u);
		ASSERT_TRUE(base.redo(RedoOperation(id, base.stamp(), {id, stamp})));
		EXPECT_EQ(base.size(), 5u);
	}

	auto ops = base.diff({});
	ASSERT_EQ(ops.size(), 10u);
	RichTextCRDT<int> peer(base.origin());
	TextCRDT<char> &receiver = peer;
	receiver.apply(ops);
	EXPECT_EQ(peer.toString(), doc.toString());
	EXPECT_EQ(peer.explicitStyle(0, 2), 7);
	EXPECT_TRUE(peer.diff(doc.frontline()).empty());
	EXPECT_TRUE(doc.diff(peer.frontline()).empty());
}
