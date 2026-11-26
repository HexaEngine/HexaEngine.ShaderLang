#include <gtest/gtest.h>
#include "utils/dense_set.hpp"

namespace
{
	struct HighBitHash
	{
		size_t operator()(size_t value) const
		{
			return value | (size_t{1} << (std::numeric_limits<size_t>::digits - 1));
		}
	};
}

TEST(DenseSetTest, FindsHighBitHashesAfterRehash)
{
	HXSL::dense_set<size_t, HighBitHash> values;
	EXPECT_TRUE(values.insert(1).second);
	EXPECT_FALSE(values.insert(1).second);
	values.reserve(32);
	EXPECT_TRUE(values.contains(1));
	values.erase(1);
	EXPECT_TRUE(values.empty());
}
