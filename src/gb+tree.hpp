#pragma once
#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <memory>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

#include "taggedptr.hpp"

template <typename K, uint8_t N>
struct InternalNode;

template <typename K, uint8_t N>
struct Node
{
	const bool is_leaf;
	uint8_t index{0}; // index in parent's children array
	uint8_t count{0}; // number of keys
	InternalNode<K, N> *parent{nullptr};
	std::array<K, N> keys;

	Node(bool leaf = false) : is_leaf(leaf) {}
};

template <typename K, uint8_t N>
struct InternalNode : public Node<K, N>
{
	std::array<Node<K, N> *, N> subs;

	InternalNode() : Node<K, N>(false) {}

	void set(uint8_t index, const K &key, Node<K, N> *child)
	{
		this->keys[index] = key;
		subs[index] = child;
		if (child)
		{
			child->index = index;
			child->parent = this;
		}
	}

	void move(uint8_t index1, uint8_t index2)
	{
		set(index2, this->keys[index1], subs[index1]);
	}

	void move(uint8_t index1, InternalNode *other, uint8_t index2)
	{
		other->set(index2, this->keys[index1], subs[index1]);
	}
};

template <typename L>
struct BaseIter
{
	L *node{nullptr};
	uint8_t index{0};

	BaseIter(L *node = nullptr, uint8_t index = 0)
		: node(node), index(index) {}
};

template <typename L>
struct SentinelNode
{
	L *node{nullptr};
	uint8_t index{0};

	SentinelNode(L *node = nullptr, uint8_t index = 0)
		: node(node), index(index) {}
};

// Derived classes provide search and choose which mutations to expose.
template <typename K, typename Leaf, uint8_t N, typename Summarizer>
	requires std::is_base_of_v<Node<K, 2 * N - 1>, Leaf>
class BPlusTree
{
protected:
	static_assert(N >= 2 && N <= 128);
	static constexpr uint8_t ORDER = 2 * N - 1;
	using NodeT = Node<K, ORDER>;
	using InternalNodeT = InternalNode<K, ORDER>;
	using LeafNodeT = Leaf;
	using Iter = BaseIter<LeafNodeT>;

	NodeT *root{nullptr};
	LeafNodeT *first{nullptr};
	LeafNodeT *last{nullptr};
	size_t sz{0};

public:
	BPlusTree()
	{
		auto leaf = std::make_unique<LeafNodeT>();
		auto sentinel = std::make_unique<SentinelNode<LeafNodeT>>(leaf.get(), 0);
		leaf->next = sentinel.release();
		root = first = last = leaf.release();
	}
	BPlusTree(const BPlusTree &) = delete;
	BPlusTree &operator=(const BPlusTree &) = delete;

	// Leave the source as a usable empty tree. Allocation may throw before transfer.
	BPlusTree(BPlusTree &&other) : BPlusTree()
	{
		swapStorage(other);
	}
	BPlusTree &operator=(BPlusTree &&other)
	{
		if (this != &other)
		{
			BPlusTree incoming(std::move(other));
			swapStorage(incoming);
		}
		return *this;
	}
	~BPlusTree()
	{
		auto *sentinel = last->next.asSpecial();
		destroyNode(root);
		delete sentinel;
	}

	size_t size() const { return sz; }

protected:
	template <typename... Args>
	Iter insertLeaf(LeafNodeT *leaf, uint8_t index, Args &&...args)
	{
		// Structural commit must not throw once preallocation succeeds.
		static_assert(std::is_nothrow_copy_constructible_v<K>);
		static_assert(std::is_nothrow_copy_assignable_v<K>);
		static_assert(noexcept(Summarizer()(std::declval<const K *>(), size_t{})));
		static_assert(noexcept(std::declval<const K &>() != std::declval<const K &>()));
		if (leaf->count < ORDER)
		{
			insertNode(leaf, index, std::forward<Args>(args)...);
			++sz;
			return Iter(leaf, index);
		}
		else
		{
			// Allocate the entire split path before touching counts, keys or links.
			auto leaf_storage = std::make_unique<LeafNodeT>();
			std::array<std::unique_ptr<InternalNodeT>, sizeof(size_t) * 8 + 1> nodes{};
			size_t allocated = 0;
			NodeT *current = leaf;
			while (current->parent && current->parent->count == ORDER)
			{
				nodes[allocated++] = std::make_unique<InternalNodeT>();
				current = current->parent;
			}
			if (!current->parent)
				nodes[allocated++] = std::make_unique<InternalNodeT>(); // new root
			size_t next = 0;
			LeafNodeT *new_leaf = splitNode(leaf, leaf_storage.get(), nodes, next,
				index, std::forward<Args>(args)...);
			leaf_storage.release();
			for (auto &node : nodes) node.release();
			++sz;
			if (leaf->next.isSpecial())
			{
				last = new_leaf;
				auto sentinel = leaf->next.asSpecial();
				sentinel->node = new_leaf;
			}
			else
				leaf->next->prev = new_leaf;
			new_leaf->next = leaf->next;
			new_leaf->prev = leaf;
			leaf->next = new_leaf;
			return index < N ? Iter(leaf, index) : Iter(new_leaf, index - N);
		}
	}

