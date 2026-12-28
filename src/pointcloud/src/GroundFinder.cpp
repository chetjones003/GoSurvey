#include "GoSurvey/PointCloud/GroundFinder.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace pointcloud {

namespace {

constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
constexpr double kMaxCells = 4'000'000.0;
/// A cell this many times steeper than ground can be, below all of its neighbours, is a bad shot and not a hole.
constexpr double kLowOutlierSlope = 5.0;

/// The lowest (or highest) value within \p radius along one line of the grid, each \p step apart. Van Herk's method: the
/// cost does not depend on the radius.
template <class Better>
void SlideLine(double* line, int count, std::size_t step, int radius, Better better, std::vector<double>* work) {
  const int window = 2 * radius + 1;
  const int padded = count + 2 * radius;
  work->resize(static_cast<std::size_t>(padded) * 3);
  double* in = work->data();
  double* fromLeft = in + padded;
  double* fromRight = fromLeft + padded;
  const double worst = better(-1.0, 1.0) ? std::numeric_limits<double>::infinity() : -std::numeric_limits<double>::infinity();
  std::fill(in, in + padded, worst);  // beyond the edge there is nothing to win
  for (int i = 0; i < count; ++i)
    in[radius + i] = line[static_cast<std::size_t>(i) * step];
  const auto pick = [&](double a, double b) { return better(a, b) ? a : b; };
  for (int i = 0; i < padded; ++i)
    fromLeft[i] = i % window == 0 ? in[i] : pick(fromLeft[i - 1], in[i]);
  for (int i = padded - 1; i >= 0; --i)
    fromRight[i] = i == padded - 1 || (i + 1) % window == 0 ? in[i] : pick(fromRight[i + 1], in[i]);
  for (int i = 0; i < count; ++i)
    line[static_cast<std::size_t>(i) * step] = pick(fromRight[i], fromLeft[i + window - 1]);
}

template <class Better>
void Slide(std::vector<double>* z, int cols, int rows, int radius, Better better) {
  std::vector<double> work;
  for (int r = 0; r < rows; ++r)
    SlideLine(z->data() + static_cast<std::size_t>(r) * static_cast<std::size_t>(cols), cols, 1, radius, better, &work);
  for (int c = 0; c < cols; ++c)
    SlideLine(z->data() + c, rows, static_cast<std::size_t>(cols), radius, better, &work);
}

/// Erosion then dilation: takes off everything narrower than the window.
std::vector<double> Opened(std::vector<double> z, int cols, int rows, int radius) {
  Slide(&z, cols, rows, radius, [](double a, double b) { return a < b; });
  Slide(&z, cols, rows, radius, [](double a, double b) { return a > b; });
  return z;
}

/// Fills the empty cells smoothly from the ones around them (Laplace's equation, coarse grid first), so a gap across a
/// slope is filled with the slope.
void FillGaps(std::vector<double>* z, int cols, int rows) {
  const auto at = [](int c, int r, int width) {
    return static_cast<std::size_t>(r) * static_cast<std::size_t>(width) + static_cast<std::size_t>(c);
  };
  if (std::none_of(z->begin(), z->end(), [](double v) { return std::isnan(v); }))
    return;
  if (cols == 1 && rows == 1) {
    (*z)[0] = 0.0;
    return;
  }
  const int halfCols = (cols + 1) / 2, halfRows = (rows + 1) / 2;
  std::vector<double> coarse(static_cast<std::size_t>(halfCols) * static_cast<std::size_t>(halfRows), kNone);
  for (int r = 0; r < halfRows; ++r)
    for (int c = 0; c < halfCols; ++c) {
      double sum = 0.0;
      int n = 0;
      for (int k = 0; k < 4; ++k) {
        const int fc = 2 * c + (k & 1), fr = 2 * r + (k >> 1);
        if (fc < cols && fr < rows && !std::isnan((*z)[at(fc, fr, cols)])) {
          sum += (*z)[at(fc, fr, cols)];
          ++n;
        }
      }
      if (n > 0)
        coarse[at(c, r, halfCols)] = sum / n;
    }
  FillGaps(&coarse, halfCols, halfRows);

  std::vector<std::pair<int, int>> gaps;
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c)
      if (std::isnan((*z)[at(c, r, cols)]))
        gaps.emplace_back(c, r);
  for (const auto& [c, r] : gaps)
    (*z)[at(c, r, cols)] = coarse[at(c / 2, r / 2, halfCols)];
  for (int sweep = 0; sweep < 24; ++sweep)
    for (const auto& [c, r] : gaps) {
      double sum = 0.0;
      int n = 0;
      const auto take = [&](int nc, int nr) {
        if (nc >= 0 && nr >= 0 && nc < cols && nr < rows) {
          sum += (*z)[at(nc, nr, cols)];
          ++n;
        }
      };
      take(c - 1, r);
      take(c + 1, r);
      take(c, r - 1);
      take(c, r + 1);
      (*z)[at(c, r, cols)] = sum / n;
    }
}

}  // namespace

