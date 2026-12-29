#pragma once

#include <map>
#include <tuple>
#include <unordered_set>

#include "piecetree.hpp"
#include "rangetree.hpp"
#include "taggedptr.hpp"

// Plain text CRDT core: insert/delete/undo/redo + diff, without any format support.
// Rich text support is added by the derived RichTextCRDT (see richtextcrdt.hpp), which
// overrides the protected virtual hooks below to handle RangeFormat operations.
template <typename CharT = char>
class TextCRDT
{
private:
	uint32_t lamport_stamp;
	const ReplicaID local_id;
	const ReplicaID origin_id;

protected:
	OrderedSet<Replica, 4> replicas;
	PieceTree<4, CharT> piece_tree;
	RangeTree<4> deletions;

	// Text, paragraph heads and inline objects share placement and inheritance.
	template <typename T, typename... Args>
	bool insertContent(const ReplicaID &replica, uint32_t stamp, const Anchor &anchor, Args &&...args)
	{
		auto stored_anchor = toStored(anchor);
		if (stored_anchor.seg == nullptr)
			return false; // invalid anchor

		T *segment = storeOp<T>(replica, stamp, std::forward<Args>(args)...);
		if (segment == nullptr)
			return false; // duplicate operation

		segment->anchor = stored_anchor;
		piece_tree.insert(segment);
		return true;
	}

	// hooks for the derived rich-text class to process RangeFormat operations
	virtual bool applyFormatOp(const Operation &op)
	{
		(void)op;
		return false;
	}
	virtual std::unique_ptr<Operation> exportFormatOp(const StoredRangeOp &) const
	{
		return nullptr;
	}
	virtual void redoRangeFormat(StoredRangeOp *op)
	{
		(void)op;
		assert(false && "format operation is not supported");
	}
	virtual void undoRangeFormat(StoredRangeOp *op)
	{
		(void)op;
		assert(false && "format operation is not supported");
	}

	// plain text only supports plain text insertion; paragraph head / inline object
	// insertion is handled by the derived rich-text class.
	virtual bool applyObjectInsertOp(const Operation &op)
	{
		(void)op;
		return false;
	}

public:
	using Iterator = typename PieceTree<4, CharT>::Iterator;
	using String = std::basic_string<CharT>;

	TextCRDT(const ReplicaID &origin = {})
		: lamport_stamp(0),
		  local_id(generateReplicaID()),
		  origin_id(origin.is_nil() ? local_id : origin),
		  piece_tree(storeOp<Segment<CharT>>(ReplicaID(), 1, String(1, CharT(0)))) // EOF
	{
	}
	TextCRDT(const TextCRDT &) = delete;
	TextCRDT &operator=(const TextCRDT &) = delete;
	TextCRDT(TextCRDT &&) = default;
	TextCRDT &operator=(TextCRDT &&) = delete;

	virtual ~TextCRDT() = default;

	// TODO: remove this function
	static TextCRDT fork(const TextCRDT &other)
	{
		TextCRDT new_crdt(other.origin());
		new_crdt.apply(other.diff({}));
		return new_crdt;
	}

	const ReplicaID id() const
	{
		return local_id;
	}

	const ReplicaID origin() const
	{
		return origin_id;
	}

	uint32_t stamp() const
	{
		return lamport_stamp;
	}

	auto begin() const
	{
		return piece_tree.begin();
	}

	auto end() const
	{
		return piece_tree.end();
	}

	Iterator find(size_t offset) const
	{
		return piece_tree.upper_bound(offset);
	}

	auto size() const
	{
		return (--piece_tree.end()).position().visible;
	}

	String toString() const
	{
		String res;
		res.reserve(size());
		for (auto it = piece_tree.begin(), end_it = --piece_tree.end(); it != end_it; ++it)
		{
			// std::cout << std::string(it->data, it->len) << " " << it->isRemoved() << "\n";
			if (it->isRemoved())
				continue;
			res.append(it->data(), it->len);
		}
		return res;
	}