	void eraseLeaf(LeafNodeT *leaf, uint8_t index)
	{
		assert(index < leaf->count);
		auto *removed = leaf->get(index);
		eraseEntry(leaf, index);
		--sz;
		// Ancestor maxima may have pointed to this cell until rebalancing finished.
		delete removed;
	}

	static void updateAncestors(NodeT *node)
	{
		for (NodeT *current = node; current->parent; current = current->parent)
		{
			K new_key = Summarizer()(current->keys.data(), current->count);
			if (new_key != current->parent->keys[current->index])
				current->parent->keys[current->index] = new_key;
			else
				break;
		}
	}

private:
	// Shift slots without destroying their contents. move() also repairs
	// the parent/index of each child or the leaf/index of each pinned cell.
	template <typename NodeType>
	static void closeGap(NodeType *node, uint8_t index)
	{
		--node->count;
		for (uint8_t i = index; i < node->count; ++i)
			node->move(i + 1, i);
	}

	template <typename NodeType>
	static void refreshParentKey(NodeType *node)
	{
		node->parent->keys[node->index] = Summarizer()(node->keys.data(), node->count);
	}

	template <typename NodeType>
	void eraseEntry(NodeType *node, uint8_t index)
	{
		closeGap(node, index);
		auto *parent = node->parent;
		if (!parent)
		{
			// Keep the empty root leaf and its end sentinel for reuse.
			if constexpr (std::is_same_v<NodeType, InternalNodeT>)
			{
				if (node->count == 1)
				{
					root = node->subs[0];
					root->parent = nullptr;
					root->index = 0;
					delete node;
				}
			}
			return;
		}
		if (node->count >= N)
		{
			updateAncestors(node);
			return;
		}

		const auto slot = node->index;
		auto *left = slot ? static_cast<NodeType *>(parent->subs[slot - 1]) : nullptr;
		auto *right = slot + 1 < parent->count ? static_cast<NodeType *>(parent->subs[slot + 1]) : nullptr;
		if (left && left->count > N)
		{
			for (uint8_t i = node->count; i > 0; --i)
				node->move(i - 1, i);
			--left->count;
			left->move(left->count, node, 0);
			++node->count;
			refreshParentKey(left);
		}
		else if (right && right->count > N)
		{
			right->move(0, node, node->count);
			++node->count;
			closeGap(right, 0);
			refreshParentKey(right);
		}
		else
		{
			// N - 1 and N slots fit exactly. Keep the left node so first never moves.
			auto *keep = left ? left : node;
			auto *drop = left ? node : right;
			assert(drop && keep->count + drop->count == ORDER);
			for (uint8_t i = 0; i < drop->count; ++i)
				drop->move(i, keep, keep->count + i);
			keep->count = ORDER;
			if constexpr (std::is_same_v<NodeType, LeafNodeT>)
			{
				keep->next = drop->next;
				if (keep->next.isSpecial())
				{
					last = keep;
					keep->next.asSpecial()->node = keep;
				}
				else
					keep->next->prev = keep;
			}
			refreshParentKey(keep);
			eraseEntry(parent, drop->index);
			delete drop;
			return;
		}
		refreshParentKey(node);
		updateAncestors(parent);
	}

	void swapStorage(BPlusTree &other) noexcept
	{
		std::swap(root, other.root);
		std::swap(first, other.first);
		std::swap(last, other.last);
		std::swap(sz, other.sz);
	}

