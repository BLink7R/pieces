#pragma once

#include <string>
#include <utility>

#include <limits>
#include <stack>
#include <vector>

#include "richtextcrdt.hpp"
#include "textcrdt.hpp"

// TODO: check index is valid
template <typename CharT = char>
class PlainText : public TextNotifications
{
private:
	TextCRDT<CharT> doc;
	std::stack<uint32_t> undo_stack;
	std::stack<uint32_t> redo_stack;

public:
	using Iterator = TextCRDT<CharT>::Iterator;
	using String = std::basic_string<CharT>;

	PlainText() = default;
	PlainText(const ReplicaID &rid)
		: doc(rid) {}

	// basic information
	size_t size() const;
	// size_t rowSize() const;
	bool empty() const;

	// export
	String toString() const;
	String slice(size_t begin, size_t end) const;
	String slice(const Anchor &begin, const Anchor &end) const;

	// iterate
	// Iterator begin();
	// Iterator end();
	// Iterator find(size_t pos);
	// Iterator find(const Anchor &anchor);
	// Iterator find(size_t row, size_t column);

	// edit, return operation stamp
	size_t insert(size_t offset, const String &text);
	// size_t insert(size_t row, size_t column, const String &text);
	size_t insert(const Anchor &anchor, const String &text);
	size_t del(size_t begin, size_t end);
	// size_t del(size_t row_begin, size_t column_begin, size_t row_end, size_t column_end);
	size_t del(const ClosedRange &range);

	// index conversion
	OpenedRange toOpenedRange(size_t begin, size_t end) const;
	ClosedRange toClosedRange(size_t begin, size_t end) const;
	Anchor toAnchor(size_t offset) const;
	// Anchor toAnchor(size_t row, size_t column) const;
	// size_t toOffset(size_t row, size_t column) const;
	size_t toOffset(const Anchor &anchor) const;

	// undo/redo, only undo/redo local user's operations
	// the operation created WONT be recorded in undo/redo stack
	void beginGroup();
	void endGroup();
	bool canUndo() const;
	bool canRedo() const;
	void undo();
	void redo();

	// undo/redo specific operation, other user's operations included
	// the operation created WILL be recorded in undo/redo stack
	size_t undoSpecific(OperationID opID);
	size_t redoSpecific(OperationID opID);

	// remote operations
	ReplicaID replicaID() const;
	ReplicaID origin() const;
	bool apply(const Operation &op); // applyed operation won't be recorded in undo/redo stack
	void apply(const std::vector<std::unique_ptr<Operation>> &ops);
	std::vector<OperationID> frontline();
	std::vector<std::unique_ptr<Operation>> diff(const std::vector<OperationID> &frontline = {}); // return operations ahead of the given frontline
};

template <typename Value, typename CharT = char>
class RichText : public TextNotifications
{
private:
	RichTextCRDT<Value, CharT> doc;
	std::stack<uint32_t> undo_stack;
	std::stack<uint32_t> redo_stack;

	static constexpr uint32_t kGroupStart = std::numeric_limits<uint32_t>::max();
	static constexpr uint32_t kGroupEnd = std::numeric_limits<uint32_t>::max() - 1;

public:
	using Iterator = RichTextCRDT<Value, CharT>::Iterator;
	using String = std::basic_string<CharT>;

	RichText() = default;
	RichText(const ReplicaID &rid)
		: doc(rid) {}

	// basic information
	size_t size() const;
	bool empty() const;

	// export
	String toString() const;
	String slice(size_t begin, size_t end) const;
	String slice(const Anchor &begin, const Anchor &end) const;

	// iterate
	// Iterator begin();
	// Iterator end();
	// Iterator find(size_t pos);
	// Iterator find(const Anchor &anchor);

