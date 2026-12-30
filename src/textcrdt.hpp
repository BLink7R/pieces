#pragma once

#include <algorithm>
#include <cstddef>
#include <map>
#include <tuple>
#include <type_traits>

#include "piecetree.hpp"
#include "rangetree.hpp"
#include "taggedptr.hpp"
#include "viewpatch.hpp"

// Plain text operations and shared history management.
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

	// All inserted content shares placement and deletion inheritance.
	template <typename T, typename... Args>
	bool insertContent(const ReplicaID &replica, uint32_t stamp, const Anchor &anchor, ViewPatch *patch, Args &&...args)
	{
		auto stored_anchor = toStored(anchor);
		if (stored_anchor.seg == nullptr)
			return false; // invalid anchor

		T *segment = storeOp<T>(replica, stamp, std::forward<Args>(args)...);
		if (segment == nullptr)
			return false; // duplicate operation

		segment->anchor = stored_anchor;
		auto it = piece_tree.insert(segment);
		if (patch && !it->isRemoved())
			patch->splice(it.position().visible, 0, it->len);
		return true;
	}

	virtual std::unique_ptr<Operation> exportOp(const StoredOperation &op) const
	{
		const auto &id = op.replica->id;
		switch (op.type())
		{
		case OperationType::Insert:
		{
			const auto &segment = static_cast<const Segment<CharT> &>(op);
			return std::make_unique<Insertion<CharT>>(id, op.stamp, segment.anchor.toAnchor(),
													  String(segment.data.get(), segment.size));
		}
		case OperationType::Delete:
		{
			const auto &del = static_cast<const StoredDeletion &>(op);
			return std::make_unique<Deletion>(id, op.stamp, del.left->anchor.toAnchor(), del.right->anchor.toAnchor());
		}
		case OperationType::Undo:
			return std::make_unique<UndoOperation>(id, op.stamp, static_cast<const StoredUndo &>(op).target->operationID());
		case OperationType::Redo:
			return std::make_unique<RedoOperation>(id, op.stamp, static_cast<const StoredRedo &>(op).target->operationID());
		default:
			return nullptr;
		}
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
		return piece_tree.visibleOffset(stored);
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
				if (!*it)
					continue;
				if (auto op = exportOp(**it))
					res.push_back(std::move(op));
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

	void apply(const std::vector<std::unique_ptr<Operation>> &ops, ViewPatch *patch = nullptr)
	{
		for (const auto &op : ops)
		{
			apply(*op, patch);
		}
	}

	virtual bool apply(const Operation &op, ViewPatch *patch = nullptr)
	{
		switch (op.type)
		{
		case OperationType::Insert:
			return insert(static_cast<const Insertion<CharT> &>(op), patch);
		case OperationType::Delete:
			return del(static_cast<const Deletion &>(op), patch);
		case OperationType::Undo:
			return undo(static_cast<const UndoOperation &>(op), patch);
		case OperationType::Redo:
			return redo(static_cast<const RedoOperation &>(op), patch);
		default:
			return false;
		}
	}

	bool insert(const Insertion<CharT> &op, ViewPatch *patch = nullptr)
	{
		if (op.str.empty())
			return false; // no-op
		return insertContent<Segment<CharT>>(op.replica, op.stamp, op.anchor, patch, op.str);
	}

	bool del(const Deletion &op, ViewPatch *patch = nullptr)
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

		addDeletionTags(stored_op, begin, end);

		redoDel(stored_op, patch);
		return true;
	}

	// TODO: op is received from other replicas, do we need to transform it?
	// we need to ensure not undo/redo an undo/redo operation before send it to other replicas
	bool undo(const UndoOperation &op, ViewPatch *patch = nullptr)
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
			return redo(RedoOperation(op.replica, op.stamp, OperationID{target->replica->id, target->stamp}), patch);
		}
		if (target->type() == OperationType::Redo)
		{
			target = static_cast<StoredRedo *>(target)->target;
		}
		auto *undo_op = storeOp<StoredUndo>(op.replica, op.stamp, static_cast<UndoRedoableOp *>(target));
		if (!undo_op)
			return false;
		applyHistory(undo_op, patch);
		return true;
	}

	bool redo(const RedoOperation &op, ViewPatch *patch = nullptr)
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
			return undo(UndoOperation(op.replica, op.stamp, OperationID{target->replica->id, target->stamp}), patch);
		}
		if (target->type() == OperationType::Redo)
		{
			target = static_cast<StoredRedo *>(target)->target;
		}
		auto *redo_op = storeOp<StoredRedo>(op.replica, op.stamp, static_cast<UndoRedoableOp *>(target));
		if (!redo_op)
			return false;
		applyHistory(redo_op, patch);
		return true;
	}

