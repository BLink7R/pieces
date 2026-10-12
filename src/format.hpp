#pragma once

#include <algorithm>
#include <cstddef>
#include <limits>
#include <new>
#include <utility>
#include <vector>

#include "crdt.hpp"

struct StoredRangeOp;
class Formats;

namespace pieces_detail
{

struct FormatLayout
{
	std::size_t names;
	std::size_t ops;
	std::size_t bytes;
};

inline std::size_t checkedAdd(std::size_t a, std::size_t b)
{
	if (b > std::numeric_limits<std::size_t>::max() - a)
		throw std::bad_array_new_length();
	return a + b;
}

inline std::size_t checkedMultiply(std::size_t a, std::size_t b)
{
	if (a > std::numeric_limits<std::size_t>::max() / b)
		throw std::bad_array_new_length();
	return a * b;
}

inline std::size_t alignOffset(std::size_t offset, std::size_t alignment)
{
	return checkedAdd(offset, (alignment - offset % alignment) % alignment);
}

// Shared storage; writes detach unless uniquely owned. Operation pointers are non-owning.
class FormatArray
{
private:
	std::size_t ref_count;
	const std::size_t count;

	explicit FormatArray(std::size_t count) noexcept : ref_count(1), count(count) {}

	int *styleNames() { return reinterpret_cast<int *>(reinterpret_cast<std::byte *>(this) + layout(count).names); }
	const int *styleNames() const { return reinterpret_cast<const int *>(reinterpret_cast<const std::byte *>(this) + layout(count).names); }
	StoredRangeOp **formatOps() { return reinterpret_cast<StoredRangeOp **>(reinterpret_cast<std::byte *>(this) + layout(count).ops); }
	StoredRangeOp *const *formatOps() const { return reinterpret_cast<StoredRangeOp *const *>(reinterpret_cast<const std::byte *>(this) + layout(count).ops); }

	friend class ::Formats;
	friend FormatArray *createFormatArray(std::size_t);
	friend void retainFormatArray(FormatArray *);
	friend void releaseFormatArray(FormatArray *&);

public:
	static FormatLayout layout(std::size_t count)
	{
		const auto names = alignOffset(sizeof(FormatArray), alignof(int));
		const auto ops = alignOffset(checkedAdd(names, checkedMultiply(count, sizeof(int))), alignof(StoredRangeOp *));
		return {names, ops, checkedAdd(ops, checkedMultiply(count, sizeof(StoredRangeOp *)))};
	}
};

inline FormatArray *createFormatArray(std::size_t count)
{
	const auto layout = FormatArray::layout(count);
	static_assert(alignof(FormatArray) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__);
	static_assert(alignof(int) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__);
	static_assert(alignof(StoredRangeOp *) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__);
	auto *storage = static_cast<std::byte *>(::operator new(layout.bytes));
	auto *fa = ::new (storage) FormatArray(count);
	// Non-allocating placement array new starts array lifetimes without overhead.
	::new (static_cast<void *>(storage + layout.names)) int[count]{};
	::new (static_cast<void *>(storage + layout.ops)) StoredRangeOp *[count]{};
	return fa;
}

inline void retainFormatArray(FormatArray *fa)
{
	if (fa) ++fa->ref_count;
}

inline void releaseFormatArray(FormatArray *&fa)
{
	if (!fa) return;
	if (--fa->ref_count == 0)
	{
		// Both trailing arrays contain trivially destructible scalar objects.
		fa->~FormatArray();
		::operator delete(static_cast<void *>(fa));
	}
	fa = nullptr;
}

} // namespace pieces_detail

class Formats
{
private:
	using FormatArray = pieces_detail::FormatArray;
	FormatArray *formats{nullptr};

	static std::vector<std::pair<int, StoredRangeOp *>>
	toVector(const FormatArray *fa)
	{
		std::vector<std::pair<int, StoredRangeOp *>> result(fa ? fa->count : 0);
		if (!fa)
			return result;
		for (std::size_t i = 0; i < fa->count; ++i)
		{
			result[i] = {fa->styleNames()[i], fa->formatOps()[i]};
		}
		return result;
	}