	Anchor anchor(size_t offset) const
	{
		Anchor anchor;
		if (offset == 0)
			return anchor;
		auto it = piece_tree.lower_bound(offset);
		if (it.isNull())
			return anchor;
		StoredContent *seg = it->seg;
		anchor.replica = seg->replica->id;
		anchor.stamp = seg->stamp;
		anchor.offset = static_cast<int32_t>(offset - it.position().visible + it->seg_offset);
		return anchor;
	}

	Anchor reversedAnchor(size_t offset) const
	{
		Anchor anchor;
		auto it = piece_tree.upper_bound(offset);
		if (it.isNull())
			return anchor;
		StoredContent *seg = it->seg;
		anchor.replica = seg->replica->id;
		anchor.stamp = seg->stamp;
		anchor.offset = static_cast<int32_t>(static_cast<int64_t>(offset) - it.position().visible + it->seg_offset - seg->size);
		return anchor;
	}

	// implement the [Fugue](https://arxiv.org/abs/2305.00583) algorithm to solve the interleaving problem.
	// brief of this algorithm: always attach the insertion to the newer piece at left/right.
	Anchor insertAnchor(size_t offset) const
	{
		auto it = piece_tree.upper_bound(offset);
		Anchor anchor;
		if (offset > 0 && offset == it.position().visible)
		{ // as begining of the piece
			StoredContent *seg_right = it->seg;
			auto it_before = it;
			--it_before;
			StoredContent *seg_left = it_before->seg;
			if (seg_left == seg_right || *seg_left < *seg_right)
			{ // right is newer
				anchor.replica = seg_right->replica->id;
				anchor.stamp = seg_right->stamp;
				anchor.offset = static_cast<int32_t>(it->seg_offset) - seg_right->size; // reversed anchor
			}
			else
			{ // left is newer
				anchor.replica = seg_left->replica->id;
				anchor.stamp = seg_left->stamp;
				anchor.offset = static_cast<int32_t>(it_before->seg_offset + it_before->len); // normal anchor
			}
		}
		else
		{ // when inside the piece, we prefer to insert before the character
			StoredContent *seg = it->seg;
			anchor.replica = seg->replica->id;
			anchor.stamp = seg->stamp;
			anchor.offset = static_cast<int32_t>(static_cast<int64_t>(offset) - it.position().visible + it->seg_offset - seg->size); // reversed anchor
		}
		return anchor;
	}

	size_t offset(const Anchor &anchor) const
	{
		StoredAnchor stored = toStored(anchor);
		if (stored.seg == nullptr)
			return String::npos;
		auto it = piece_tree.find(stored);
		if (it->isRemoved())
			return it.position().visible;
		// it.position().visible is the start of the piece, add the offset within the piece
		return it.position().visible + (stored.segOffset() - static_cast<int32_t>(it->seg_offset));
	}

	std::vector<OperationID> frontline() const
	{
		std::vector<OperationID> res;
		for (const auto &replica : replicas)
		{
			if (!replica.id.is_nil() && !replica.operations.empty())
				res.push_back({replica.id, replica.maxStamp()});
		}
		return res;
	}

