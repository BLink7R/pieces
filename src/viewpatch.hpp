#pragma once

#include "crdt.hpp"
#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

// Visible CharT units. Splices are sorted by pre-edit offset. Apply in
// reverse order, reading inserted content from the final document.
struct ViewPatch
{
	struct Splice
	{
		size_t offset, removed, inserted, newOffset;
		bool operator==(const Splice &) const = default;
	};

	struct StyleRange
	{
		StyleKey key;
		size_t begin, end; // final visible coordinates, half-open
		bool operator==(const StyleRange &) const = default;
	};

	std::vector<Splice> splices;
	std::vector<StyleRange> styles;

	bool empty() const { return splices.empty() && styles.empty(); }

	// Compose a splice in the current view with all earlier edits in this batch.
	void splice(size_t pos, size_t removed, size_t inserted)
	{
		const size_t end = pos + removed;
		for (auto &range : styles)
		{
			if (range.end <= pos)
				continue;
			range.begin = range.begin >= end ? range.begin - removed + inserted : std::min(range.begin, pos);
			range.end = range.end >= end ? range.end - removed + inserted : pos;
		}
		std::erase_if(styles, [](const auto &s) { return s.begin == s.end; });

		auto first = std::lower_bound(splices.begin(), splices.end(), pos, [](const Splice &s, size_t p)
		{
			return s.newOffset + s.inserted < p;
		});
		// Unchanged gaps have the same length in both coordinate systems.
		size_t start = pos;
		size_t oldStart = pos;
		if (first != splices.begin())
		{
			const auto &prev = first[-1];
			oldStart = prev.offset + prev.removed + (pos - prev.newOffset - prev.inserted);
		}
		size_t oldEnd = oldStart + removed;
		size_t finish = end;
		auto last = first;
		if (first != splices.end() && first->newOffset <= end)
		{
			start = std::min(pos, first->newOffset);
			oldStart = first->offset - (first->newOffset - start);
			while (last != splices.end() && last->newOffset <= end)
				++last;
			const auto &tail = last[-1];
			finish = std::max(end, tail.newOffset + tail.inserted);
			oldEnd = tail.offset + tail.removed + (finish - tail.newOffset - tail.inserted);
		}
		for (auto it = last; it != splices.end(); ++it)
			it->newOffset = it->newOffset - removed + inserted;
		auto at = splices.erase(first, last);
		const size_t length = finish - start - removed + inserted;
		if (oldEnd != oldStart || length)
			splices.insert(at, Splice{oldStart, oldEnd - oldStart, length, start});
	}

	void invalidate(StyleKey key, size_t begin, size_t end)
	{
		if (begin >= end)
			return;
		if (!styles.empty() && styles.back().key == key && styles.back().end == begin)
			styles.back().end = end;
		else
			styles.push_back({key, begin, end});
	}
};

class TextNotifications
{
public:
	using LocalChanges = std::vector<std::unique_ptr<Operation>>;
	using ChangeListener = std::function<void(const ViewPatch &)>;
	using LocalListener = std::function<void(const LocalChanges &)>;

	void onChange(ChangeListener listener)
	{
		view = listener ? std::make_shared<ChangeListener>(std::move(listener)) : nullptr;
		pending = {};
	}
	void onLocalChange(LocalListener listener)
	{
		local = listener ? std::make_shared<LocalListener>(std::move(listener)) : nullptr;
		operations.clear();
	}

protected:
	ViewPatch *patch() { return view ? &pending : nullptr; }

	template <typename Document, typename Op>
	bool applyLocal(Document &doc, const Op &op)
	{
		if (!doc.apply(op, patch()))
			return false;
		if (local)
			operations.push_back(std::make_unique<Op>(op));
		return true;
	}

	void beginBatch() { ++depth; }
	void endBatch()
	{
		if (depth)
			--depth;
		notify();
	}

	void notify()
	{
		if (depth || (pending.empty() && operations.empty()))
			return;
		auto changes = std::exchange(pending, {});
		auto ops = std::exchange(operations, {});
		// Hold both callbacks alive even if a listener unregisters itself.
		auto onView = view;
		auto onLocal = local;
		if (onView && !changes.empty())
			(*onView)(changes);
		if (onLocal && !ops.empty())
			(*onLocal)(ops);
	}

private:
	size_t depth = 0;
	ViewPatch pending;
	LocalChanges operations;
	std::shared_ptr<ChangeListener> view;
	std::shared_ptr<LocalListener> local;
};