	static void destroyNode(NodeT *node) noexcept
	{
		if (node->is_leaf)
		{
			auto *leaf = static_cast<LeafNodeT *>(node);
			// Splitting leaves stale pointers beyond count; those are not owned.
			for (uint8_t i = 0; i < leaf->count; ++i)
				delete leaf->get(i);
			delete leaf;
		}
		else
		{
			auto *internal = static_cast<InternalNodeT *>(node);
			for (uint8_t i = 0; i < internal->count; ++i)
				destroyNode(internal->subs[i]);
			delete internal;
		}
	}

	void insertInternal(InternalNodeT *node, uint8_t index, const K &key, NodeT *child,
		std::array<std::unique_ptr<InternalNodeT>, sizeof(size_t) * 8 + 1> &nodes, size_t &next)
	{
		if (node->count < ORDER)
			insertNode(node, index, key, child);
		else
			splitNode(node, nodes[next++].get(), nodes, next, index, key, child);
	}

	template <typename NodeType, typename... Args>
	void insertNode(NodeType *node, uint8_t index, Args &&...args)
	{
		assert(node->count < ORDER);

		for (int i = node->count; i > index; --i)
			node->move(i - 1, i);
		node->set(index, std::forward<Args>(args)...);
		++node->count;

		updateAncestors(node);
	}

	template <typename NodeType, typename... Args>
	NodeType *splitNode(NodeType *node, NodeType *new_node,
		std::array<std::unique_ptr<InternalNodeT>, sizeof(size_t) * 8 + 1> &nodes, size_t &next,
		uint8_t index, Args &&...args)
	{
		assert(node->count == ORDER);

		if (index < N)
		{
			for (int i = ORDER; i >= N; --i)
				node->move(i - 1, new_node, i - N);
			for (int i = N - 1; i > index; --i)
				node->move(i - 1, i);
			node->set(index, std::forward<Args>(args)...);
		}
		else
		{
			for (int i = ORDER; i > index; --i)
				node->move(i - 1, new_node, i - N);
			for (int i = index - 1; i >= N; --i)
				node->move(i, new_node, i - N);
			new_node->set(index - N, std::forward<Args>(args)...);
		}

		node->count = new_node->count = N;
		if (node->parent)
		{
			node->parent->keys[node->index] = Summarizer()(node->keys.data(), node->count);
			insertInternal(node->parent, node->index + 1, Summarizer()(new_node->keys.data(), new_node->count), new_node, nodes, next);
		}
		else
		{
			InternalNodeT *new_root = nodes[next++].get();
			new_root->set(0, Summarizer()(node->keys.data(), node->count), node);
			new_root->set(1, Summarizer()(new_node->keys.data(), new_node->count), new_node);
			new_root->count = 2;
			root = new_root;
		}
		return new_node;
	}
};

// leaf node types when we want to get iterators from value ptrs
template <typename V, typename L>
struct PinnedCell
{
	// A standard-layout cell and its first member are pointer-interconvertible.
	mutable V value{};
	L *node{nullptr};
	uint8_t index{0};

	PinnedCell() = default;
	PinnedCell(V val)
		: value(std::move(val)) {}

	static PinnedCell *cellOf(V *val)
	{
		static_assert(std::is_standard_layout_v<PinnedCell>,
					  "Recovering an iterator from a value pointer requires a standard-layout cell");
		return reinterpret_cast<PinnedCell *>(val);
	}
};

template <typename V, typename L>
struct PinnedIter
{
	using Cell = typename L::Cell;
	using CellPtr = TaggedPtr<Cell, SentinelNode<L>>;
	CellPtr cell{nullptr};

	PinnedIter(L *node = nullptr, uint8_t index = 0)
		: cell(node->get(index)) {}
	PinnedIter(const Cell *cell = nullptr)
		: cell(cell) {}
	PinnedIter(V *val)
		: cell(Cell::cellOf(val)) {}
	PinnedIter(const SentinelNode<L> *ptr)
		: cell(ptr) {}

