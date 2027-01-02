#pragma once

#include <cassert>
#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "crdt.hpp"
#include "taggedptr.hpp"

struct Replica;
struct StoredAnchor;
struct StoredOperation;
struct StoredContent;
struct StoredRangeOp;
struct StoredDeletion;

struct Replica
{
	ReplicaID id{};
	// Dense, stamp-ordered ownership; Lamport gaps do not allocate empty slots.
	mutable std::vector<std::unique_ptr<StoredOperation>> operations;

	uint32_t maxStamp() const;
	StoredOperation *findOperation(uint32_t stamp) const;
	auto operationsAfter(uint32_t stamp) const
		-> std::vector<std::unique_ptr<StoredOperation>>::const_iterator;

	bool operator<(const Replica &other) const
	{
		return id < other.id;
	}
	bool operator<(const ReplicaID &other) const
	{
		return id < other;
	}
	friend bool operator<(const ReplicaID &id, const Replica &replica)
	{
		return id < replica.id;
	}
};

struct StoredAnchor
{
	StoredContent *seg{nullptr};
	int32_t offset{0};

	StoredAnchor() = default;
	StoredAnchor(StoredContent *seg, int32_t offset)
		: seg(seg), offset(offset)
	{
		assert(seg != nullptr && offset != 0);
	}

	bool isNull() const
	{
		return offset == 0;
	}

	bool isReversed() const
	{
		return offset < 0;
	}

	bool operator==(const StoredAnchor &other) const
	{
		return seg == other.seg && offset == other.offset;
	}

	bool operator!=(const StoredAnchor &other) const
	{
		return seg != other.seg || offset != other.offset;
	}

	// return distance to segment start
	int32_t segOffset() const;
	Anchor toAnchor() const;
};

struct StoredOperation
{
	const Replica *replica{nullptr};
	uint32_t stamp{0};

	virtual ~StoredOperation() = default;

	virtual OperationType type() const = 0;

	bool operator<(const StoredOperation &other) const
	{
		if (stamp != other.stamp)
			return stamp < other.stamp;
		return replica->id < other.replica->id;
	}

	OperationID operationID() const
	{
		return OperationID{replica->id, stamp};
	}
};

inline uint32_t Replica::maxStamp() const
{
	return operations.empty() ? 0 : operations.back()->stamp;
}

inline StoredOperation *Replica::findOperation(uint32_t stamp) const
{
	auto it = std::lower_bound(operations.begin(), operations.end(), stamp,
		[](const auto &op, uint32_t value) { return op->stamp < value; });
	return it != operations.end() && (*it)->stamp == stamp ? it->get() : nullptr;
}

inline auto Replica::operationsAfter(uint32_t stamp) const
	-> std::vector<std::unique_ptr<StoredOperation>>::const_iterator
{
	return std::upper_bound(operations.cbegin(), operations.cend(), stamp,
		[](uint32_t value, const auto &op) { return value < op->stamp; });
}

struct UndoRedoableOp : public StoredOperation
{
	StoredOperation *undoredo{nullptr}; // newest undo/redo operation

	bool hasUndo() const
	{
		if (undoredo == nullptr)
			return false;
		return undoredo->type() == OperationType::Undo;
	}
};

// Undo/redo operations can not be undone/redone again, undo/redo of them
// will be transformed to undo/redo of their target operations.
struct StoredUndo : public StoredOperation
{
	UndoRedoableOp *target;

	StoredUndo(UndoRedoableOp *target)
		: StoredOperation(), target(target) {}

	OperationType type() const override
	{
		return OperationType::Undo;
	}
};

struct StoredRedo : public StoredOperation
{
	UndoRedoableOp *target;

	StoredRedo(UndoRedoableOp *target)
		: StoredOperation(), target(target) {}

	OperationType type() const override
	{
		return OperationType::Redo;
	}
};

// inline shapes and tables are also StoredContents, but has a size of 1
// the derived classes must have a size >= 1
struct StoredContent : public UndoRedoableOp
{
	StoredAnchor anchor;
	int32_t size;
	mutable std::vector<StoredContent *> child;				   // as segments are usually small, vector is faster
	mutable std::unique_ptr<StoredDeletion> undo_del{nullptr}; // when insertion is undone, it needs an extra deletion

	OperationType type() const override
	{
		return OperationType::Insert;
	}

	// whether the content is an inline object (image/shape) instead of plain text
	virtual bool isObject() const
	{
		return false;
	}

	auto insertContent(StoredContent *content)
	{ // TODO: we can change it to std::find if segment is small
		auto it = std::lower_bound(
			child.begin(), child.end(), content,
			[](const StoredContent *a, const StoredContent *b)
		{
			if (a->anchor.segOffset() != b->anchor.segOffset())
				return a->anchor.segOffset() < b->anchor.segOffset();
			if (a->anchor.offset != b->anchor.offset) // reversed vs normal, normal goes first
				return a->anchor.offset > b->anchor.offset;
			if (a->anchor.offset > 0)
				return *a < *b; // normal: earlier goes first
			else
				return *b < *a; // reversed: later goes first
		});
		return child.insert(it, content);
	}
};

inline Anchor StoredAnchor::toAnchor() const
{
	Anchor anchor;
	anchor.replica = seg->replica->id;
	anchor.stamp = seg->stamp;
	anchor.offset = offset;
	return anchor;
}

inline int32_t StoredAnchor::segOffset() const
{
	return offset < 0 ? seg->size + offset : offset;
}

enum class TagStatus : uint8_t
{
	Active,
	Undone, // transient while inserting or removing a pair of tags
	UnUsed,
};

struct RangeTag
{
	bool is_left{true};
	TagStatus status{TagStatus::Undone};
	StoredRangeOp *cur{nullptr};
	StatedPtr<StoredRangeOp> old{}; // bad status for unused, nullptr for initial status
	StoredRangeOp *winner{nullptr}; // winning range operation immediately after this tag

	RangeTag(bool is_left, StoredRangeOp *cur) : is_left(is_left), cur(cur) {}
	const StoredAnchor &anchor() const;
};

struct StoredRangeOp : public UndoRedoableOp
{
	// Anchors survive undo for export and redo. Only indexed operations have tags.
	StoredAnchor begin, end;
	RangeTag *left{nullptr};
	RangeTag *right{nullptr};

	OperationType type() const override
	{
		return OperationType::RangeFormat;
	}

	virtual int styleType() const = 0;
};

inline const StoredAnchor &RangeTag::anchor() const
{
	return is_left ? cur->begin : cur->end;
}

struct StoredDeletion : public StoredRangeOp
{
	OperationType type() const override
	{
		return OperationType::Delete;
	}

	int styleType() const override
	{
		return 0;
	}
};

template <typename T>
struct StoredFormat : public StoredRangeOp
{
	StyleKey key;
	std::optional<T> value;

	StoredFormat(StyleKey key, std::optional<T> value)
		: StoredRangeOp(), key(key), value(std::move(value)) {}

	int styleType() const override
	{
		return key;
	}
};

// format of a paragraph, such as heading, list
template <typename T>
struct ParaFormat : public UndoRedoableOp
{
	StoredAnchor anchor;
	int key;
	T value;
};