GroundFinder::GroundFinder(double minX, double minY, double maxX, double maxY, double pointSpacing,
                           const GroundSettings& settings)
    : settings_(settings), minX_(minX), minY_(minY) {
  const double width = std::max(0.0, maxX - minX), depth = std::max(0.0, maxY - minY);
  // About forty cells across the widest object, more than one point to a cell, and a grid that fits in memory.
  cell_ = std::max({settings.objectSize / 40.0, 2.0 * pointSpacing, std::sqrt(width * depth / kMaxCells),
                    std::max(width, depth) / kMaxCells});
  if (!(cell_ > 0.0) || !std::isfinite(cell_))
    cell_ = 1.0;
  cols_ = static_cast<int>(width / cell_) + 1;
  rows_ = static_cast<int>(depth / cell_) + 1;
  z_.assign(static_cast<std::size_t>(cols_) * static_cast<std::size_t>(rows_), kNone);
}

void GroundFinder::add(double x, double y, double z) {
  const int c = std::clamp(static_cast<int>((x - minX_) / cell_), 0, cols_ - 1);
  const int r = std::clamp(static_cast<int>((y - minY_) / cell_), 0, rows_ - 1);
  double& lowest = z_[at(c, r)];
  if (!(lowest <= z))  // true for NaN as well
    lowest = z;
}

bool GroundFinder::finish(const std::function<bool()>& stopped) {
  const std::vector<double> lowest = z_;
  if (std::all_of(z_.begin(), z_.end(), [](double v) { return std::isnan(v); }))
    return false;
  FillGaps(&z_, cols_, rows_);

  // A shot far below everything around it would pull the ground down with it.
  std::vector<double> flipped(z_.size());
  std::transform(z_.begin(), z_.end(), flipped.begin(), [](double v) { return -v; });
  const std::vector<double> pits = Opened(flipped, cols_, rows_, 1);
  std::vector<char> notGround(z_.size(), 0);
  for (std::size_t i = 0; i < z_.size(); ++i)
    if (flipped[i] - pits[i] > std::max(kLowOutlierSlope * cell_, 4.0 * settings_.height)) {
      notGround[i] = 1;
      z_[i] = kNone;
    }
  FillGaps(&z_, cols_, rows_);

  const int widest = std::max(1, static_cast<int>(std::ceil(0.5 * settings_.objectSize / cell_)));
  std::vector<double> last = z_;
  for (int radius = 1; radius <= widest; ++radius) {
    if (stopped && stopped())
      return false;
    std::vector<double> opened = Opened(last, cols_, rows_, radius);
    for (std::size_t i = 0; i < z_.size(); ++i)
      if (last[i] - opened[i] > settings_.slope * radius * cell_)
        notGround[i] = 1;
    last = std::move(opened);
  }
  for (std::size_t i = 0; i < z_.size(); ++i)
    z_[i] = notGround[i] ? kNone : lowest[i];
  if (std::all_of(z_.begin(), z_.end(), [](double v) { return std::isnan(v); }))
    return false;
  FillGaps(&z_, cols_, rows_);
  return true;
}

double GroundFinder::groundAt(double x, double y, double* steepness) const {
  const double u = std::clamp((x - minX_) / cell_ - 0.5, 0.0, static_cast<double>(cols_ - 1));
  const double v = std::clamp((y - minY_) / cell_ - 0.5, 0.0, static_cast<double>(rows_ - 1));
  const int c = std::min(static_cast<int>(u), std::max(0, cols_ - 2)), r = std::min(static_cast<int>(v), std::max(0, rows_ - 2));
  const int c1 = std::min(c + 1, cols_ - 1), r1 = std::min(r + 1, rows_ - 1);
  const double fu = u - c, fv = v - r;
  const double a = z_[at(c, r)], b = z_[at(c1, r)], d = z_[at(c, r1)], e = z_[at(c1, r1)];
  *steepness = std::hypot(0.5 * ((b - a) + (e - d)), 0.5 * ((d - a) + (e - b))) / cell_;
  return (a * (1.0 - fu) + b * fu) * (1.0 - fv) + (d * (1.0 - fu) + e * fu) * fv;
}

bool GroundFinder::isGround(double x, double y, double z) const {
  double steepness = 0.0;
  const double off = z - groundAt(x, y, &steepness);
  // The lowest point of a cell on a slope is below its middle, by up to half a cell's rise.
  return std::fabs(off) <= settings_.height + steepness * cell_;
}

}  // namespace pointcloud