	bool isNull() const
	{
		return cell.isSpecial();
	}
	L *leaf()
	{
		return cell->node;
	}
	V *operator->()
	{
		return &cell->value;
	}
	V &operator*()
	{
		return cell->value;
	}
	BaseIter<L> toBaseIter() const
	{
		if (cell.isNormal())
			return BaseIter<L>(cell->node, cell->index);
		auto sentinel = cell.asSpecial();
		return BaseIter<L>(sentinel->node, sentinel->node->count);
	}

	bool operator==(const PinnedIter &other) const
	{
		return cell == other.cell;
	}
	bool operator!=(const PinnedIter &other) const
	{
		return cell != other.cell;
	}

	PinnedIter &operator++()
	{
		assert(cell.isNormal() && "Cannot increment sentinel iterator");
		L *node = cell->node;
		if (cell->index + 1 < node->count)
			cell = node->get(cell->index + 1);
		else if (node->next.isSpecial())
			cell = node->next.asSpecial();
		else
			cell = node->next->get(0);
		return *this;
	}
	PinnedIter operator++(int)
	{
		PinnedIter temp = *this;
		++(*this);
		return temp;
	}
	PinnedIter &operator--()
	{
		if (cell.isSpecial())
		{
			L *node = cell.asSpecial()->node;
			cell = node->get(node->count - 1);
		}
		else
		{
			L *node = cell->node;
			assert(node->prev.isNormal() && "Cannot decrement begin iterator");
			if (cell->index > 0)
				cell = node->get(cell->index - 1);
			else
			{
				node = node->prev.asNormal();
				cell = node->get(node->count - 1);
			}
		}
		return *this;
	}
	PinnedIter operator--(int)
	{
		PinnedIter temp = *this;
		--(*this);
		return temp;
	}
};

template <typename K, typename V, uint8_t N>
struct LeafNode : public Node<K, N>
{
	using Cell = PinnedCell<V, LeafNode>;
	using NodePtr = TaggedPtr<LeafNode, SentinelNode<LeafNode>>;
	std::array<Cell *, N> subs;
	NodePtr prev;
	NodePtr next;

	LeafNode() : Node<K, N>(true) {}

	Cell *get(uint8_t index)
	{
		return subs[index];
	}

	void set(uint8_t index, const K &key, Cell *value)
	{
		value->node = this;
		value->index = index;
		this->keys[index] = key;
		this->subs[index] = std::move(value);
	}

	void move(uint8_t index1, uint8_t index2)
	{
		set(index2, this->keys[index1], this->subs[index1]);
	}

	void move(uint8_t index1, LeafNode *other, uint8_t index2)
	{
		other->set(index2, this->keys[index1], this->subs[index1]);
	}
};

template <typename K, uint8_t N>
struct KeyOnlyLeafNode;

template <typename K, uint8_t N>
using KeyCell = PinnedCell<K, KeyOnlyLeafNode<K, N>>;

template <typename K, uint8_t N>
struct KeyOnlyLeafNode : public Node<KeyCell<K, N> *, N>
{
	using Cell = PinnedCell<K, KeyOnlyLeafNode>;
	using NodePtr = TaggedPtr<KeyOnlyLeafNode, SentinelNode<KeyOnlyLeafNode>>;
	NodePtr prev;
	NodePtr next;

	KeyOnlyLeafNode() : Node<Cell *, N>(true) {}

	Cell *get(uint8_t index)
	{
		return this->keys[index];
	}

	void set(uint8_t index, Cell *key)
	{
		key->node = this;
		key->index = index;
		this->keys[index] = key;
	}

	void move(uint8_t index1, uint8_t index2)
	{
		set(index2, get(index1));
	}

	void move(uint8_t index1, KeyOnlyLeafNode *other, uint8_t index2)
	{
		other->set(index2, get(index1));
	}
};

template <typename T>
struct AddSummarizer
{
	T operator()(const T *keys, size_t count) const noexcept(
		std::is_nothrow_default_constructible_v<T> &&
		std::is_nothrow_move_constructible_v<T> &&
		noexcept(std::declval<T &>() += std::declval<const T &>()))
	{
		T sum{};
		for (int i = 0; i < count; ++i)
			sum += keys[i];
		return sum;
	}
};