	void assign(std::vector<std::pair<int, StoredRangeOp *>> &&style_ops)
	{
		if (style_ops.empty())
		{
			releaseFormatArray(formats);
			return;
		}

		std::stable_sort(style_ops.begin(), style_ops.end(),
				  [](const auto &a, const auto &b)
		{
			return a.first < b.first;
		});

		// Last input wins, including nullptr (removal). Keep only unique non-null entries.
		std::size_t written = 0;
		for (std::size_t i = 0; i < style_ops.size();)
		{
			std::size_t end = i + 1;
			while (end < style_ops.size() && style_ops[end].first == style_ops[i].first) ++end;
			if (style_ops[end - 1].second) style_ops[written++] = style_ops[end - 1];
			i = end;
		}
		style_ops.resize(written);
		if (style_ops.empty())
		{
			releaseFormatArray(formats);
			return;
		}

		FormatArray *fa = pieces_detail::createFormatArray(style_ops.size());
		for (std::size_t i = 0; i < style_ops.size(); ++i)
		{
			fa->styleNames()[i] = style_ops[i].first;
			fa->formatOps()[i] = style_ops[i].second;
		}

		releaseFormatArray(formats);
		formats = fa;
	}

public:
	Formats() = default;

	explicit Formats(std::vector<std::pair<int, StoredRangeOp *>> style_ops)
	{
		assign(std::move(style_ops));
	}

	Formats(const Formats &other)
		: formats(other.formats)
	{
		retainFormatArray(formats);
	}

	Formats(Formats &&other) noexcept
		: formats(other.formats)
	{
		other.formats = nullptr;
	}

	Formats &operator=(const Formats &other)
	{
		if (this == &other)
			return *this;
		retainFormatArray(other.formats);
		releaseFormatArray(formats);
		formats = other.formats;
		return *this;
	}

	Formats &operator=(Formats &&other) noexcept
	{
		if (this == &other)
			return *this;
		releaseFormatArray(formats);
		formats = other.formats;
		other.formats = nullptr;
		return *this;
	}

	~Formats()
	{
		releaseFormatArray(formats);
	}

	void *raw() const
	{
		return formats;
	}

	bool empty() const
	{
		return !formats || formats->count == 0;
	}

	std::size_t size() const
	{
		return formats ? formats->count : 0;
	}

	StoredRangeOp *get(int name) const
	{
		if (!formats)
			return nullptr;
		for (std::size_t i = 0; i < formats->count; ++i)
		{
			if (formats->styleNames()[i] == name)
				return formats->formatOps()[i];
		}
		return nullptr;
	}

	bool has(int name) const
	{
		return get(name) != nullptr;
	}

	StoredRangeOp *operator[](int name) const
	{
		return get(name);
	}

	void clear()
	{
		releaseFormatArray(formats);
	}

	void set(int name, StoredRangeOp *op)
	{
		const std::size_t count = size();
		std::size_t index = 0;
		if (formats)
			index = std::lower_bound(formats->styleNames(), formats->styleNames() + count, name) - formats->styleNames();
		const bool exists = index < count && formats->styleNames()[index] == name;
		StoredRangeOp *previous = exists ? formats->formatOps()[index] : nullptr;
		if (previous == op) return; // Same value or removal of an absent key.

		if (exists && op && formats->ref_count == 1)
		{
			formats->formatOps()[index] = op;
			return;
		}

		const std::size_t new_count = op ? (exists ? count : pieces_detail::checkedAdd(count, 1)) : count - 1;
		if (new_count == 0)
		{
			releaseFormatArray(formats);
			return;
		}
		// Allocate once; the remaining scalar copies cannot throw.
		auto *replacement = pieces_detail::createFormatArray(new_count);
		std::size_t out = 0;
		for (std::size_t i = 0; i < index; ++i, ++out)
		{
			replacement->styleNames()[out] = formats->styleNames()[i];
			replacement->formatOps()[out] = formats->formatOps()[i];
		}
		if (op)
		{
			replacement->styleNames()[out] = name;
			replacement->formatOps()[out++] = op;
		}
		for (std::size_t i = index + (exists ? 1 : 0); i < count; ++i, ++out)
		{
			replacement->styleNames()[out] = formats->styleNames()[i];
			replacement->formatOps()[out] = formats->formatOps()[i];
		}
		releaseFormatArray(formats);
		formats = replacement;
	}

	void remove(int name)
	{
		set(name, nullptr);
	}

	// Apply updates in input order; nullptr removes a key.
	void add(std::vector<std::pair<int, StoredRangeOp *>> style_ops)
	{
		auto current = toVector(formats);
		current.insert(current.end(),
					   std::make_move_iterator(style_ops.begin()),
					   std::make_move_iterator(style_ops.end()));
		assign(std::move(current));
	}

	std::vector<std::pair<int, StoredRangeOp *>> toVector() const
	{
		return toVector(formats);
	}
};