#include "experiment.hpp"
#include "fuzztest/fuzztest.h"
#include "gtest/gtest.h"

TEST(Arguments, RejectsTrailingGarbage) {
  EXPECT_FALSE(parse_args("1x", "1", "0"));
  EXPECT_FALSE(parse_args("1", "1x", "0"));
  EXPECT_FALSE(parse_args("1", "1", "0x"));
}

TEST(Arguments, EnforcesLimits) {
  EXPECT_TRUE(parse_args("1", "1", "0"));
  EXPECT_TRUE(parse_args("256", "10000000", "4294967295"));
  EXPECT_FALSE(parse_args("0", "1", "0"));
  EXPECT_FALSE(parse_args("257", "1", "0"));
  EXPECT_FALSE(parse_args("1", "0", "0"));
  EXPECT_FALSE(parse_args("1", "10000001", "0"));
  EXPECT_FALSE(parse_args("1", "1", "4294967296"));
  EXPECT_FALSE(parse_args("1", "1", "-1"));
  EXPECT_FALSE(parse_args("1", "1", ""));
}

void RoundTripsValidInputs(int blocks, int samples, unsigned seed) {
  auto args = parse_args(std::to_string(blocks), std::to_string(samples),
                         std::to_string(seed));
  ASSERT_TRUE(args);
  EXPECT_EQ(args->blocks, blocks);
  EXPECT_EQ(args->samples, samples);
  EXPECT_EQ(args->seed, seed);
}
FUZZ_TEST(Arguments, RoundTripsValidInputs)
    .WithDomains(fuzztest::InRange(1, 256), fuzztest::InRange(1, 10000000),
                 fuzztest::Arbitrary<unsigned>());
