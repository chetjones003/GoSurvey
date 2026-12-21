// Issue #1784 / ADR-0020: drainage grading. See gradingdrainage.hpp.

#include <GoSurvey/Terrain/gradingdrainage.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <queue>
#include <utility>

namespace GoSurvey::Terrain {

// Named, not anonymous: unity builds merge this file with the other terrain sources.
namespace drainage_detail {

constexpr double kHuberFt = 0.02;          ///< earthwork counts |cut or fill| smoothly below this depth
constexpr double kChangeWeight = 0.05;     ///< per ft: how much moving a point costs beside the earthwork it saves
constexpr double kSmoothWeight = 20.0;     ///< the bending cost at full smoothness
constexpr int kMemory = 8;                 ///< L-BFGS history
constexpr int kInnerIterations = 400;
constexpr double kPi = 3.14159265358979323846;

std::vector<std::vector<int>> Neighbours(size_t n, const std::vector<std::uint32_t>& triangles) {
  std::vector<std::vector<int>> adj(n);
  const auto link = [&adj](std::uint32_t a, std::uint32_t b) {
    if (std::find(adj[a].begin(), adj[a].end(), static_cast<int>(b)) == adj[a].end()) {
      adj[a].push_back(static_cast<int>(b));
      adj[b].push_back(static_cast<int>(a));
    }
  };
  for (size_t t = 0; t + 2 < triangles.size(); t += 3) {
    link(triangles[t], triangles[t + 1]);
    link(triangles[t + 1], triangles[t + 2]);
    link(triangles[t + 2], triangles[t]);
  }
  return adj;
}

// A condition value = sum(a * z) + c, in feet: it must be >= 0, or == 0 when eq.
struct Row {
  enum class Kind : std::uint8_t { Flow, Slope, Rule, Net };
  std::vector<std::pair<int, double>> terms;  // over all nodes; held nodes fold into c later
  double c = 0.0;
  bool eq = false;
  Kind kind = Kind::Rule;
};

// The plane's gradient through triangle (a, b, c) as weights on its three elevations: gx = sum(wx * z).
bool Gradient(const DrainageNode& a, const DrainageNode& b, const DrainageNode& c, double wx[3], double wy[3],
              double* area) {
  const double det = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
  if (std::abs(det) < 1e-9) return false;
  // gx = ((zb - za)(yc - ya) - (zc - za)(yb - ya)) / det; gy = ((zc - za)(xb - xa) - (zb - za)(xc - xa)) / det
  wx[1] = (c.y - a.y) / det;
  wx[2] = -(b.y - a.y) / det;
  wx[0] = -wx[1] - wx[2];
  wy[1] = -(c.x - a.x) / det;
  wy[2] = (b.x - a.x) / det;
  wy[0] = -wy[1] - wy[2];
  *area = std::abs(det) / 2.0;
  return true;
}

class Problem {
public:
  Problem(const std::vector<DrainageNode>& nodes, const std::vector<std::uint32_t>& triangles,
          const DrainageGradingSettings& settings)
      : nodes_(nodes), settings_(settings), adj_(Neighbours(nodes.size(), triangles)) {
    for (const auto& n : nodes_) totalArea_ += n.area;
    if (totalArea_ <= 0.0) totalArea_ = 1.0;
    varOf_.assign(nodes_.size(), -1);
    for (size_t i = 0; i < nodes_.size(); ++i)
      if (!(nodes_[i].low == nodes_[i].high)) {
        varOf_[i] = static_cast<int>(free_.size());
        free_.push_back(static_cast<int>(i));
      }
  }

  void Add(Row row) {
    // Fold held nodes into the constant so the row is over free variables only.
    std::vector<std::pair<int, double>> free;
    for (const auto& [node, w] : row.terms) {
      if (varOf_[static_cast<size_t>(node)] < 0) row.c += w * nodes_[static_cast<size_t>(node)].low;
      else free.emplace_back(varOf_[static_cast<size_t>(node)], w);
    }
    if (free.empty()) {
      held_.push_back(std::move(row));  // nothing can move it; judged as it stands
      return;
    }
    row.terms = std::move(free);
    rows_.push_back(std::move(row));
  }

  size_t Size() const { return free_.size(); }
  const std::vector<Row>& Rows() const { return rows_; }