	// edit, return operation stamp
	size_t insert(size_t offset, const String &text);
	size_t insert(const Anchor &anchor, const String &text);
	size_t insertObject(size_t offset, const std::string &object_id);
	size_t insertObject(const Anchor &anchor, const std::string &object_id);
	size_t insertParagraphHead(size_t offset);
	size_t insertParagraphHead(const Anchor &anchor);
	size_t del(size_t begin, size_t end);
	size_t del(const ClosedRange &range);
	template <typename RangeType = OpenedRange>
	size_t format(StyleKey key, size_t begin, size_t end, const Value &value);
	size_t format(StyleKey key, const FormatRange &range, const Value &value);
	template <typename RangeType = OpenedRange>
	size_t clearStyle(StyleKey key, size_t begin, size_t end);
	size_t clearStyle(StyleKey key, const FormatRange &range);

	// Snapshot of the explicit value; nullopt means absent or explicitly cleared.
	// Defaults and inheritance are resolved by the caller.
	std::optional<Value> explicitStyle(StyleKey key, size_t offset) const;

	// index conversion
	OpenedRange toOpenedRange(size_t begin, size_t end) const;
	ClosedRange toClosedRange(size_t begin, size_t end) const;
	Anchor toAnchor(size_t offset) const;
	size_t toOffset(const Anchor &anchor) const;

	// undo/redo, only undo/redo local user's operations
	// the operation created WONT be recorded in undo/redo stack
	void beginGroup();
	void endGroup();
	bool canUndo() const;
	bool canRedo() const;
	void undo();
	void redo();

	// undo/redo specific operation, other user's operations included
	// the operation created WILL be recorded in undo/redo stack
	size_t undoSpecific(OperationID opID);
	size_t redoSpecific(OperationID opID);

	// remote operations
	ReplicaID replicaID() const;
	ReplicaID origin() const;
	bool apply(const Operation &op); // applied operation won't be recorded in undo/redo stack
	void apply(const std::vector<std::unique_ptr<Operation>> &ops);
	std::vector<OperationID> frontline();
	std::vector<std::unique_ptr<Operation>> diff(const std::vector<OperationID> &frontline = {}); // return operations ahead of the given frontline
};

// ===== RichText implementation =====

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::size() const
{
	return doc.size();
}

template <typename Value, typename CharT>
bool RichText<Value, CharT>::empty() const
{
	return doc.size() == 0;
}

template <typename Value, typename CharT>
typename RichText<Value, CharT>::String RichText<Value, CharT>::toString() const
{
	return doc.toString();
}

template <typename Value, typename CharT>
typename RichText<Value, CharT>::String RichText<Value, CharT>::slice(size_t begin, size_t end) const
{
	String s = doc.toString();
	if (begin >= s.size())
		return String();
	if (end > s.size())
		end = s.size();
	return s.substr(begin, end - begin);
}

