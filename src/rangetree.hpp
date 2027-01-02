#pragma once

#include "piecetree.hpp"

#include <algorithm>
#include <unordered_set>
#include <vector>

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

	// The caller supplies history offsets and prepares any required piece boundaries.
	template <typename PieceTree>
	void apply(StoredRangeOp *op, const PieceTree &piece_tree, size_t left_offset, size_t right_offset)
	{
		assert(!op->left && !op->right && left_offset < right_offset);
		op->left = &*addTag(RangeTag(true, op), piece_tree, left_offset);
		op->right = &*addTag(RangeTag(false, op), piece_tree, right_offset);
		// Both events are inactive until redo. Seed in order in case they are adjacent.
		op->left->winner = winnerBefore(Iterator(op->left));
		op->right->winner = winnerBefore(Iterator(op->right));
	}

	// Call after reactivating covered operations and refreshing any cached winners.
	void removeTags(StoredRangeOp *op)
	{
		assert(op->left && op->right);
		assert(op->left->status == TagStatus::Undone && op->right->status == TagStatus::Undone);
		this->erase(Iterator(op->left));
		this->erase(Iterator(op->right));
		op->left = op->right = nullptr;
	}

	StoredRangeOp *winnerBefore(Iterator it) const
	{
		if (it == this->begin())
			return nullptr;
		--it;
		return it->winner;
	}

	// W+(offset) when include_at_offset is true, W-(offset) otherwise.
	template <typename PieceTree>
	StoredRangeOp *winnerAt(size_t history_offset, const PieceTree &piece_tree, bool include_at_offset) const
	{
		auto it = include_at_offset
					  ? upperBound(history_offset, piece_tree)
					  : lowerBound(history_offset, piece_tree);
		return winnerBefore(it);
	}

	template <typename PieceTree>
	Iterator lowerBound(size_t history_offset, const PieceTree &piece_tree) const
	{
		return Base::lowerBound(history_offset, [&piece_tree](const RangeTag &tag, size_t offset)
		{
			return piece_tree.historyOffset(tag.anchor()) < offset;
		});
	}

	template <typename PieceTree>
	Iterator upperBound(size_t history_offset, const PieceTree &piece_tree) const
	{
		return Base::upperBound(history_offset, [&piece_tree](size_t offset, const RangeTag &tag)
		{
			return offset < piece_tree.historyOffset(tag.anchor());
		});
	}

	// A winner sharing this endpoint does not cross it. Use its fallback
	// on the same side; leave Bad for the tag scan if the candidate is newer.
	void seedOld(RangeTag *tag, StoredRangeOp *winner)
	{
		if (winner)
		{
			const auto *side = tag->is_left ? winner->left : winner->right;
			if (side->anchor() == tag->anchor())
			{
				assert(side->status == TagStatus::Active && side->old.isGood());
				winner = side->old;
			}
		}
		if (!winner || *winner < *tag->cur)
			tag->old = winner;
		else
			tag->old.setBad();
	}

private:
	// Even coincident tags need their own winner. Publish only changed runs,
	// splitting a run when undo restores a different operation (possibly null).
	struct ChangedSpans
	{
		RangeTag *first = nullptr;

		template <typename Visit>
		void flush(RangeTag *end, Visit &visit)
		{
			if (first && first->anchor() != end->anchor())
				visit(first, end, first->winner);
			first = nullptr;
		}

		template <typename Visit>
		void update(RangeTag *left, StoredRangeOp *winner, bool changed, Visit &visit)
		{
			if (first && (!changed || first->winner != winner))
				flush(left, visit);
			if (changed)
			{
				left->winner = winner;
				if (!first)
					first = left;
			}
		}
	};