	std::vector<std::unique_ptr<Operation>> diff(const std::vector<OperationID> &frontline) const
	{
		std::vector<std::unique_ptr<Operation>> res;
		for (const auto &replica : replicas)
		{
			uint32_t after_stamp = 1; // stamp 1 is the initial EOF segment
			for (const auto &opID : frontline)
			{
				if (opID.replica == replica.id)
				{
					after_stamp = std::max(after_stamp, opID.stamp);
					break;
				}
			}

			for (auto it = replica.operationsAfter(after_stamp); it != replica.operations.cend(); ++it)
			{
				const auto *stored = it->get();
				if (!stored)
					continue;

				switch (stored->type())
				{
				case OperationType::Insert:
				{
					const auto *content = static_cast<const StoredContent *>(stored);
					assert(content->anchor.seg != nullptr);
					const auto *parent = content->anchor.seg;
					Anchor anchor(parent->operationID(), content->anchor.offset);
					const auto *text_seg = static_cast<const Segment<CharT> *>(content);
					res.push_back(std::make_unique<Insertion<CharT>>(replica.id, stored->stamp, anchor, String(text_seg->data.get())));
					break;
				}
				case OperationType::ParagraphHead:
				{
					const auto *obj = static_cast<const StoredObject<CharT> *>(stored);
					assert(obj->anchor.seg != nullptr);
					const auto *parent = obj->anchor.seg;
					Anchor anchor(parent->operationID(), obj->anchor.offset);
					res.push_back(std::make_unique<ParagraphHeadInsert>(replica.id, stored->stamp, anchor));
					break;
				}
				case OperationType::InlineObject:
				{
					const auto *obj = static_cast<const StoredObject<CharT> *>(stored);
					assert(obj->anchor.seg != nullptr);
					const auto *parent = obj->anchor.seg;
					Anchor anchor(parent->operationID(), obj->anchor.offset);
					res.push_back(std::make_unique<InlineObjectInsert>(replica.id, stored->stamp, anchor, obj->id));
					break;
				}
				case OperationType::Delete:
				{
					const auto *del = static_cast<const StoredDeletion *>(stored);
					StoredAnchor left_anchor = del->left->anchor;
					StoredAnchor right_anchor = del->right->anchor;
					res.push_back(std::make_unique<Deletion>(replica.id, stored->stamp, left_anchor.toAnchor(), right_anchor.toAnchor()));
					break;
				}
				case OperationType::RangeFormat:
				{
					auto op = exportFormatOp(*static_cast<const StoredRangeOp *>(stored));
					if (op)
						res.push_back(std::move(op));
					break;
				}
				case OperationType::Undo:
				{
					const auto *undo = static_cast<const StoredUndo *>(stored);
					res.push_back(std::make_unique<UndoOperation>(replica.id, stored->stamp, undo->target->operationID()));
					break;
				}
				case OperationType::Redo:
				{
					const auto *redo = static_cast<const StoredRedo *>(stored);
					res.push_back(std::make_unique<RedoOperation>(replica.id, stored->stamp, redo->target->operationID()));
					break;
				}
				default:
					break;
				}
			}
		}
		// Replica iteration order is unrelated to dependencies. Lamport order puts
		// insertions before ranges referencing them and targets before undo/redo.
		std::sort(res.begin(), res.end(), [](const auto &a, const auto &b)
		{
			if (a->stamp != b->stamp)
				return a->stamp < b->stamp;
			return a->replica < b->replica;
		});
		return res;
	}

	void apply(const std::vector<std::unique_ptr<Operation>> &ops)
	{
		for (const auto &op : ops)
		{
			apply(*op);
		}
	}

	bool apply(const Operation &op)
	{
		switch (op.type)
		{
		case OperationType::Insert:
			return insert(static_cast<const Insertion<CharT> &>(op));
		case OperationType::Delete:
			return del(static_cast<const Deletion &>(op));
		case OperationType::Undo:
			return undo(static_cast<const UndoOperation &>(op));
		case OperationType::Redo:
			return redo(static_cast<const RedoOperation &>(op));
		case OperationType::ParagraphHead:
		case OperationType::InlineObject:
			return applyObjectInsertOp(op);
		case OperationType::RangeFormat:
			return applyFormatOp(op);
		default:
			return false;
		}
	}

	bool insert(const Insertion<CharT> &op)
	{
		if (op.str.empty())
			return false; // no-op
		return insertContent<Segment<CharT>>(op.replica, op.stamp, op.anchor, op.str);
	}

	bool del(const Deletion &op)
	{
		if (!op.range.begin.isReversed() || op.range.end.isReversed() || op.range.end.isNull())
			return false; // deletions require closed boundaries
		auto begin = toStored(op.range.begin);
		auto end = toStored(op.range.end);
		if (begin.seg == nullptr || end.seg == nullptr)
			return false; // invalid anchor
		if (piece_tree.historyOffset(begin) >= piece_tree.historyOffset(end))
			return false; // empty or reversed range

		auto *stored_op = storeOp<StoredDeletion>(op.replica, op.stamp);
		if (!stored_op)
			return false; // duplicate operation

		auto [left_it, right_it] = deletions.apply(
			RangeTag(true, begin, stored_op), RangeTag(false, end, stored_op), piece_tree);
		stored_op->left = &*left_it;
		stored_op->right = &*right_it;

		redoDel(stored_op);
		return true;
	}