protected:
	// Only a newer history operation can change the target's state. Even a
	// redundant undo/redo supersedes older operations that arrive later.
	template <typename HistoryOp>
	void applyHistory(HistoryOp *op, ViewPatch *patch)
	{
		auto *target = op->target;
		if (target->undoredo && *op < *target->undoredo)
			return;
		if constexpr (std::is_same_v<HistoryOp, StoredUndo>)
		{
			if (!target->hasUndo())
				undoOp(target, patch);
		}
		else
		{
			if (target->hasUndo())
				redoOp(target, patch);
		}
		target->undoredo = op;
	}

	virtual void redoOp(UndoRedoableOp *target, ViewPatch *patch)
	{
		switch (target->type())
		{
		case OperationType::Insert:
			redoInsertion(static_cast<StoredContent *>(target), patch);
			break;
		case OperationType::Delete:
			redoDel(static_cast<StoredDeletion *>(target), patch);
			break;
		default:
			assert(false && "unsupported redo target");
		}
	}

	virtual void undoOp(UndoRedoableOp *target, ViewPatch *patch)
	{
		switch (target->type())
		{
		case OperationType::Insert:
			undoInsertion(static_cast<StoredContent *>(target), patch);
			break;
		case OperationType::Delete:
			undoDel(static_cast<StoredDeletion *>(target), patch);
			break;
		default:
			assert(false && "unsupported undo target");
		}
	}

	// Deletion tags are aligned with piece boundaries. The skyline scan gives
	// us a fallback for each span, including spans ending at a closed anchor.
	struct DeletionUpdater
	{
		Iterator piece;
		StoredDeletion *target;
		ViewPatch *patch;
		size_t offset;
		StoredAnchor last_closed_end{};
		struct Candidate
		{
			Piece<CharT> *piece;
			size_t offset;
		};
		std::vector<Candidate> restored;

		DeletionUpdater(Iterator left, StoredDeletion *target, ViewPatch *patch)
			: piece(left), target(target), patch(patch), offset(patch ? left.position().visible : 0) {}

		void operator()(const StoredAnchor &end, StoredRangeOp *fallback)
		{
			while (end.isReversed() ? piece->seg != end.seg || piece->seg_offset != end.segOffset()
									: last_closed_end != end)
			{
				// Leaf keys still describe the pre-edit view until piece_tree.update().
				const bool hidden = patch && piece.key().visible == 0;
				if (patch && !hidden)
					offset += piece->len;
				if (piece->tombStone == target)
				{
					piece->tombStone = fallback;
					if (hidden && !piece->isRemoved())
						restored.push_back({&*piece, offset});
				}
				if (!end.isReversed())
					last_closed_end = StoredAnchor(piece->seg, static_cast<int32_t>(piece->seg_offset + piece->len));
				++piece;
			}
		}

		// Reactivation only changes tombstones, so candidate addresses stay valid.
		void finish()
		{
			size_t inserted = 0;
			for (const auto &item : restored)
				if (!item.piece->isRemoved())
				{
					patch->splice(item.offset + inserted, 0, item.piece->len);
					inserted += item.piece->len;
				}
		}
	};

	static void updateTombStones(StoredRangeOp *op, Iterator it, Iterator right, ViewPatch *patch)
	{
		size_t offset = patch ? it.position().visible : 0;
		for (;; ++it)
		{
			const bool visible = patch && it.key().visible != 0;
			if (!it->tombStone || *it->tombStone < *op)
				it->tombStone = op;
			if (visible)
			{
				if (it->isRemoved())
					patch->splice(offset, it->len, 0);
				else
					offset += it->len;
			}
			if (it == right)
				break;
		}
	}

	// Both explicit deletions and undoing an insertion need whole-piece tombstones.
	void addDeletionTags(StoredDeletion *op, const StoredAnchor &begin, const StoredAnchor &end)
	{
		const auto left_offset = piece_tree.splitAt(begin);
		const auto right_offset = piece_tree.splitAt(end);
		auto [left_it, right_it] = deletions.apply(
			RangeTag(true, begin, op), RangeTag(false, end, op), piece_tree, left_offset, right_offset);
		op->left = &*left_it;
		op->right = &*right_it;
	}

	void redoDel(StoredDeletion *target, ViewPatch *patch)
	{
		assert(target->left->status == TagStatus::Undone && target->right->status == TagStatus::Undone);
		auto left = piece_tree.find(target->left->anchor);
		auto right = piece_tree.find(target->right->anchor);
		deletions.seedOld(target->left, left->tombStone);
		deletions.seedOld(target->right, right->tombStone);
		updateTombStones(target, left, right, patch);
		deletions.redoRangeOp(target);
		piece_tree.update(left, right);
	}

	void undoDel(StoredDeletion *target, ViewPatch *patch)
	{
		auto left = piece_tree.find(target->left->anchor);
		auto right = piece_tree.find(target->right->anchor);
		DeletionUpdater updater(left, target, patch);
		for (auto *op : deletions.undoRangeOp(target, updater))
		{
			// The skyline scan already seeded old. Do not publish temporary restorations.
			updateTombStones(op, piece_tree.find(op->left->anchor), piece_tree.find(op->right->anchor), nullptr);
			deletions.redoRangeOp(op);
		}
		updater.finish();
		piece_tree.update(left, right);
	}

	void redoInsertion(StoredContent *target, ViewPatch *patch)
	{
		if (target->undo_del != nullptr)
			undoDel(target->undo_del.get(), patch);
	}

	void undoInsertion(StoredContent *target, ViewPatch *patch)
	{
		if (target->undo_del == nullptr)
		{
			auto stored_op = new StoredDeletion();
			stored_op->replica = target->replica;
			stored_op->stamp = target->stamp;

			auto begin = StoredAnchor(target, -target->size);
			auto end = StoredAnchor(target, target->size);
			addDeletionTags(stored_op, begin, end);

			target->undo_del.reset(stored_op);
		}
		redoDel(target->undo_del.get(), patch);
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

		auto *op = replica_it->findOperation(anchor.stamp);
		if (!op)
			return StoredAnchor();
		auto *seg = op->type() == OperationType::Insert
						? static_cast<StoredContent *>(op)
						: dynamic_cast<StoredContent *>(op);
		if (!seg || anchor.offset == 0 || anchor.offset < -seg->size || anchor.offset > seg->size)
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
