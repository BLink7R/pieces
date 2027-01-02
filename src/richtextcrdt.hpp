#pragma once

#include "textcrdt.hpp"

#include <type_traits>
#include <unordered_map>

// Value has snapshot semantics: copies must not observe external mutation.
// Keys, defaults, schema validation and value codecs belong to the caller.
template <typename Value, typename CharT = char>
class RichTextCRDT : public TextCRDT<CharT>
{
private:
	using Base = TextCRDT<CharT>;
	static_assert(std::is_copy_constructible_v<Value>, "Style values must be copy constructible");
	std::unordered_map<StyleKey, std::unique_ptr<RangeTree<4>>> styles;

	struct FormatUpdater
	{
		const RichTextCRDT &doc;
		StyleKey key;
		ViewPatch *patch;

		void operator()(RangeTag *left, RangeTag *right, StoredRangeOp *) const
		{
			if (patch)
				patch->invalidate(key, doc.piece_tree.visibleOffset(left->anchor()),
								  doc.piece_tree.visibleOffset(right->anchor()));
		}
	};

	void redoFormat(RangeTree<4> &tree, StoredRangeOp *target, size_t left_offset, size_t right_offset, ViewPatch *patch)
	{
		tree.apply(target, Base::piece_tree, left_offset, right_offset);
		// Read the inside of each boundary while the target is still inactive.
		tree.seedOld(target->left, tree.winnerAt(left_offset, Base::piece_tree, true));
		tree.seedOld(target->right, tree.winnerAt(right_offset, Base::piece_tree, false));
		tree.redoRangeOp(target, FormatUpdater{*this, target->styleType(), patch});
	}

	void redoFormat(StoredRangeOp *op, ViewPatch *patch)
	{
		// Text edits since undo may have moved both anchors.
		redoFormat(*styles.at(op->styleType()), op, Base::piece_tree.historyOffset(op->begin),
				   Base::piece_tree.historyOffset(op->end), patch);
	}

	void undoFormat(StoredRangeOp *op, ViewPatch *patch)
	{
		auto &tree = *styles.at(op->styleType());
		// Reactivation can only change spans already invalidated by removing op.
		for (auto *covered : tree.undoRangeOp(op, FormatUpdater{*this, op->styleType(), patch}))
			tree.redoRangeOp(covered, [](RangeTag *, RangeTag *, StoredRangeOp *) {});
		tree.removeTags(op);
	}

protected:
	const std::unordered_map<StyleKey, std::unique_ptr<RangeTree<4>>> &formatTrees() const
	{
		return styles;
	}

	std::unique_ptr<Operation> exportOp(const StoredOperation &op) const override
	{
		const auto &id = op.replica->id;
		switch (op.type())
		{
		case OperationType::ParagraphHead:
			return std::make_unique<ParagraphHeadInsert>(id, op.stamp, static_cast<const StoredContent &>(op).anchor.toAnchor());
		case OperationType::InlineObject:
		{
			const auto &obj = static_cast<const StoredInlineObject<CharT> &>(op);
			return std::make_unique<InlineObjectInsert>(id, op.stamp, obj.anchor.toAnchor(), obj.id);
		}
		case OperationType::RangeFormat:
		{
			const auto &stored = static_cast<const StoredFormat<Value> &>(op);
			return std::make_unique<Formatting<Value>>(id, op.stamp, stored.key,
													   FormatRange(stored.begin.toAnchor(), stored.end.toAnchor()), stored.value);
		}
		default:
			return Base::exportOp(op);
		}
	}

	void redoOp(UndoRedoableOp *target, ViewPatch *patch) override
	{
		switch (target->type())
		{
		case OperationType::ParagraphHead:
		case OperationType::InlineObject:
			return Base::redoInsertion(static_cast<StoredContent *>(target), patch);
		case OperationType::RangeFormat:
			return redoFormat(static_cast<StoredRangeOp *>(target), patch);
		default:
			return Base::redoOp(target, patch);
		}
	}

	void undoOp(UndoRedoableOp *target, ViewPatch *patch) override
	{
		switch (target->type())
		{
		case OperationType::ParagraphHead:
		case OperationType::InlineObject:
			return Base::undoInsertion(static_cast<StoredContent *>(target), patch);
		case OperationType::RangeFormat:
			return undoFormat(static_cast<StoredRangeOp *>(target), patch);
		default:
			return Base::undoOp(target, patch);
		}
	}

public:
	using typename Base::Iterator;
	using typename Base::String;

	RichTextCRDT(const ReplicaID &origin = {})
		: Base(origin)
	{
	}

	using Base::apply; // Keep the batch overload visible.

	bool apply(const Operation &op, ViewPatch *patch = nullptr) override
	{
		switch (op.type)
		{
		case OperationType::ParagraphHead:
			return insertParagraphHead(static_cast<const ParagraphHeadInsert &>(op), patch);
		case OperationType::InlineObject:
			return insertInlineObject(static_cast<const InlineObjectInsert &>(op), patch);
		case OperationType::RangeFormat:
		{
			const auto *format_op = dynamic_cast<const Formatting<Value> *>(&op);
			return format_op && format(*format_op, patch);
		}
		default:
			return Base::apply(op, patch);
		}
	}

	// insert an atomic size-1 paragraph head (describes paragraph attributes)
	bool insertParagraphHead(const ParagraphHeadInsert &op, ViewPatch *patch = nullptr)
	{
		return Base::template insertContent<StoredParagraphHead<CharT>>(op.replica, op.stamp, op.anchor, patch);
	}

	// insert an atomic size-1 inline object (image/shape/table/...)
	bool insertInlineObject(const InlineObjectInsert &op, ViewPatch *patch = nullptr)
	{
		if (op.id.empty())
			return false; // no-op
		return Base::template insertContent<StoredInlineObject<CharT>>(op.replica, op.stamp, op.anchor, patch, op.id);
	}

	std::optional<Value> explicitStyle(StyleKey key, size_t offset) const
	{
		if (offset >= Base::size())
			return std::nullopt;
		auto tree_it = styles.find(key);
		if (tree_it == styles.end() || !tree_it->second)
			return std::nullopt;
		auto piece_it = Base::piece_tree.upper_bound(offset);
		if (piece_it.isNull())
			return std::nullopt;
		size_t history_offset = piece_it.position().total + (offset - piece_it.position().visible);
		StoredRangeOp *op = tree_it->second->winnerAt(history_offset, Base::piece_tree, true);
		if (op == nullptr)
			return std::nullopt;
		return static_cast<const StoredFormat<Value> *>(op)->value;
	}

	bool format(const Formatting<Value> &op, ViewPatch *patch = nullptr)
	{
		if (!op.range.begin.isReversed() || !op.range.end.isReversed())
			return false;
		auto begin = Base::toStored(op.range.begin);
		auto end = Base::toStored(op.range.end);
		if (begin.seg == nullptr || end.seg == nullptr)
			return false;
		const auto left_offset = Base::piece_tree.historyOffset(begin);
		const auto right_offset = Base::piece_tree.historyOffset(end);
		if (left_offset >= right_offset)
			return false; // empty or reversed range

		auto *stored_op = Base::template storeOp<StoredFormat<Value>>(op.replica, op.stamp, op.key, op.value);
		if (!stored_op)
			return false; // duplicate operation

		auto &tree = styles[op.key];
		if (!tree)
			tree = std::make_unique<RangeTree<4>>();
		stored_op->begin = begin;
		stored_op->end = end;
		redoFormat(*tree, stored_op, left_offset, right_offset, patch);
		return true;
	}
};
