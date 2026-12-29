#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

/// Calls \p each(i) for every i below \p count, on as many threads as there are processors, \p grain at a time. The calls
/// are in no order; none may touch what another does. Returns when all are done.
template <class Each>
void ParallelFor(std::size_t count, std::size_t grain, const Each& each) {
  std::atomic<std::size_t> next{0};
  const auto work = [&] {
    for (std::size_t first = next.fetch_add(grain); first < count; first = next.fetch_add(grain))
      for (std::size_t i = first; i < std::min(first + grain, count); ++i)
        each(i);
  };
  const std::size_t wanted = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), (count + grain - 1) / grain);
  std::vector<std::thread> helpers;
  for (std::size_t i = 1; i < wanted; ++i)
    helpers.emplace_back(work);
  work();
  for (std::thread& t : helpers)
    t.join();
}