template <typename K, typename V, uint8_t N>
class Sequence : public BPlusTree<K, LeafNode<K, V, 2 * N - 1>, N, AddSummarizer<K>>
{
protected:
	using Base = BPlusTree<K, LeafNode<K, V, 2 * N - 1>, N, AddSummarizer<K>>;
	using NodeT = typename Base::NodeT;
	using InternalNodeT = typename Base::InternalNodeT;
	using LeafNodeT = typename Base::LeafNodeT;

public:
	Sequence() = default;
	Sequence(const Sequence &) = delete;
	Sequence &operator=(const Sequence &) = delete;
	Sequence(Sequence &&) = default;
	Sequence &operator=(Sequence &&) = default;
	~Sequence() = default;

	class Iterator : public PinnedIter<V, LeafNodeT>
	{
		K offset{0};
		friend class Sequence;

	public:
		using Base = PinnedIter<V, LeafNodeT>;

		Iterator(LeafNodeT *node = nullptr, uint8_t index = 0, K offset = 0)
			: Base(node, index), offset(offset) {}
		Iterator(const typename LeafNodeT::Cell *cell, K offset)
			: Base(cell), offset(offset) {}
		Iterator(const typename LeafNodeT::Cell *cell)
			: Base(cell)
		{
			update();
		}
		Iterator(V *val)
			: Base(val)
		{
			update();
		}
		Iterator(SentinelNode<LeafNodeT> *cell, K offset = 0)
			: Base(cell), offset(offset) {}

		// The cell stays pinned across edits, but its cached position can change.
		void update()
		{
			offset = K{};
			uint8_t index = this->cell->index;
			for (NodeT *current = this->cell->node; current; current = current->parent)
			{
				for (int i = 0; i < index; ++i)
					offset += current->keys[i];
				index = current->index;
			}
		}

		// key and value can be modified, but remember to call update
		K &key()
		{
			return this->leaf()->keys[this->cell->index];
		}
		K position() const
		{
			return offset;
		}
		Iterator &operator++()
		{
			offset += this->leaf()->keys[this->cell->index];
			Base::operator++();
			return *this;
		}
		Iterator operator++(int)
		{
			Iterator temp = *this;
			++(*this);
			return temp;
		}
		Iterator &operator--()
		{
			Base::operator--();
			offset -= this->leaf()->keys[this->cell->index];
			return *this;
		}
		Iterator operator--(int)
		{
			Iterator temp = *this;
			--(*this);
			return temp;
		}
	};

	Iterator begin() const
	{
		return this->size() ? Iterator(this->first, 0, K{}) : end();
	}

	Iterator end() const
	{
		return Iterator(this->last->next.asSpecial(), AddSummarizer<K>()(this->root->keys.data(), this->root->count));
	}

	template <typename T, typename Compare = std::less<>>
	Iterator find(const T &pos, const Compare &cmp = Compare()) const
	{
		NodeT *current = this->root;
		K accumulated{};
		uint8_t index = 0;
		while (1)
		{
			for (index = 0; index < current->count; ++index)
			{
				if (cmp(pos, accumulated + current->keys[index]))
					break;
				accumulated += current->keys[index];
			}
			if (index >= current->count)
				return end();
			if (current->is_leaf)
				break;
			current = static_cast<InternalNodeT *>(current)->subs[index];
		}
		return Iterator(static_cast<LeafNodeT *>(current), index, accumulated);
	}

	Iterator insertBefore(Iterator it, V value)
	{
		auto key = value.size();
		auto offset = it.position();
		auto cell = std::make_unique<typename LeafNodeT::Cell>(std::move(value));
		auto base_it = it.toBaseIter();
		base_it = this->insertLeaf(base_it.node, base_it.index, key, cell.get());
		cell.release();
		return Iterator(base_it.node, base_it.index, offset);
	}

	Iterator insertAfter(Iterator it, V value)
	{
		return insertBefore(++it, std::move(value));
	}

