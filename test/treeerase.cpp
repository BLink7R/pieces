#include <gtest/gtest.h>

#include <memory>
#include <random>
#include <set>
#include <vector>

#include "gb+tree.hpp"

namespace {
template <uint8_t N>
class CheckedSet : public OrderedSet<int, N>
{
	using Base = OrderedSet<int, N>;
	using typename Base::NodeT;
	using typename Base::InternalNodeT;
	using typename Base::LeafNodeT;

	void checkNode(NodeT *node, int depth, int &leafDepth, LeafNodeT *&prev) const
	{
		ASSERT_LE(node->count, 2 * N - 1);
		if (node != this->root)
			ASSERT_GE(node->count, N);
		if (node->is_leaf)
		{
			auto *leaf = static_cast<LeafNodeT *>(node);
			if (leafDepth < 0)
				leafDepth = depth;
			ASSERT_EQ(depth, leafDepth);
			ASSERT_EQ(leaf->prev.asNormal(), prev);
			if (prev)
				ASSERT_EQ(prev->next.asNormal(), leaf);
			else
				ASSERT_EQ(this->first, leaf);
			prev = leaf;
			for (int i = 0; i < leaf->count; ++i)
			{
				ASSERT_EQ(leaf->get(i)->node, leaf);
				ASSERT_EQ(leaf->get(i)->index, i);
			}
			return;
		}
		ASSERT_GE(node->count, 2);
		for (int i = 0; i < node->count; ++i)
		{
			auto *child = static_cast<InternalNodeT *>(node)->subs[i];
			ASSERT_EQ(child->parent, node);
			ASSERT_EQ(child->index, i);
			ASSERT_GT(child->count, 0);
			ASSERT_EQ(node->keys[i], child->keys[child->count - 1]);
			checkNode(child, depth + 1, leafDepth, prev);
		}
	}

public:
	void check(const std::multiset<int> &expected) const
	{
		ASSERT_EQ(this->size(), expected.size());
		ASSERT_EQ(this->root->parent, nullptr);
		LeafNodeT *prev = nullptr;
		int leafDepth = -1;
		checkNode(this->root, 0, leafDepth, prev);
		ASSERT_EQ(prev, this->last);
		ASSERT_EQ(this->last->next.asSpecial()->node, this->last);
		auto it = this->begin();
		for (int value : expected)
		{
			ASSERT_NE(it, this->end());
			ASSERT_EQ(*it, value);
			++it;
		}
		ASSERT_EQ(it, this->end());
		for (auto r = expected.rbegin(); r != expected.rend(); ++r)
			ASSERT_EQ(*--it, *r);
		ASSERT_EQ(it, this->begin());
	}
};

TEST(TreeEraseTest, BorrowFromEitherSiblingKeepsCellAddresses)
{
	for (bool fromLeft : {false, true})
	{
		CheckedSet<2> tree;
		for (int i = 1; i <= 4; ++i)
			tree.insert(i);
		auto two = tree.find(2);
		auto three = tree.find(3);
		// Starting leaves [1,2] [3,4]. Overflow neither leaf, then underfill one.
		tree.insert(fromLeft ? 0 : 5);
		tree.erase(tree.find(fromLeft ? 4 : 1));
		tree.check(fromLeft ? std::multiset<int>{0, 1, 2, 3} : std::multiset<int>{2, 3, 4, 5});
		EXPECT_EQ(tree.find(2), two);
		EXPECT_EQ(tree.find(3), three);
		EXPECT_EQ(++two, three);
	}
}

TEST(TreeEraseTest, EraseDestroysOnlyRemovedValue)
{
	OrderedSet<std::shared_ptr<int>, 2> tree;
	auto value = std::make_shared<int>(1);
	std::weak_ptr<int> weak = value;
	auto it = tree.insert(std::move(value));
	tree.insert(std::make_shared<int>(2));
	ASSERT_FALSE(weak.expired());
	tree.erase(it);
	EXPECT_TRUE(weak.expired());
	ASSERT_EQ(tree.size(), 1u);
	EXPECT_EQ(**tree.begin(), 2);
}

TEST(TreeEraseTest, PinnedCellsSurviveMergesAndRootCollapse)
{
	CheckedSet<2> tree;
	auto end = tree.end();
	for (bool front : {true, false})
	{
		std::vector<CheckedSet<2>::Iterator> pinned;
		std::multiset<int> expected;
		for (int i = 0; i < 256; ++i)
		{
			pinned.push_back(tree.insert(i));
			expected.insert(i);
		}
		for (int i = 0; i < 256; ++i)
		{
			int key = front ? i : 255 - i;
			ASSERT_EQ(tree.find(key), pinned[key]);
			auto next = tree.erase(pinned[key]);
			ASSERT_EQ(next, front && key < 255 ? pinned[key + 1] : end);
			expected.erase(key);
			tree.check(expected);
		}
		EXPECT_EQ(tree.begin(), end);
	}
}

template <uint8_t N>
void exerciseMixedEdits()
{
	CheckedSet<N> tree;
	std::multiset<int> expected;
	std::mt19937 rng(42);
	for (int step = 0; step < 4000; ++step)
	{
		int key = rng() % 173;
		if (expected.empty() || rng() % 2 == 0)
		{
			tree.insert(key);
			expected.insert(key);
		}
		else
		{
			auto pos = expected.lower_bound(key);
			auto it = tree.lowerBound(key);
			if (pos == expected.end())
			{
				ASSERT_EQ(it, tree.end());
				pos = expected.begin();
				it = tree.begin();
			}
			ASSERT_NE(it, tree.end());
			ASSERT_EQ(*it, *pos);
			auto next = it;
			++next;
			ASSERT_EQ(tree.erase(it), next);
			expected.erase(pos);
		}
		tree.check(expected);
	}
	for (auto it = tree.begin(); it != tree.end();)
		it = tree.erase(it);
	tree.check({});
}

TEST(TreeEraseTest, MixedEditsMatchMultiset)
{
	exerciseMixedEdits<2>();
	exerciseMixedEdits<4>();
	exerciseMixedEdits<8>();
}
}