	// TODO: op is received from other replicas, do we need to transform it?
	// we need to ensure not undo/redo an undo/redo operation before send it to other replicas
	bool undo(const UndoOperation &op)
	{
		auto replica_it = replicas.find(op.target.replica);
		if (replica_it == replicas.end())
			return false;
		StoredOperation *target = replica_it->findOperation(op.target.stamp);
		if (!target)
			return false;
		if (target->type() == OperationType::Undo)
		{
			target = static_cast<StoredUndo *>(target)->target;
			return redo(RedoOperation(op.replica, op.stamp, OperationID{target->replica->id, target->stamp}));
		}
		if (target->type() == OperationType::Redo)
		{
			target = static_cast<StoredRedo *>(target)->target;
		}
		auto *undo_op = storeOp<StoredUndo>(op.replica, op.stamp, static_cast<UndoRedoableOp *>(target));
		if (!undo_op)
			return false;
		undoOp(undo_op);
		return true;
	}

	bool redo(const RedoOperation &op)
	{
		auto replica_it = replicas.find(op.target.replica);
		if (replica_it == replicas.end())
			return false;
		StoredOperation *target = replica_it->findOperation(op.target.stamp);
		if (!target)
			return false;
		if (target->type() == OperationType::Undo)
		{
			target = static_cast<StoredUndo *>(target)->target;
			return undo(UndoOperation(op.replica, op.stamp, OperationID{target->replica->id, target->stamp}));
		}
		if (target->type() == OperationType::Redo)
		{
			target = static_cast<StoredRedo *>(target)->target;
		}
		auto *redo_op = storeOp<StoredRedo>(op.replica, op.stamp, static_cast<UndoRedoableOp *>(target));
		if (!redo_op)
			return false;
		redoOp(redo_op);
		return true;
	}

protected:
	void redoOp(StoredRedo *op)
	{
		UndoRedoableOp *target = op->target;
		if (target->undoredo && *op < *target->undoredo)
			return; // LWW - last write wins
		if (!target->hasUndo())
		{
			target->undoredo = op; // Already active, but this redo supersedes older undos.
			return;
		}
		switch (target->type())
		{
		case OperationType::Insert:
		case OperationType::ParagraphHead:
		case OperationType::InlineObject:
			redoInsertion(static_cast<StoredContent *>(target));
			break;
		case OperationType::Delete:
			redoDel(static_cast<StoredDeletion *>(target));
			break;
		case OperationType::RangeFormat:
			redoRangeFormat(static_cast<StoredRangeOp *>(target));
			break;
		case OperationType::Undo:
		case OperationType::Redo:
			assert(false && "cannot redo an undo/redo operation directly");
			break;
		default:
			break;
		}
		target->undoredo = op;
	}

	void undoOp(StoredUndo *op)
	{
		UndoRedoableOp *target = op->target;
		if (target->undoredo && *op < *target->undoredo)
			return; // LWW - last write wins
		if (target->hasUndo())
		{
			target->undoredo = op; // Already undone, but this undo supersedes older redos.
			return;
		}
		switch (target->type())
		{
		case OperationType::Insert:
		case OperationType::ParagraphHead:
		case OperationType::InlineObject:
			undoInsertion(static_cast<StoredContent *>(target));
			break;
		case OperationType::Delete:
			undoDel(static_cast<StoredDeletion *>(target));
			break;
		case OperationType::RangeFormat:
			undoRangeFormat(static_cast<StoredRangeOp *>(target));
			break;
		case OperationType::Undo:
		case OperationType::Redo:
			assert(false && "cannot undo an undo/redo operation directly");
			break;
		default:
			break;
		}
		target->undoredo = op;
	}