	// update interval [begin, end]
	void update(Iterator begin, Iterator end)
	{
		std::vector<NodeT *> stack;
		for (NodeT *current = begin.leaf(); current; current = current->parent)
		{
			stack.push_back(current);
		}

		for (;;)
		{
			LeafNodeT *current = static_cast<LeafNodeT *>(stack[0]);
			for (uint8_t i = 0; i < current->count; ++i)
				current->keys[i] = current->subs[i]->value.size();
			int l = 1;
			for (; l < stack.size(); ++l)
			{
				uint8_t index = stack[l - 1]->index;
				stack[l]->keys[index] = AddSummarizer<K>()(stack[l - 1]->keys.data(), stack[l - 1]->count);
				if (index + 1 < stack[l]->count)
				{
					stack[l - 1] = static_cast<InternalNodeT *>(stack[l])->subs[index + 1];
					break;
				}
			}
			if (current == end.leaf())
			{
				for (++l; l < stack.size(); ++l)
				{
					uint8_t index = stack[l - 1]->index;
					stack[l]->keys[index] = AddSummarizer<K>()(stack[l - 1]->keys.data(), stack[l - 1]->count);
				}
				break;
			}
			for (l = l - 1; l > 0; --l)
				stack[l - 1] = static_cast<InternalNodeT *>(stack[l])->subs[0];
		}
	}

	void update(Iterator it)
	{
		it.key() = it->size();
		this->updateAncestors(it.leaf());
	}
};

template <typename T>
struct MaxSummarizer
{
	T operator()(const T *keys, size_t count) const noexcept(std::is_nothrow_copy_constructible_v<T>)
	{
		return keys[count - 1];
	}
};

template <typename V, uint8_t N>
using OrderedSetBase = BPlusTree<KeyCell<V, 2 * N - 1> *, KeyOnlyLeafNode<V, 2 * N - 1>, N,
								 MaxSummarizer<KeyCell<V, 2 * N - 1> *>>;

template <typename V, uint8_t N>
class OrderedSet : public OrderedSetBase<V, N>
{
protected:
	using Base = OrderedSetBase<V, N>;
	using NodeT = typename Base::NodeT;
	using InternalNodeT = typename Base::InternalNodeT;
	using LeafNodeT = typename Base::LeafNodeT;

public:
	OrderedSet() = default;
	OrderedSet(const OrderedSet &) = delete;
	OrderedSet &operator=(const OrderedSet &) = delete;
	OrderedSet(OrderedSet &&) = default;
	OrderedSet &operator=(OrderedSet &&) = default;
	~OrderedSet() = default;

	using Iterator = PinnedIter<V, LeafNodeT>;

	Iterator begin() const
	{
		return this->size() ? Iterator(this->first, 0) : end();
	}

	Iterator end() const
	{
		return Iterator(this->last->next.asSpecial());
	}

	template <typename T, typename Compare = std::less<>>
	Iterator lowerBound(const T &key, const Compare &cmp = Compare()) const
	{
		NodeT *current = this->root;
		size_t index = 0;
		while (1)
		{
			auto it = std::lower_bound(
				current->keys.data(), current->keys.data() + current->count, key,
				[&cmp](const typename LeafNodeT::Cell *a, const T &b)
			{
				return cmp(a->value, b);
			});
			index = it - current->keys.data();
			if (index >= current->count)
				return end();
			if (current->is_leaf)
				break;
			current = static_cast<InternalNodeT *>(current)->subs[index];
		}
		return Iterator(static_cast<LeafNodeT *>(current), static_cast<uint8_t>(index));
	}

	template <typename T, typename Compare = std::less<>>
	Iterator upperBound(const T &key, const Compare &cmp = Compare()) const
	{
		return lowerBound(key, [&cmp](const V &value, const T &query)
		{
			return !cmp(query, value);
		});
	}

	template <typename T, typename Compare = std::less<>>
	Iterator find(const T &key, const Compare &cmp = Compare()) const
	{
		auto it = lowerBound(key, cmp);
		return it != end() && !cmp(key, *it) ? it : end();
	}

	// Equivalent keys are allowed. Insert before the first equivalent element.
	template <typename Compare = std::less<V>>
	Iterator insert(V value, const Compare &cmp = Compare())
	{
		auto it = lowerBound(value, cmp);
		auto cell = std::make_unique<typename LeafNodeT::Cell>(std::move(value));
		auto base_it = it.toBaseIter();
		base_it = this->insertLeaf(base_it.node, base_it.index, cell.get());
		cell.release();
		return Iterator(base_it.node, base_it.index);
	}

	// Only the erased iterator is invalidated. The successor may change leaves.
	Iterator erase(Iterator it)
	{
		assert(!it.isNull());
		auto pos = it.toBaseIter();
		++it;
		this->eraseLeaf(pos.node, pos.index);
		return it;
	}
};
