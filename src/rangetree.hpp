#pragma once

#include "piecetree.hpp"

template <uint8_t N>
class RangeTree : public OrderedSet<RangeTag, N>
{
public:
	using Base = OrderedSet<RangeTag, N>;
	using Iterator = typename Base::Iterator;
	using NodeT = typename Base::NodeT;
	using InternalNodeT = typename Base::InternalNodeT;
	using LeafNodeT = typename Base::LeafNodeT;

	RangeTree() = default;
	RangeTree(const RangeTree &) = delete;
	RangeTree &operator=(const RangeTree &) = delete;
	RangeTree &operator=(RangeTree &&) = delete;

	RangeTree(RangeTree &&) = default;
	~RangeTree() = default;

	// Deletions need piece boundaries for tombstone updates.
	template <typename PieceTree>
	auto apply(RangeTag left, RangeTag right, PieceTree &piece_tree)
	{
		auto begin = addTag(left, piece_tree, splitAt(left.anchor, piece_tree));
		auto end = addTag(right, piece_tree, splitAt(right.anchor, piece_tree));
		return std::make_pair(begin, end);
	}

	// Reuse the validated history offsets; inserting tags cannot move text.
	template <typename PieceTree>
	auto applyFormat(RangeTag left, RangeTag right, const PieceTree &piece_tree,
					 size_t left_offset, size_t right_offset)
	{
		assert(left_offset < right_offset);
		auto begin = addTag(left, piece_tree, left_offset);
		auto end = addTag(right, piece_tree, right_offset);
		return std::make_pair(begin, end);
	}

	StoredRangeOp *winnerBefore(Iterator it) const
	{
		if (this->size() == 0 || it == this->begin())
			return nullptr;
		--it;
		return it->winner;
	}

	template <typename PieceTree>
	Iterator lowerBound(size_t history_offset, const PieceTree &piece_tree) const
	{
		return this->find(history_offset,
						  [&piece_tree](const RangeTag &tag, size_t offset)
		{
			return piece_tree.historyOffset(tag.anchor) < offset;
		});
	}

	template <typename PieceTree>
	Iterator upperBound(size_t history_offset, const PieceTree &piece_tree) const
	{
		return this->find(history_offset,
						  [&piece_tree](const RangeTag &tag, size_t offset)
		{
			return piece_tree.historyOffset(tag.anchor) <= offset;
		});
	}

	// W+(offset) when include_at_offset is true, W-(offset) otherwise.
	template <typename PieceTree>
	StoredRangeOp *winnerAt(size_t history_offset, const PieceTree &piece_tree, bool include_at_offset) const
	{
		if (this->size() == 0)
			return nullptr;
		auto it = include_at_offset
					  ? upperBound(history_offset, piece_tree)
					  : lowerBound(history_offset, piece_tree);
		return winnerBefore(it);
	}

protected:
	template <typename PieceTree>
	static size_t splitAt(const StoredAnchor &anchor, PieceTree &piece_tree)
	{
		auto piece_it = piece_tree.find(anchor);
		int32_t offset = anchor.segOffset() - static_cast<int32_t>(piece_it->seg_offset);
		if (offset == piece_it->len)
			++piece_it;
		else if (offset > 0)
			piece_it = piece_tree.split(piece_it, offset);
		return piece_it.position().total;
	}

	template <typename PieceTree>
	auto addTag(RangeTag tag, const PieceTree &piece_tree, size_t history_offset)
	{
		auto it = this->insert(std::move(tag),
							   [&piece_tree, history_offset](const RangeTag &a, const RangeTag &b)
		{
			size_t a_offset = piece_tree.historyOffset(a.anchor);
			if (a_offset != history_offset)
				return a_offset < history_offset;
			// Each tree uses one range kind: opened for styles, closed for deletions.
			// Opened endpoints are all reversed; for closed ranges, right-before-left
			// also orders normal anchors before reversed anchors at equal positions.
			// new right tag-----  -----new left tag
			// old right tag--- |  | ---old left tag
			//  (prev piece]  | |  | |  [next piece)
			// -------------------------- covered old range op
			if (a.is_left != b.is_left)
				return b.is_left;
			if (a.is_left)
				return *b.cur < *a.cur;
			return *a.cur < *b.cur;
		});
		return it;
	}
};