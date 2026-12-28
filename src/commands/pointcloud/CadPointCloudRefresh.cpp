#include "CadCommands.hpp"
#include "pointcloud/CadPointCloudView.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <thread>
#include <utility>

namespace {

using RefreshRun = AppCommandState::PointCloudRefreshAsync;

void Start(AppCommandState& st, std::vector<std::string>& log) {
  auto run = std::make_unique<RefreshRun>();
  for (const auto& pc : st.drawing.cadPointClouds)
    if (pc && pc->sampleStale && pc->hasOutOfCoreCache()) {
      run->targets.push_back({pc, nullptr, {}});
      log.push_back("Point cloud " + std::filesystem::u8path(pc->sourcePath).filename().u8string() +
                    " - reading the scan again to bring its preview up to date...");
    }
  if (run->targets.empty())
    return;
  run->thread = std::thread([job = run.get()] {
    for (RefreshRun::Target& t : job->targets)
      t.now = PointCloudReadAgain(*t.was, job->cancelRequested, &t.note);
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudRefreshAsync = std::move(run);
}

}  // namespace

void TickPointCloudRefresh(AppCommandState& st, std::vector<std::string>& log) {
  if (st.pointCloudClassifyAsync)
    return;  // it works on the preview as it is
  if (!st.pointCloudRefreshAsync) {
    Start(st, log);
    return;
  }
  if (!st.pointCloudRefreshAsync->done.load(std::memory_order_acquire))
    return;
  const std::unique_ptr<RefreshRun> run = std::move(st.pointCloudRefreshAsync);
  run->thread.join();
  for (RefreshRun::Target& t : run->targets) {
    // A cloud changed meanwhile, or in a drawing that is not the active one now, is still marked: it gets another turn.
    auto& clouds = st.drawing.cadPointClouds;
    const auto at = std::find(clouds.begin(), clouds.end(), t.was);
    if (at == clouds.end())
      continue;
    const std::string name = "Point cloud " + std::filesystem::u8path(t.was->sourcePath).filename().u8string() + " - ";
    if (!t.now) {
      auto asItWas = std::make_shared<CadPointCloud>(*t.was);
      asItWas->sampleStale = false;  // or it would be tried forever
      t.now = std::move(asItWas);
      log.push_back(name + "its preview could not be brought up to date: " + t.note);
    } else {
      if (!t.note.empty())
        log.push_back(name + t.note);
      log.push_back(name + (t.now->pointsXyz.empty() ? "none of its points are shown." : "its preview is up to date."));
    }
    *at = std::move(t.now);
    BumpCadGpuCache(st);
  }
}
