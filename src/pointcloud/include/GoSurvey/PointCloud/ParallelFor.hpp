#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

/// Calls \p each(i) for every i below \p count, on as many threads as there are processors, \p grain at a time. The calls
/// are in no order; none may touch what another does. Returns when all are done. What a call throws comes
/// out of here, and the calls not yet made are left out.
template <class Each>
void ParallelFor(std::size_t count, std::size_t grain, const Each& each) {
  std::atomic<std::size_t> next{0};
  std::exception_ptr thrown;
  std::mutex throwing;
  const auto work = [&] {
    try {
      for (std::size_t first = next.fetch_add(grain); first < count; first = next.fetch_add(grain))
        for (std::size_t i = first; i < std::min(first + grain, count); ++i)
          each(i);
    } catch (...) {
      const std::lock_guard<std::mutex> lock(throwing);
      thrown = std::current_exception();
      next.store(count);
    }
  };
  const std::size_t wanted = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), (count + grain - 1) / grain);
  std::vector<std::thread> helpers;
  helpers.reserve(wanted);
  try {
    while (helpers.size() + 1 < wanted)
      helpers.emplace_back(work);
  } catch (const std::system_error&) {  // no more threads to be had: the ones there are do it all
  }
  work();
  for (std::thread& t : helpers)
    t.join();
  if (thrown)
    std::rethrow_exception(thrown);
}