public:
	// Visit maximal changed spans in tag order with their new winner.
	template <typename Visit>
	void redoRangeOp(StoredRangeOp *stored_op, Visit &&visit)
	{
		auto left_it = Iterator(stored_op->left);
		auto right_it = Iterator(stored_op->right);
		bool has_across = false;
		auto first_across = left_it;
		auto last_across = right_it;
		// Only the forward scan visits spans. The old-pointer repairs below do not.
		auto it = left_it;
		ChangedSpans changes;
		auto *prev = stored_op->left;
		for (++it;; ++it)
		{
			RangeTag *tag = &*it;
			changes.update(prev, stored_op, !prev->winner || *prev->winner < *stored_op, visit);
			if (it == right_it)
				break;
			prev = tag;
			if (tag->status == TagStatus::Undone || tag->status == TagStatus::UnUsed)
				continue;
			if ((tag->old == nullptr || *tag->old < *stored_op) && (*stored_op < *tag->cur))
			{
				has_across = true;
				if (first_across == left_it)
					first_across = it;
				if (last_across != right_it && last_across != first_across)
					last_across->old = stored_op;
				last_across = it;
			}
		}

		changes.flush(stored_op->right, visit);

		// update left and right tags
		if (!has_across)
		{
			// case 1: newest operation
			if (left_it->old.isGood() && right_it->old.isGood())
				left_it->status = right_it->status = TagStatus::Active;
			// case 2: fully covered by other operations
			else
			{
				// assert below can be false when it has a common begin/end with other ops
				// assert(left_it->old.isBad() && right_it->old.isBad());
				// TODO: we can apply it instead of marking UnUsed
				left_it->status = right_it->status = TagStatus::UnUsed;
			}
			return;
		}
		// case 3: update the `old` pointers of left and right tags
		left_it->status = right_it->status = TagStatus::Active;
		if (left_it->old.isBad())
		{
			StoredRangeOp *newest = first_across->old;
			auto it = first_across;
			for (--it; it != left_it; --it)
			{
				RangeTag *tag = &*it;
				if (tag->status == TagStatus::Undone || tag->status == TagStatus::UnUsed)
					continue;
				if (tag->is_left && tag->cur == newest)
					newest = tag->old;
				else if (!tag->is_left && (newest == nullptr || *newest < *tag->cur) && (*tag->cur < *stored_op))
				{
					assert(tag->old == newest);
					newest = tag->cur;
				}
			}
			left_it->old = newest;
		}

		if (right_it->old.isBad())
		{
			StoredRangeOp *newest = last_across->old;
			auto it = last_across;
			for (++it; it != right_it; ++it)
			{
				RangeTag *tag = &*it;
				if (tag->status == TagStatus::Undone || tag->status == TagStatus::UnUsed)
					continue;
				if (!tag->is_left && tag->cur == newest)
					newest = tag->old;
				else if (tag->is_left && (*tag->cur < *stored_op) && (newest == nullptr || *newest < *tag->cur))
				{
					assert(tag->old == newest);
					newest = tag->cur;
				}
			}
			right_it->old = newest;
		}
		first_across->old = last_across->old = stored_op;
		assert(left_it->old.isGood() == right_it->old.isGood());
	}

	// Only spans previously won by stored_op change. The caller must
	// reactivate returned operations in order, without seeding old again.
	template <typename Visit>
	std::vector<StoredRangeOp *> undoRangeOp(StoredRangeOp *stored_op, Visit &&visit)
	{
		auto left_it = Iterator(stored_op->left);
		auto right_it = Iterator(stored_op->right);

		if (left_it->status == TagStatus::UnUsed || right_it->status == TagStatus::UnUsed)
		{
			left_it->status = right_it->status = TagStatus::Undone;
			return {};
		}
		left_it->status = right_it->status = TagStatus::Undone;

		// find all unused tags to update later
		// unused range ops must be fully covered by another op, so we only need to check ops fully covered by this op
		std::unordered_set<StoredRangeOp *> unused_ops;
		std::vector<StoredRangeOp *> ops_covered;
		StoredRangeOp *newest = left_it->old;
		auto it = left_it;
		ChangedSpans changes;
		auto *prev = stored_op->left;
		for (++it;; ++it)
		{
			RangeTag *tag = &*it;
			changes.update(prev, newest, prev->winner == stored_op, visit);
			if (it == right_it)
				break;
			prev = tag;
			if (tag->status == TagStatus::Undone)
				continue;
			if (tag->status == TagStatus::UnUsed && *stored_op < *tag->cur)
				continue;
			if (tag->status == TagStatus::Active && tag->old != nullptr && *stored_op < *tag->old)
				continue;
			if (tag->old == stored_op)
			{
				tag->old = newest;
			}
			else if (tag->is_left)
			{
				if (tag->status == TagStatus::UnUsed)
				{
					unused_ops.insert(tag->cur);
					if (newest == nullptr || *newest < *tag->cur)
						tag->old = newest;
					// an op with left and right tags both older than newest can still be newer than newest in middle
					// so all unused tags should be recorded
					else
						tag->old.setBad();
					continue;
				}
				else if (newest == nullptr || *newest < *tag->cur)
				{
					assert(tag->old == newest);
					newest = tag->cur;
				}
			}
			else if (!tag->is_left)
			{
				if (tag->status == TagStatus::UnUsed)
				{
					if (unused_ops.find(tag->cur) != unused_ops.end())
					{
						ops_covered.push_back(tag->cur);
						if (newest == nullptr || *newest < *tag->cur)
							tag->old = newest;
						else
							tag->old.setBad();
					}
				}
				else if (tag->cur == newest)
					newest = tag->old;
			}
		}

		changes.flush(stored_op->right, visit);

		// covered ops must be done from newest to oldest, as redoing older op can affect the `old` tag
		std::sort(ops_covered.begin(), ops_covered.end(),
				  [](StoredRangeOp *a, StoredRangeOp *b)
		{
			return *b < *a;
		});
		return ops_covered;
	}

protected:
	template <typename PieceTree>
	auto addTag(RangeTag tag, const PieceTree &piece_tree, size_t history_offset)
	{
		auto it = this->insert(std::move(tag),
							   [&piece_tree, history_offset](const RangeTag &a, const RangeTag &b)
		{
			size_t a_offset = piece_tree.historyOffset(a.anchor());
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