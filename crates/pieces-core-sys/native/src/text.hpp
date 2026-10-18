#pragma once

#include <memory>
#include <stack>
#include <string>
#include <vector>

#include "textcrdt.hpp"

template <typename CharT = char>
class PlainText
{
private:
	TextCRDT<CharT> doc;
	std::stack<uint32_t> undo_stack;
	std::stack<uint32_t> redo_stack;

public:
	using Iterator = typename TextCRDT<CharT>::Iterator;
	using String = std::basic_string<CharT>;

	PlainText() = default;
	explicit PlainText(const ReplicaID &rid) : doc(rid) {}

	size_t size() const;
	bool empty() const;
	String toString() const;
	String slice(size_t begin, size_t end) const;
	String slice(const Anchor &begin, const Anchor &end) const;

	size_t insert(size_t offset, const String &text);
	size_t insert(const Anchor &anchor, const String &text);
	size_t del(size_t begin, size_t end);
	size_t del(const ClosedRange &range);

	ClosedRange toClosedRange(size_t begin, size_t end) const;
	Anchor toAnchor(size_t offset) const;
	size_t toOffset(const Anchor &anchor) const;

	void beginGroup();
	void endGroup();
	bool canUndo() const;
	bool canRedo() const;
	void undo();
	void redo();
	size_t undoSpecific(OperationID opID);
	size_t redoSpecific(OperationID opID);

	ReplicaID replicaID() const;
	ReplicaID origin() const;
	bool apply(const Operation &op);
	void apply(const std::vector<std::unique_ptr<Operation>> &ops);
	std::vector<OperationID> frontline() const;
	std::vector<std::unique_ptr<Operation>> diff(const std::vector<OperationID> &frontline = {}) const;
};