template <typename Value, typename CharT>
typename RichText<Value, CharT>::String RichText<Value, CharT>::slice(const Anchor &begin, const Anchor &end) const
{
	size_t b = toOffset(begin);
	size_t e = toOffset(end);
	if (b > e)
		return String();
	return slice(b, e);
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::insert(size_t offset, const String &text)
{
	Anchor anchor_val = doc.insertAnchor(offset);
	return insert(anchor_val, text);
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::insert(const Anchor &anchor, const String &text)
{
	Insertion<CharT> op(doc.id(), doc.stamp(), anchor, text);
	if (!applyLocal(doc, op))
		return 0;
	undo_stack.push(op.stamp);
	redo_stack = {};
	notify();
	return op.stamp;
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::insertObject(size_t offset, const std::string &object_id)
{
	Anchor anchor_val = doc.insertAnchor(offset);
	return insertObject(anchor_val, object_id);
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::insertObject(const Anchor &anchor, const std::string &object_id)
{
	InlineObjectInsert op(doc.id(), doc.stamp(), anchor, object_id);
	if (!applyLocal(doc, op))
		return 0;
	undo_stack.push(op.stamp);
	redo_stack = {};
	notify();
	return op.stamp;
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::insertParagraphHead(size_t offset)
{
	Anchor anchor_val = doc.insertAnchor(offset);
	return insertParagraphHead(anchor_val);
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::insertParagraphHead(const Anchor &anchor)
{
	ParagraphHeadInsert op(doc.id(), doc.stamp(), anchor);
	if (!applyLocal(doc, op))
		return 0;
	undo_stack.push(op.stamp);
	redo_stack = {};
	notify();
	return op.stamp;
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::del(size_t begin, size_t end)
{
	return del(toClosedRange(begin, end));
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::del(const ClosedRange &range)
{
	Deletion op(doc.id(), doc.stamp(), range.begin, range.end);
	if (!applyLocal(doc, op))
		return 0;
	undo_stack.push(op.stamp);
	redo_stack = {};
	notify();
	return op.stamp;
}

template <typename Value, typename CharT>
template <typename RangeType>
size_t RichText<Value, CharT>::format(StyleKey key, size_t begin, size_t end, const Value &value)
{
	static_assert(std::is_same_v<RangeType, OpenedRange>, "Style ranges must be opened");
	if (begin >= end || end > size())
		return 0;
	return format(key, toOpenedRange(begin, end), value);
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::format(StyleKey key, const FormatRange &range, const Value &value)
{
	Formatting<Value> op(doc.id(), doc.stamp(), key, range, value);
	if (!applyLocal(doc, op))
		return 0;
	undo_stack.push(op.stamp);
	redo_stack = {};
	notify();
	return op.stamp;
}

template <typename Value, typename CharT>
template <typename RangeType>
size_t RichText<Value, CharT>::clearStyle(StyleKey key, size_t begin, size_t end)
{
	static_assert(std::is_same_v<RangeType, OpenedRange>, "Style ranges must be opened");
	if (begin >= end || end > size())
		return 0;
	return clearStyle(key, toOpenedRange(begin, end));
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::clearStyle(StyleKey key, const FormatRange &range)
{
	Formatting<Value> op(doc.id(), doc.stamp(), key, range, std::nullopt);
	if (!applyLocal(doc, op))
		return 0;
	undo_stack.push(op.stamp);
	redo_stack = {};
	notify();
	return op.stamp;
}

template <typename Value, typename CharT>
std::optional<Value> RichText<Value, CharT>::explicitStyle(StyleKey key, size_t offset) const
{
	return doc.explicitStyle(key, offset);
}

template <typename Value, typename CharT>
OpenedRange RichText<Value, CharT>::toOpenedRange(size_t begin, size_t end) const
{
	Anchor anchorBegin = doc.reversedAnchor(begin);
	Anchor anchorEnd = doc.reversedAnchor(end);
	return OpenedRange(anchorBegin, anchorEnd);
}

template <typename Value, typename CharT>
ClosedRange RichText<Value, CharT>::toClosedRange(size_t begin, size_t end) const
{
	Anchor anchorBegin = doc.reversedAnchor(begin);
	Anchor anchorEnd = doc.anchor(end);
	return ClosedRange(anchorBegin, anchorEnd);
}

template <typename Value, typename CharT>
Anchor RichText<Value, CharT>::toAnchor(size_t offset) const
{
	return doc.insertAnchor(offset);
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::toOffset(const Anchor &anchor) const
{
	return doc.offset(anchor);
}

template <typename Value, typename CharT>
void RichText<Value, CharT>::beginGroup()
{
	beginBatch();
	undo_stack.push(kGroupStart);
}

template <typename Value, typename CharT>
void RichText<Value, CharT>::endGroup()
{
	undo_stack.push(kGroupEnd);
	endBatch();
}

template <typename Value, typename CharT>
bool RichText<Value, CharT>::canUndo() const
{
	return !undo_stack.empty();
}

template <typename Value, typename CharT>
bool RichText<Value, CharT>::canRedo() const
{
	return !redo_stack.empty();
}

template <typename Value, typename CharT>
void RichText<Value, CharT>::undo()
{
	if (undo_stack.empty())
		return;

	uint32_t target = undo_stack.top();
	undo_stack.pop();

	if (target == kGroupEnd)
	{
		redo_stack.push(kGroupEnd);
		int balance = 1;
		while (balance > 0 && !undo_stack.empty())
		{
			uint32_t item = undo_stack.top();
			undo_stack.pop();

			if (item == kGroupEnd)
			{
				balance++;
				redo_stack.push(item);
			}
			else if (item == kGroupStart)
			{
				balance--;
				redo_stack.push(item);
			}
			else
			{
				UndoOperation op(doc.id(), doc.stamp(), OperationID{doc.id(), item});
				applyLocal(doc, op);
				redo_stack.push(item);
			}
		}
	}
	else if (target == kGroupStart)
	{
		// Just move start marker to redo stack
		redo_stack.push(target);
	}
	else
	{
		UndoOperation op(doc.id(), doc.stamp(), OperationID{doc.id(), target});
		if (applyLocal(doc, op))
			redo_stack.push(target);
	}
	notify();
}

template <typename Value, typename CharT>
void RichText<Value, CharT>::redo()
{
	if (redo_stack.empty())
		return;

	uint32_t target = redo_stack.top();
	redo_stack.pop();

	if (target == kGroupStart)
	{
		undo_stack.push(kGroupStart);
		int balance = 1;
		while (balance > 0 && !redo_stack.empty())
		{
			uint32_t item = redo_stack.top();
			redo_stack.pop();

			if (item == kGroupStart)
			{
				balance++;
				undo_stack.push(item);
			}
			else if (item == kGroupEnd)
			{
				balance--;
				undo_stack.push(item);
			}
			else
			{
				RedoOperation op(doc.id(), doc.stamp(), OperationID{doc.id(), item});
				applyLocal(doc, op);
				undo_stack.push(item);
			}
		}
	}
	else if (target == kGroupEnd)
	{
		undo_stack.push(target);
	}
	else
	{
		RedoOperation op(doc.id(), doc.stamp(), OperationID{doc.id(), target});
		if (applyLocal(doc, op))
			undo_stack.push(target);
	}
	notify();
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::undoSpecific(OperationID opID)
{
	UndoOperation op(doc.id(), doc.stamp(), opID);
	if (!applyLocal(doc, op))
		return 0;
	undo_stack.push(op.stamp);
	redo_stack = {};
	notify();
	return op.stamp;
}

template <typename Value, typename CharT>
size_t RichText<Value, CharT>::redoSpecific(OperationID opID)
{
	RedoOperation op(doc.id(), doc.stamp(), opID);
	if (!applyLocal(doc, op))
		return 0;
	undo_stack.push(op.stamp);
	redo_stack = {};
	notify();
	return op.stamp;
}

template <typename Value, typename CharT>
ReplicaID RichText<Value, CharT>::replicaID() const
{
	return doc.id();
}

template <typename Value, typename CharT>
ReplicaID RichText<Value, CharT>::origin() const
{
	return doc.origin();
}

template <typename Value, typename CharT>
bool RichText<Value, CharT>::apply(const Operation &op)
{
	bool accepted = doc.apply(op, patch());
	notify();
	return accepted;
}

template <typename Value, typename CharT>
void RichText<Value, CharT>::apply(const std::vector<std::unique_ptr<Operation>> &ops)
{
	doc.apply(ops, patch());
	notify();
}

template <typename Value, typename CharT>
std::vector<OperationID> RichText<Value, CharT>::frontline()
{
	return doc.frontline();
}

template <typename Value, typename CharT>
std::vector<std::unique_ptr<Operation>> RichText<Value, CharT>::diff(const std::vector<OperationID> &frontline)
{
	return doc.diff(frontline);
}