  // Every node's elevation, with \p x giving the free ones.
  std::vector<double> Elevations(const std::vector<double>& x) const {
    std::vector<double> z(nodes_.size());
    for (size_t i = 0; i < nodes_.size(); ++i) z[i] = varOf_[i] < 0 ? nodes_[i].low : x[static_cast<size_t>(varOf_[i])];
    return z;
  }

  std::vector<double> Start() const {
    std::vector<double> x(free_.size());
    for (size_t k = 0; k < free_.size(); ++k) {
      const auto& n = nodes_[static_cast<size_t>(free_[k])];
      x[k] = std::clamp(n.z, n.low, n.high);
    }
    return x;
  }

  static double Value(const Row& r, const std::vector<double>& x) {
    double v = r.c;
    for (const auto& [k, w] : r.terms) v += w * x[static_cast<size_t>(k)];
    return v;
  }

  // The objective (earthwork, change and bending) per unit area, and its gradient.
  double Objective(const std::vector<double>& x, std::vector<double>* g) const {
    const std::vector<double> z = Elevations(x);
    double f = 0.0;
    std::fill(g->begin(), g->end(), 0.0);
    const double smooth = kSmoothWeight * std::clamp(settings_.smoothness, 0.0, 1.0);
    std::vector<double> dz(nodes_.size(), 0.0);  // d f / d z for every node
    for (size_t i = 0; i < nodes_.size(); ++i) {
      const auto& n = nodes_[i];
      const double d = z[i] - n.groundZ;
      const double r = std::sqrt(d * d + kHuberFt * kHuberFt);
      f += n.area * (r - kHuberFt);
      dz[i] += n.area * d / r;
      const double m = z[i] - n.z;
      f += kChangeWeight * n.area * m * m;
      dz[i] += 2.0 * kChangeWeight * n.area * m;
      if (smooth > 0.0 && !adj_[i].empty()) {
        // Umbrella Laplacian: how far the point sits from the mean of its neighbours.
        double mean = 0.0;
        for (const int j : adj_[i]) mean += z[static_cast<size_t>(j)];
        const double k = static_cast<double>(adj_[i].size());
        mean /= k;
        const double lap = z[i] - mean;
        f += smooth * n.area * lap * lap;
        dz[i] += 2.0 * smooth * n.area * lap;
        for (const int j : adj_[i]) dz[static_cast<size_t>(j)] -= 2.0 * smooth * n.area * lap / k;
      }
    }
    for (size_t i = 0; i < nodes_.size(); ++i)
      if (varOf_[i] >= 0) (*g)[static_cast<size_t>(varOf_[i])] = dz[i] / totalArea_;
    return f / totalArea_;
  }

  // The augmented Lagrangian: objective plus each row's penalty at multipliers \p lambda and weight \p mu.
  double Lagrangian(const std::vector<double>& x, const std::vector<double>& lambda, double mu,
                    std::vector<double>* g) const {
    double f = Objective(x, g);
    for (size_t r = 0; r < rows_.size(); ++r) {
      const Row& row = rows_[r];
      const double v = Value(row, x);
      double slope = 0.0;
      if (row.eq || v < lambda[r] / mu) {
        f += -lambda[r] * v + 0.5 * mu * v * v;
        slope = -lambda[r] + mu * v;
      } else {
        f += -lambda[r] * lambda[r] / (2.0 * mu);
      }
      if (slope != 0.0)
        for (const auto& [k, w] : row.terms) (*g)[static_cast<size_t>(k)] += slope * w;
    }
    return f;
  }

  double Earthwork(const std::vector<double>& z, double* net) const {
    double work = 0.0;
    *net = 0.0;
    for (size_t i = 0; i < nodes_.size(); ++i) {
      const double d = z[i] - nodes_[i].groundZ;
      work += nodes_[i].area * std::abs(d);
      *net += nodes_[i].area * d;
    }
    return work;
  }

