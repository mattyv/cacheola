#pragma once

#include <charconv>
#include <optional>
#include <string_view>

struct Arguments {
  int blocks;
  int samples;
  unsigned seed;
};

inline std::optional<Arguments> parse_args(std::string_view blocks,
                                           std::string_view samples,
                                           std::string_view seed) {
  auto decimal = [](std::string_view text, auto &value) {
    if (text.empty())
      return false;
    const auto end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value);
    return ec == std::errc{} && ptr == end;
  };
  Arguments args{};
  if (!decimal(blocks, args.blocks) || args.blocks < 1 || args.blocks > 256 ||
      !decimal(samples, args.samples) || args.samples < 1 ||
      args.samples > 10000000 || !decimal(seed, args.seed))
    return std::nullopt;
  return args;
}
