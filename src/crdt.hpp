#pragma once

#include <cstdint>
#include <string>
#include <utility>


#include <stduuid/uuid.h>

// guid
using ReplicaID = uuids::uuid;

inline ReplicaID generateReplicaID()
{
	static thread_local std::mt19937 generator(std::random_device{}());
	return uuids::uuid_random_generator(generator)();
}

struct OperationID
{
	ReplicaID replica{};
	uint32_t stamp{0};

	bool operator<(const OperationID &other) const
	{
		if (replica != other.replica)
			return replica < other.replica;
		return stamp < other.stamp;
	}

	bool operator!=(const OperationID &other) const
	{
		return replica != other.replica || stamp != other.stamp;
	}
};

enum class OperationType : uint8_t
{
	Insert,
	Delete,
	Undo,
	Redo,
};

struct Operation
{
	ReplicaID replica;
	uint32_t stamp;
	OperationType type;

	virtual ~Operation() = default;
	Operation() = default;
	Operation(const ReplicaID &replica, uint32_t stamp, OperationType type)
		: replica(replica), stamp(stamp), type(type) {}
};

// Anchor has 2 types: after a character (normal), before a character (reversed).
// This is represented by the sign of offset:
// 	offset > 0 - after the character at offset
// 	offset < 0 - before the character at backward |offset|
// For example: "abc"
// offset = 1 -> a]bc (after 'a')
// offset = -1 -> ab[c (before 'c')
// offset = 0 is invalid, so it requires that all segments are non-empty.
struct Anchor
{
	ReplicaID replica{};
	uint32_t stamp{0};
	int32_t offset{0};

	Anchor(ReplicaID replica = {}, uint32_t stamp = 0, int32_t offset = 0)
		: replica(replica), stamp(stamp), offset(offset) {}

	Anchor(OperationID opID, int32_t offset)
		: replica(opID.replica), stamp(opID.stamp), offset(offset) {}

	bool operator==(const Anchor &other) const
	{
		return replica == other.replica && stamp == other.stamp && offset == other.offset;
	}

	bool isNull() const
	{
		return offset == 0;
	}

	bool isReversed() const
	{
		return offset < 0;
	}
};

// Use ClosedRange for deletion operations so that text inserted later at either
// boundary remains outside the deleted range. The start uses a reversed anchor
// (before a character), and the end uses a normal anchor (after a character),
// preventing the deletion from extending to new content at either boundary.
// new right tag───┐  ┌─────new left tag
// old right tag──┐│  │┌────old left tag
//   (prev piece] ││12││ [next piece)
//  ─────────────────────────────────────────── covered old range op
//  insert pos:     ││
//         1:normal─┘└─2:reversed
struct ClosedRange
{
	Anchor begin; // reversed anchor
	Anchor end;	  // normal anchor

	ClosedRange() = default;
	ClosedRange(const Anchor &begin, const Anchor &end)
		: begin(begin), end(end) {}
};

// insertion of plain text
template <typename CharT = char>
struct Insertion : public Operation
{
	Anchor anchor;
	std::basic_string<CharT> str;

	Insertion() = default;
	Insertion(const ReplicaID &replica, uint32_t stamp, const Anchor &anchor, std::basic_string<CharT> text)
		: Operation(replica, stamp, OperationType::Insert), anchor(anchor), str(std::move(text)) {}
};

struct Deletion : public Operation
{
	ClosedRange range;

	Deletion() = default;
	Deletion(const ReplicaID &replica, uint32_t stamp, const Anchor &begin, const Anchor &end)
		: Operation(replica, stamp, OperationType::Delete), range(begin, end) {}
	Deletion(const ReplicaID &replica, uint32_t stamp, const ClosedRange &range)
		: Operation(replica, stamp, OperationType::Delete), range(range) {}
};

// one replica can only undo/redo its operation, so only one stamp is needed.
struct UndoOperation : public Operation
{
	OperationID target;

	UndoOperation() = default;
	UndoOperation(const ReplicaID &replica, uint32_t stamp, const OperationID &target)
		: Operation(replica, stamp, OperationType::Undo), target(target) {}
};

struct RedoOperation : public Operation
{
	OperationID target;

	RedoOperation() = default;
	RedoOperation(const ReplicaID &replica, uint32_t stamp, const OperationID &target)
		: Operation(replica, stamp, OperationType::Redo), target(target) {}
};