  double Miss(const Row& r, double v) const { return r.eq ? std::abs(v) : std::max(0.0, -v); }
  const std::vector<Row>& Held() const { return held_; }
  double TotalArea() const { return totalArea_; }

private:
  const std::vector<DrainageNode>& nodes_;
  DrainageGradingSettings settings_;
  std::vector<std::vector<int>> adj_;
  std::vector<int> varOf_, free_;
  std::vector<Row> rows_, held_;
  double totalArea_ = 0.0;
};

// Minimises \p fg from \p x by L-BFGS with a backtracking line search.
template <typename F>
void Minimise(const F& fg, std::vector<double>& x) {
  const size_t n = x.size();
  std::vector<double> g(n), gNew(n), xNew(n), d(n);
  std::deque<std::vector<double>> s, y;
  std::deque<double> rho;
  double f = fg(x, &g);
  for (int it = 0; it < kInnerIterations; ++it) {
    // Two-loop recursion for the search direction.
    d = g;
    std::vector<double> alpha(s.size());
    for (size_t k = s.size(); k-- > 0;) {
      double dot = 0.0;
      for (size_t i = 0; i < n; ++i) dot += s[k][i] * d[i];
      alpha[k] = rho[k] * dot;
      for (size_t i = 0; i < n; ++i) d[i] -= alpha[k] * y[k][i];
    }
    if (!s.empty()) {
      double yy = 0.0, sy = 0.0;
      for (size_t i = 0; i < n; ++i) {
        yy += y.back()[i] * y.back()[i];
        sy += s.back()[i] * y.back()[i];
      }
      const double scale = yy > 0.0 ? sy / yy : 1.0;
      for (double& v : d) v *= scale;
    }
    for (size_t k = 0; k < s.size(); ++k) {
      double dot = 0.0;
      for (size_t i = 0; i < n; ++i) dot += y[k][i] * d[i];
      const double beta = rho[k] * dot;
      for (size_t i = 0; i < n; ++i) d[i] += s[k][i] * (alpha[k] - beta);
    }
    double slope = 0.0, gNorm = 0.0;
    for (size_t i = 0; i < n; ++i) {
      d[i] = -d[i];
      slope += d[i] * g[i];
      gNorm = std::max(gNorm, std::abs(g[i]));
    }
    if (gNorm < 1e-9) break;
    if (slope >= 0.0) {  // not a descent direction: restart from steepest descent
      s.clear();
      y.clear();
      rho.clear();
      for (size_t i = 0; i < n; ++i) d[i] = -g[i];
      slope = 0.0;
      for (size_t i = 0; i < n; ++i) slope += d[i] * g[i];
    }
    double step = 1.0, fNew = 0.0;
    bool moved = false;
    for (int ls = 0; ls < 40; ++ls, step *= 0.5) {
      for (size_t i = 0; i < n; ++i) xNew[i] = x[i] + step * d[i];
      fNew = fg(xNew, &gNew);
      if (fNew <= f + 1e-4 * step * slope) {
        moved = true;
        break;
      }
    }
    if (!moved) break;
    std::vector<double> sk(n), yk(n);
    double sy = 0.0;
    for (size_t i = 0; i < n; ++i) {
      sk[i] = xNew[i] - x[i];
      yk[i] = gNew[i] - g[i];
      sy += sk[i] * yk[i];
    }
    const bool done = std::abs(f - fNew) <= 1e-12 * std::max(1.0, std::abs(f));
    x.swap(xNew);
    g.swap(gNew);
    f = fNew;
    if (sy > 1e-16) {
      s.push_back(std::move(sk));
      y.push_back(std::move(yk));
      rho.push_back(1.0 / sy);
      if (s.size() > kMemory) {
        s.pop_front();
        y.pop_front();
        rho.pop_front();
      }
    }
    if (done) break;
  }
}

}  // namespace drainage_detail

DrainageFlowTree BuildDrainageFlowTree(const std::vector<DrainageNode>& nodes,
                                       const std::vector<std::uint32_t>& triangles) {
  using namespace drainage_detail;
  const size_t n = nodes.size();
  DrainageFlowTree tree;
  tree.next.assign(n, -1);
  tree.length.assign(n, 0.0);
  tree.outletOf.assign(n, -1);
  const auto adj = Neighbours(n, triangles);
  std::vector<double> dist(n, std::numeric_limits<double>::infinity());
  using Item = std::pair<double, int>;
  std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
  for (size_t i = 0; i < n; ++i)
    if (nodes[i].outlet) {
      dist[i] = 0.0;
      tree.outletOf[i] = static_cast<int>(i);
      open.emplace(0.0, static_cast<int>(i));
    }
  while (!open.empty()) {
    const auto [d, u] = open.top();
    open.pop();
    if (d > dist[static_cast<size_t>(u)]) continue;
    const int group = nodes[static_cast<size_t>(tree.outletOf[static_cast<size_t>(u)])].areaGroup;
    for (const int v : adj[static_cast<size_t>(u)]) {
      const auto& nv = nodes[static_cast<size_t>(v)];
      if (nv.outlet || (nv.areaGroup >= 0 && nv.areaGroup != group)) continue;
      const double length = std::hypot(nv.x - nodes[static_cast<size_t>(u)].x, nv.y - nodes[static_cast<size_t>(u)].y);
      if (d + length < dist[static_cast<size_t>(v)]) {
        dist[static_cast<size_t>(v)] = d + length;
        tree.next[static_cast<size_t>(v)] = u;
        tree.length[static_cast<size_t>(v)] = length;
        tree.outletOf[static_cast<size_t>(v)] = tree.outletOf[static_cast<size_t>(u)];
        open.emplace(d + length, v);
      }
    }
  }
  for (size_t i = 0; i < n; ++i)
    if (tree.outletOf[i] < 0) tree.unreachable.push_back(static_cast<int>(i));
  return tree;
}

DrainageGradingResult SolveDrainageGrading(const std::vector<DrainageNode>& nodes,
                                           const std::vector<std::uint32_t>& triangles,
                                           const std::vector<DrainageLinearRule>& rules,
                                           const DrainageGradingSettings& settings, const std::atomic<bool>* cancel,
                                           const std::function<void(const DrainageGradingStep&)>& onStep) {
  using namespace drainage_detail;
  DrainageGradingResult result;
  for (const auto& n : nodes)
    if (!std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.z) || !std::isfinite(n.groundZ) ||
        n.low > n.high) {
      result.message = "a point has no usable position, elevation or limits.";
      return result;
    }
  if (triangles.size() % 3 != 0) {
    result.message = "the triangles are malformed.";
    return result;
  }
  for (const auto i : triangles)
    if (i >= nodes.size()) {
      result.message = "a triangle names a point that does not exist.";
      return result;
    }
  result.tree = BuildDrainageFlowTree(nodes, triangles);
  const DrainageFlowTree& tree = result.tree;