	void redoDel(StoredDeletion *target)
	{
		assert(target->left->status == TagStatus::Undone && target->right->status == TagStatus::Undone);
		auto left_piece = piece_tree.find(target->left->anchor);
		auto right_piece = piece_tree.find(target->right->anchor);

		// Update tag->old for left and right boundary pieces by checking first and last pieces
		// inside the deletion. We do not check pieces outside the deletion range because it
		// needs to process the right closed anchor case.
		{
			auto piece_before = left_piece;
			target->left->old.setBad();
			auto op = piece_before->tombStone;
			assert(op == nullptr || op->right->old.isGood());
			if (op == nullptr)
				target->left->old = nullptr;
			else if (op->left->anchor != target->left->anchor)
			{
				if (*op < *target)
					target->left->old = op;
			}
			else if (op->left->old == nullptr || *op->left->old < *target)
			{
				assert(op->left->status == TagStatus::Active && "tombStone should be Active");
				target->left->old = op->left->old;
			}
		}
		{
			auto piece_after = right_piece;
			target->right->old.setBad();
			auto op = piece_after->tombStone;
			assert(op == nullptr || op->left->old.isGood());
			if (op == nullptr)
				target->right->old = nullptr;
			else if (op->right->anchor != target->right->anchor)
			{
				if (*op < *target)
					target->right->old = op;
			}
			else if (op->right->old == nullptr || *op->right->old < *target)
			{
				assert(op->right->status == TagStatus::Active && "tombStone should be Active");
				target->right->old = op->right->old;
			}
		}

		redoRangeOp(target, [](Piece<CharT> *piece, StoredRangeOp *op)
		{
			if (piece->tombStone == nullptr || *piece->tombStone < *op)
				piece->tombStone = static_cast<StoredRangeOp *>(op);
		});
		piece_tree.update(left_piece, right_piece);
	}

	void undoDel(StoredDeletion *target)
	{
		auto ops_covered = undoRangeOp(target, [target](Piece<CharT> *piece, StoredRangeOp *newest)
		{
			if (piece->tombStone == target)
				piece->tombStone = static_cast<StoredRangeOp *>(newest);
		});

		// the `old` tag is already updated in `undoRangeOp`, so directly call `redoRangeOp`
		for (auto ops : ops_covered)
		{
			redoRangeOp(ops, [](Piece<CharT> *piece, StoredRangeOp *op)
			{
				if (piece->tombStone == nullptr || *piece->tombStone < *op)
					piece->tombStone = static_cast<StoredRangeOp *>(op);
			});
		}

		auto left_piece = piece_tree.find(target->left->anchor);
		auto right_piece = piece_tree.find(target->right->anchor);
		piece_tree.update(left_piece, right_piece);
	}

	void redoInsertion(StoredContent *target)
	{
		if (target->undo_del != nullptr)
			undoDel(target->undo_del.get());
	}

	void undoInsertion(StoredContent *target)
	{
		if (target->undo_del == nullptr)
		{
			auto stored_op = new StoredDeletion();
			stored_op->replica = target->replica;
			stored_op->stamp = target->stamp;

			auto begin = StoredAnchor(target, -target->size);
			auto end = StoredAnchor(target, target->size);
			auto [left_it, right_it] = deletions.apply(
				RangeTag(true, begin, stored_op), RangeTag(false, end, stored_op), piece_tree);
			stored_op->left = &*left_it;
			stored_op->right = &*right_it;

			target->undo_del.reset(stored_op);
		}
		redoDel(target->undo_del.get());
	}