  Problem problem(nodes, triangles, settings);
  // Flow: each point stands at least the valley grade above the neighbour it drains through.
  for (size_t i = 0; i < nodes.size(); ++i)
    if (tree.next[i] >= 0) {
      Row row;
      row.kind = Row::Kind::Flow;
      row.terms = {{static_cast<int>(i), 1.0}, {tree.next[i], -1.0}};
      row.c = -settings.valleyGrade * tree.length[i];
      problem.Add(std::move(row));
    }
  // Slopes, per triangle. Rows are scaled by the triangle's size, so a miss reads as feet across it.
  const double cosEighth = std::cos(kPi / 8.0);
  struct Divide {  // a triangle whose corners drain different ways: its fall is set after a first solve
    int v[3];
    double wx[3], wy[3], size;
  };
  std::vector<Divide> divides;
  const auto fallRow = [&](const int (&v)[3], const double (&wx)[3], const double (&wy)[3], double size, double fx,
                           double fy) {
    Row row;  // falls along (fx, fy) at least minSlope: -(g . f) - minSlope >= 0
    row.kind = Row::Kind::Slope;
    for (int c = 0; c < 3; ++c) row.terms.emplace_back(v[c], -(fx * wx[c] + fy * wy[c]) * size);
    row.c = -settings.minSlope * size;
    problem.Add(std::move(row));
  };
  for (size_t t = 0; t + 2 < triangles.size(); t += 3) {
    const int v[3] = {static_cast<int>(triangles[t]), static_cast<int>(triangles[t + 1]),
                      static_cast<int>(triangles[t + 2])};
    double wx[3], wy[3], area = 0.0;
    if (!Gradient(nodes[static_cast<size_t>(v[0])], nodes[static_cast<size_t>(v[1])],
                  nodes[static_cast<size_t>(v[2])], wx, wy, &area))
      continue;
    const double size = std::sqrt(2.0 * area);
    if (std::isfinite(settings.maxSlope)) {
      // An octagon inside the circle |gradient| <= max: eight directions, each no steeper than max * cos(pi / 8).
      for (int k = 0; k < 8; ++k) {
        const double ux = std::cos(k * kPi / 4.0), uy = std::sin(k * kPi / 4.0);
        Row row;
        row.kind = Row::Kind::Slope;
        for (int c = 0; c < 3; ++c) row.terms.emplace_back(v[c], -(ux * wx[c] + uy * wy[c]) * size);
        row.c = settings.maxSlope * cosEighth * size;
        problem.Add(std::move(row));
      }
    }
    if (settings.minSlope > 0.0) {
      // The way water crosses this triangle: the mean of its corners' flow directions.
      double fx = 0.0, fy = 0.0;
      int flowing = 0;
      for (const int c : v) {
        const int nx = tree.next[static_cast<size_t>(c)];
        if (nx < 0) continue;
        const double dx = nodes[static_cast<size_t>(nx)].x - nodes[static_cast<size_t>(c)].x;
        const double dy = nodes[static_cast<size_t>(nx)].y - nodes[static_cast<size_t>(c)].y;
        const double len = std::hypot(dx, dy);
        if (len > 0.0) fx += dx / len, fy += dy / len, ++flowing;
      }
      // Corners that disagree (a triangle on a divide, its corners draining to different sides) have no one way to
      // fall. It may fall any way so long as it is not flat, which is not a straight-line condition: it is given the
      // way the first solve tilts it, below.
      const double len = std::hypot(fx, fy);
      if (flowing > 0 && len >= 0.5 * flowing) fallRow(v, wx, wy, size, fx / len, fy / len);
      else divides.push_back({{v[0], v[1], v[2]}, {wx[0], wx[1], wx[2]}, {wy[0], wy[1], wy[2]}, size});
    }
  }
  // Bounds and rules.
  for (size_t i = 0; i < nodes.size(); ++i) {
    if (nodes[i].low == nodes[i].high) continue;
    if (std::isfinite(nodes[i].low)) problem.Add({{{static_cast<int>(i), 1.0}}, -nodes[i].low, false, Row::Kind::Rule});
    if (std::isfinite(nodes[i].high)) problem.Add({{{static_cast<int>(i), -1.0}}, nodes[i].high, false, Row::Kind::Rule});
  }
  for (const auto& rule : rules) {
    if (rule.low == rule.high) {
      problem.Add({rule.terms, -rule.low, true, Row::Kind::Rule});
      continue;
    }
    if (std::isfinite(rule.low)) problem.Add({rule.terms, -rule.low, false, Row::Kind::Rule});
    if (std::isfinite(rule.high)) {
      Row row{rule.terms, rule.high, false, Row::Kind::Rule};
      for (auto& term : row.terms) term.second = -term.second;
      problem.Add(std::move(row));
    }
  }
  if (settings.holdNet) {
    // Net over the points' areas, per unit area so its miss reads as an average depth in feet.
    Row row;
    row.kind = Row::Kind::Net;
    row.eq = true;
    double ground = 0.0;
    for (size_t i = 0; i < nodes.size(); ++i) {
      row.terms.emplace_back(static_cast<int>(i), nodes[i].area / problem.TotalArea());
      ground += nodes[i].area * nodes[i].groundZ;
    }
    row.c = -(settings.targetNetFt3 + ground) / problem.TotalArea();
    problem.Add(std::move(row));
  }