	template <typename UpdateFunc>
	void redoRangeOp(StoredRangeOp *stored_op, const UpdateFunc &updateFunc)
	{
		auto left_it = typename RangeTree<4>::Iterator(stored_op->left);
		auto right_it = typename RangeTree<4>::Iterator(stored_op->right);

		auto begin_piece = piece_tree.find(stored_op->left->anchor);
		auto end_piece = piece_tree.find(stored_op->right->anchor);
		if (!stored_op->right->anchor.isReversed())
		{ // for right closed anchor
			++end_piece;
		}
		for (; begin_piece != end_piece; ++begin_piece)
		{
			updateFunc(&*begin_piece, stored_op);
		}

		bool has_across = false;
		auto first_across = left_it;
		auto last_across = right_it;
		// find and update all acrossing tags
		auto it = left_it;
		for (++it; it != right_it; ++it)
		{
			RangeTag *tag = &*it;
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

	template <typename UpdateFunc>
	std::vector<StoredRangeOp *> undoRangeOp(StoredRangeOp *stored_op, const UpdateFunc &updateFunc)
	{
		auto left_it = RangeTree<4>::Iterator(stored_op->left);
		auto right_it = RangeTree<4>::Iterator(stored_op->right);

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
		auto begin_piece = piece_tree.find(stored_op->left->anchor);
		StoredAnchor last_closed_end;
		StoredRangeOp *newest = left_it->old;
		auto it = left_it;
		for (++it;; ++it)
		{
			// update piece tree
			if (it->anchor.isReversed())
			{
				for (; begin_piece->seg != it->anchor.seg || begin_piece->seg_offset != it->anchor.segOffset(); ++begin_piece)
				{
					updateFunc(&*begin_piece, newest);
				}
			}
			else
			{
				// Tags sharing a closed end still need processing, but share the same last piece.
				while (last_closed_end != it->anchor)
				{
					last_closed_end = StoredAnchor(begin_piece->seg,
						static_cast<int32_t>(begin_piece->seg_offset + begin_piece->len));
					updateFunc(&*begin_piece, newest);
					++begin_piece;
				}
			}
			if (it == right_it)
				break;
			// update tags
			RangeTag *tag = &*it;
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

		// covered ops must be done from newest to oldest, as redoing older op can affect the `old` tag
		std::sort(ops_covered.begin(), ops_covered.end(),
				  [](StoredRangeOp *a, StoredRangeOp *b)
		{
			return *b < *a;
		});
		return ops_covered;
	}

	Replica *getReplica(const ReplicaID &id)
	{
		auto it = replicas.find(id, [](const Replica &a, const ReplicaID &b)
		{
			return a.id < b;
		});
		if (it == replicas.end() || it->id != id)
			return &*replicas.insert(Replica{.id = id});
		return &*it;
	}

	StoredAnchor toStored(const Anchor &anchor) const
	{
		auto replica_it = replicas.find(anchor.replica);
		if (replica_it == replicas.end())
			return StoredAnchor();

		auto replica = replica_it;
		auto *seg_ptr = replica->findOperation(anchor.stamp);
		if (!seg_ptr || (seg_ptr->type() != OperationType::Insert &&
						 seg_ptr->type() != OperationType::ParagraphHead &&
						 seg_ptr->type() != OperationType::InlineObject))
			return StoredAnchor();

		StoredContent *seg = static_cast<StoredContent *>(seg_ptr);
		if (anchor.offset == 0 || seg->size < std::abs(anchor.offset))
			return StoredAnchor();

		return StoredAnchor(seg, anchor.offset);
	}

	template <typename T, typename... Args>
		requires std::is_base_of_v<StoredOperation, T>
	T *storeOp(ReplicaID replica_id, uint32_t stamp, Args &&...args)
	{
		return storeOp<T>(getReplica(replica_id), stamp, std::forward<Args>(args)...);
	}

	template <typename T, typename... Args>
		requires std::is_base_of_v<StoredOperation, T>
	T *storeOp(const Replica *replica, uint32_t stamp, Args &&...args)
	{
		if (stamp <= replica->maxStamp())
			return nullptr; // duplicate or out-of-order operation
		auto owned = std::make_unique<T>(std::forward<Args>(args)...);
		T *op = owned.get();
		op->replica = replica;
		op->stamp = stamp;
		replica->operations.push_back(std::move(owned));
		lamport_stamp = std::max(lamport_stamp, stamp) + 1;
		return op;
	}
};