  std::vector<double> x = problem.Start();
  const auto& rows = problem.Rows();
  std::vector<double> lambda;
  double mu = 10.0;
  const auto measure = [&](const std::vector<double>& at) {
    double worst = 0.0;
    for (const Row& r : rows) worst = std::max(worst, problem.Miss(r, Problem::Value(r, at)));
    return worst;
  };
  // Augmented Lagrangian rounds from x as it stands, over every row added so far.
  const auto solve = [&] {
    lambda.resize(rows.size(), 0.0);
    double lastWorst = std::numeric_limits<double>::infinity();
    for (int round = 1; round <= std::max(1, settings.maxRounds); ++round) {
      if (cancel && cancel->load()) {
        result.cancelled = true;
        return;
      }
      if (problem.Size() > 0)
        Minimise(
            [&](const std::vector<double>& at, std::vector<double>* g) { return problem.Lagrangian(at, lambda, mu, g); },
            x);
      const double worst = measure(x);
      ++result.rounds;
      if (onStep) {
        DrainageGradingStep step;
        step.round = result.rounds;
        step.earthworkFt3 = problem.Earthwork(problem.Elevations(x), &step.netFt3);
        step.worstMissFt = worst;
        onStep(step);
      }
      if (worst <= kDrainageToleranceFt * 0.1) return;
      for (size_t r = 0; r < rows.size(); ++r) {
        const double v = Problem::Value(rows[r], x);
        lambda[r] = rows[r].eq ? lambda[r] - mu * v : std::max(0.0, lambda[r] - mu * v);
      }
      if (worst > 0.25 * lastWorst) mu = std::min(mu * 4.0, 1e7);
      lastWorst = worst;
    }
  };
  solve();
  // A divide triangle the solve left flatter than the least slope is held to fall the way it now tilts (toward its
  // lowest corner when it is dead flat), and the solve goes on from there.
  if (settings.minSlope > 0.0 && !result.cancelled) {
    const std::vector<double> z = problem.Elevations(x);
    size_t added = 0;
    for (const Divide& d : divides) {
      double gx = 0.0, gy = 0.0;
      for (int c = 0; c < 3; ++c) gx += d.wx[c] * z[static_cast<size_t>(d.v[c])], gy += d.wy[c] * z[static_cast<size_t>(d.v[c])];
      const double fall = std::hypot(gx, gy);
      if (fall >= settings.minSlope) continue;
      double fx = -gx, fy = -gy;
      if (fall < 1e-9) {
        int low = 0;
        for (int c = 1; c < 3; ++c)
          if (z[static_cast<size_t>(d.v[c])] < z[static_cast<size_t>(d.v[low])]) low = c;
        const auto& at = nodes[static_cast<size_t>(d.v[low])];
        double cx = 0.0, cy = 0.0;
        for (const int c : d.v) cx += nodes[static_cast<size_t>(c)].x / 3.0, cy += nodes[static_cast<size_t>(c)].y / 3.0;
        fx = at.x - cx, fy = at.y - cy;
      }
      const double len = std::hypot(fx, fy);
      if (len <= 0.0) continue;
      fallRow(d.v, d.wx, d.wy, d.size, fx / len, fy / len);
      ++added;
    }
    if (added > 0) solve();
  }

  result.z = problem.Elevations(x);
  result.earthworkFt3 = problem.Earthwork(result.z, &result.netFt3);
  const auto record = [&](const Row& r, double v) {
    const double miss = problem.Miss(r, v);
    switch (r.kind) {
      case Row::Kind::Flow: result.worstFlowMissFt = std::max(result.worstFlowMissFt, miss); break;
      case Row::Kind::Slope: result.worstSlopeMissFt = std::max(result.worstSlopeMissFt, miss); break;
      case Row::Kind::Rule: result.worstRuleMissFt = std::max(result.worstRuleMissFt, miss); break;
      case Row::Kind::Net: result.netMissFt3 = miss * problem.TotalArea(); break;
    }
  };
  for (const Row& r : rows) record(r, Problem::Value(r, x));
  for (const Row& r : problem.Held()) record(r, r.c);
  const bool met = result.worstFlowMissFt <= kDrainageToleranceFt && result.worstSlopeMissFt <= kDrainageToleranceFt &&
                   result.worstRuleMissFt <= kDrainageToleranceFt &&
                   result.netMissFt3 <= kDrainageToleranceFt * problem.TotalArea() && tree.unreachable.empty();
  result.succeeded = met && !result.cancelled;
  if (result.cancelled) result.message = "Stopped.";
  else if (!tree.unreachable.empty())
    result.message = std::to_string(tree.unreachable.size()) + " point(s) have no path to an outlet they may use.";
  else if (!met) result.message = "The conditions cannot all be met; this is the closest it came.";
  else result.message = "Every point drains to an outlet.";
  return result;
}

}  // namespace GoSurvey::Terrain
