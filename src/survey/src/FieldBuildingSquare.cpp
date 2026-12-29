#include "FieldBuildingSquare.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <queue>
#include <utility>

namespace GoSurvey::Survey::f2f::detail {

namespace {

constexpr double kSqPi = 3.14159265358979323846;
constexpr double kSqRadToDeg = 180.0 / kSqPi;
constexpr double kSqMinEdgeLen = 1e-6;
constexpr double kSqMinLineCross = 0.15;  // ~8.6 deg minimum angle between two distinct wing constraints

struct DisjointSet {
  std::vector<std::size_t> parent;

  explicit DisjointSet(std::size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }

  std::size_t find(std::size_t x) {
    while (parent[x] != x) {
      parent[x] = parent[parent[x]];
      x = parent[x];
    }
    return x;
  }

  void unite(std::size_t a, std::size_t b) {
    a = find(a);
    b = find(b);
    if (a != b) parent[b] = a;
  }
};

struct LinearConstraint {
  double nx = 0.0;
  double ny = 0.0;
  double d = 0.0;  // nx * x + ny * y = d
};

struct CornerMetrics {
  bool valid = false;
  std::size_t inEdge = 0;
  std::size_t outEdge = 0;
  double cornerAngleDeg = 180.0;  // 90 = right angle, 180 = straight wall
  double dev90Deg = 90.0;
  double dev180Deg = 0.0;
};

struct SolveOutput {
  std::vector<PlanPoint> adjusted;
  std::vector<int> edgeComp;
  std::vector<char> edgeActive;
  bool parityConflict = false;
  std::size_t conflictCorner = std::numeric_limits<std::size_t>::max();
};

/// Solves exact closed-form orthogonal least squares for the active near-90° corner set.
/// Vertices marked non-zero in \p pinned (flagged out-of-tolerance corners and PC..PT arc endpoints)
/// stay fixed at their exact surveyed coordinates.
SolveOutput SolveOrthogonalSystem(const std::vector<PlanPoint>& pts, bool closed,
                                  const std::vector<CornerMetrics>& corners,
                                  const std::vector<char>& active90,
                                  const std::vector<char>& collinear,
                                  const std::vector<char>& edgeUsable,
                                  const std::vector<char>& pinned) {
  const std::size_t n = pts.size();
  const std::size_t m = closed ? n : (n > 0 ? n - 1 : 0);
  SolveOutput out;
  out.adjusted = pts;
  out.edgeComp.assign(m, -1);
  out.edgeActive.assign(m, 0);

  // Build adjacency between edges via active90 (parity flip = 1) and collinear (parity flip = 0) corners.
  struct EdgeLink {
    std::size_t toEdge = 0;
    std::size_t cornerIdx = 0;
    int flip = 0;
  };
  std::vector<std::vector<EdgeLink>> adj(m);
  std::vector<char> seedEdge(m, 0);

  for (std::size_t i = 0; i < n; ++i) {
    if (!corners[i].valid) continue;
    const std::size_t e1 = corners[i].inEdge;
    const std::size_t e2 = corners[i].outEdge;
    if (!edgeUsable[e1] || !edgeUsable[e2]) continue;
    if (active90[i]) {
      adj[e1].push_back({e2, i, 1});
      adj[e2].push_back({e1, i, 1});
      seedEdge[e1] = 1;
      seedEdge[e2] = 1;
    } else if (collinear[i]) {
      adj[e1].push_back({e2, i, 0});
      adj[e2].push_back({e1, i, 0});
    }
  }

  // BFS each connected component starting only from edges incident to at least one active90 corner.
  std::vector<int> parity(m, -1);
  int compCount = 0;
  for (std::size_t start = 0; start < m; ++start) {
    if (!seedEdge[start] || out.edgeComp[start] >= 0) continue;
    const int cid = compCount++;
    std::queue<std::size_t> q;
    out.edgeComp[start] = cid;
    parity[start] = 0;
    out.edgeActive[start] = 1;
    q.push(start);

    while (!q.empty()) {
      const std::size_t e = q.front();
      q.pop();
      for (const EdgeLink& link : adj[e]) {
        const int wantParity = parity[e] ^ link.flip;
        if (out.edgeComp[link.toEdge] < 0) {
          out.edgeComp[link.toEdge] = cid;
          parity[link.toEdge] = wantParity;
          out.edgeActive[link.toEdge] = 1;
          q.push(link.toEdge);
        } else if (parity[link.toEdge] != wantParity) {
          // Parity contradiction (e.g. odd cycle of 90° corners): drop the worst-deviation active90 corner in this
          // component and retry.
          out.parityConflict = true;
          double worstDev = -1.0;
          std::size_t worstCorner = link.cornerIdx;
          for (std::size_t ci = 0; ci < n; ++ci) {
            if (!active90[ci]) continue;
            if (out.edgeComp[corners[ci].inEdge] == cid || out.edgeComp[corners[ci].outEdge] == cid) {
              if (corners[ci].dev90Deg > worstDev) {
                worstDev = corners[ci].dev90Deg;
                worstCorner = ci;
              }
            }
          }
          out.conflictCorner = worstCorner;
          return out;
        }
      }
    }
  }

  if (compCount == 0) return out;

  // Collect per-vertex linear constraints from each orthogonal component.
  std::vector<std::vector<LinearConstraint>> vertConstraints(n);

  for (int cid = 0; cid < compCount; ++cid) {
    DisjointSet vGroups(n);  // parity 0 edges share constant v = -sin(theta)*x + cos(theta)*y
    DisjointSet uGroups(n);  // parity 1 edges share constant u =  cos(theta)*x + sin(theta)*y
    std::vector<char> inV(n, 0);
    std::vector<char> inU(n, 0);

    for (std::size_t e = 0; e < m; ++e) {
      if (out.edgeComp[e] != cid) continue;
      const std::size_t a = e;
      const std::size_t b = (e + 1) % n;
      if (parity[e] == 0) {
        vGroups.unite(a, b);
        inV[a] = 1;
        inV[b] = 1;
      } else {
        uGroups.unite(a, b);
        inU[a] = 1;
        inU[b] = 1;
      }
    }

    // Group vertices by union-find root.
    std::vector<std::vector<std::size_t>> vMembers(n), uMembers(n);
    for (std::size_t i = 0; i < n; ++i) {
      if (inV[i]) vMembers[vGroups.find(i)].push_back(i);
      if (inU[i]) uMembers[uGroups.find(i)].push_back(i);
    }

    // Exact quadratic objective E(theta) = A*c^2 + 2*B*c*s + C*s^2.
    double A = 0.0;
    double B = 0.0;
    double C = 0.0;

    auto findPinnedInGroup = [&](const std::vector<std::size_t>& members, std::size_t* outFirstPinned) -> int {
      int count = 0;
      for (std::size_t idx : members) {
        if (pinned[idx]) {
          if (count == 0 && outFirstPinned) *outFirstPinned = idx;
          ++count;
        }
      }
      return count;
    };

    auto accumulateGroup = [&](const std::vector<std::size_t>& members, bool isUGroup) {
      if (members.size() < 2) return;
      std::size_t pinnedIdx = 0;
      const int pinnedCount = findPinnedInGroup(members, &pinnedIdx);
      if (pinnedCount >= 2) return;
      double mx = 0.0;
      double my = 0.0;
      if (pinnedCount == 1) {
        mx = pts[pinnedIdx].x;
        my = pts[pinnedIdx].y;
      } else {
        for (std::size_t idx : members) {
          mx += pts[idx].x;
          my += pts[idx].y;
        }
        const double inv = 1.0 / static_cast<double>(members.size());
        mx *= inv;
        my *= inv;
      }
      for (std::size_t idx : members) {
        const double dx = pts[idx].x - mx;
        const double dy = pts[idx].y - my;
        if (isUGroup) {
          A += dx * dx;
          B += dx * dy;
          C += dy * dy;
        } else {
          A += dy * dy;
          B -= dx * dy;
          C += dx * dx;
        }
      }
    };

    for (std::size_t r = 0; r < n; ++r) {
      accumulateGroup(vMembers[r], /*isUGroup=*/false);
      accumulateGroup(uMembers[r], /*isUGroup=*/true);
    }

    const double theta = (std::hypot(-2.0 * B, C - A) > 1e-18) ? 0.5 * std::atan2(-2.0 * B, C - A) : 0.0;
    const double c = std::cos(theta);
    const double s = std::sin(theta);
    // e0 = (c, s) is the normal for U-groups; e1 = (-s, c) is the normal for V-groups.
    const double e0x = c;
    const double e0y = s;
    const double e1x = -s;
    const double e1y = c;

    auto emitGroupConstraints = [&](const std::vector<std::size_t>& members, double nx, double ny) {
      if (members.size() < 2) return;
      std::size_t pinnedIdx = 0;
      const int pinnedCount = findPinnedInGroup(members, &pinnedIdx);
      if (pinnedCount >= 2) return;
      double coord = 0.0;
      if (pinnedCount == 1) {
        coord = nx * pts[pinnedIdx].x + ny * pts[pinnedIdx].y;
      } else {
        for (std::size_t idx : members) {
          coord += nx * pts[idx].x + ny * pts[idx].y;
        }
        coord /= static_cast<double>(members.size());
      }
      const LinearConstraint lc{nx, ny, coord};
      for (std::size_t idx : members) {
        if (!pinned[idx]) vertConstraints[idx].push_back(lc);
      }
    };

    for (std::size_t r = 0; r < n; ++r) {
      emitGroupConstraints(vMembers[r], e1x, e1y);
      emitGroupConstraints(uMembers[r], e0x, e0y);
    }
  }

  // Reconstruct adjusted vertices from their 0, 1, or 2 linear constraints (pinned vertices stay exact).
  for (std::size_t i = 0; i < n; ++i) {
    if (pinned[i]) continue;
    const auto& cs = vertConstraints[i];
    if (cs.empty()) continue;
    if (cs.size() == 1) {
      const LinearConstraint& lc = cs[0];
      const double proj = lc.nx * pts[i].x + lc.ny * pts[i].y;
      const double delta = lc.d - proj;
      out.adjusted[i].x = pts[i].x + delta * lc.nx;
      out.adjusted[i].y = pts[i].y + delta * lc.ny;
    } else {
      // Two constraints (exact orthogonal corner inside one component, or junction of two angled wings).
      const LinearConstraint& c1 = cs[0];
      const LinearConstraint& c2 = cs[1];
      const double det = c1.nx * c2.ny - c1.ny * c2.nx;
      if (std::fabs(det) > kSqMinLineCross) {
        out.adjusted[i].x = (c1.d * c2.ny - c1.ny * c2.d) / det;
        out.adjusted[i].y = (c1.nx * c2.d - c1.d * c2.nx) / det;
      } else {
        // Nearly parallel constraints at a wing junction: project onto average line.
        const double proj = c1.nx * pts[i].x + c1.ny * pts[i].y;
        const double delta = c1.d - proj;
        out.adjusted[i].x = pts[i].x + delta * c1.nx;
        out.adjusted[i].y = pts[i].y + delta * c1.ny;
      }
    }
  }

  return out;
}

}  // namespace

SquaredBuildingReport SquareBuildingCorners(std::vector<PlanPoint>& pts, const std::vector<int>& pointIds, bool closed,
                                            const std::vector<char>& blockedEdges, const BuildingSquareLimits& limits,
                                            bool applyToPoints) {
  SquaredBuildingReport report;
  const std::size_t n = pts.size();
  if (n < 3) return report;

  const std::size_t m = closed ? n : (n - 1);
  const double angleTol = std::clamp(std::isfinite(limits.angleToleranceDeg) ? limits.angleToleranceDeg : 5.0, 0.0, 44.0);
  const double flagBand = std::clamp(std::isfinite(limits.flagBandDeg) ? limits.flagBandDeg : 15.0, angleTol, 44.0);
  const double maxMove = (std::isfinite(limits.maxCornerMove) && limits.maxCornerMove >= 0.0) ? limits.maxCornerMove : 0.0;

  std::vector<char> edgeUsable(m, 0);
  std::vector<char> basePinned(n, 0);
  std::vector<double> edgeLen(m, 0.0);
  for (std::size_t e = 0; e < m; ++e) {
    const std::size_t a = e;
    const std::size_t b = (e + 1) % n;
    if (e < blockedEdges.size() && blockedEdges[e] != 0) {
      basePinned[a] = 1;
      basePinned[b] = 1;
      continue;
    }
    const double len = std::hypot(pts[b].x - pts[a].x, pts[b].y - pts[a].y);
    edgeLen[e] = len;
    if (len > kSqMinEdgeLen && std::isfinite(len)) edgeUsable[e] = 1;
  }

  // Measure every corner angle.
  std::vector<CornerMetrics> corners(n);
  std::vector<char> active90(n, 0);
  std::vector<char> collinear(n, 0);
  std::vector<char> outOfAngle(n, 0);
  std::vector<char> droppedForMoveCap(n, 0);
  std::vector<double> droppedAttemptedMove(n, 0.0);

  const std::size_t firstCorner = closed ? 0 : 1;
  const std::size_t lastCorner = closed ? n : (n - 1);
  for (std::size_t i = firstCorner; i < lastCorner; ++i) {
    const std::size_t eIn = (i + n - 1) % n;
    const std::size_t eOut = i;
    if (!edgeUsable[eIn] || !edgeUsable[eOut]) continue;

    const std::size_t prev = eIn;
    const std::size_t next = (i + 1) % n;
    const double ux = pts[i].x - pts[prev].x;
    const double uy = pts[i].y - pts[prev].y;
    const double vx = pts[next].x - pts[i].x;
    const double vy = pts[next].y - pts[i].y;
    const double turnRad = std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    const double turnDeg = std::fabs(turnRad * kSqRadToDeg);
    const double cornerAngleDeg = 180.0 - turnDeg;
    const double dev90 = std::fabs(cornerAngleDeg - 90.0);
    const double dev180 = turnDeg;

    CornerMetrics cm;
    cm.valid = true;
    cm.inEdge = eIn;
    cm.outEdge = eOut;
    cm.cornerAngleDeg = cornerAngleDeg;
    cm.dev90Deg = dev90;
    cm.dev180Deg = dev180;
    corners[i] = cm;

    if (dev90 <= angleTol) {
      active90[i] = 1;
    } else if (dev90 <= flagBand) {
      outOfAngle[i] = 1;
    } else if (dev180 <= angleTol) {
      collinear[i] = 1;
    }
  }

  // Solve iteratively, dropping any corner that causes a parity conflict, edge inversion, or move > maxCornerMove.
  SolveOutput solved;
  solved.adjusted = pts;
  solved.edgeActive.assign(m, 0);
  std::vector<char> pinned(n, 0);

  for (std::size_t iter = 0; iter <= n; ++iter) {
    for (std::size_t i = 0; i < n; ++i) {
      pinned[i] = (basePinned[i] || outOfAngle[i] || droppedForMoveCap[i]) ? 1 : 0;
    }
    bool anyActive = false;
    for (char a : active90) {
      if (a) {
        anyActive = true;
        break;
      }
    }
    if (!anyActive) {
      solved.adjusted = pts;
      solved.edgeActive.assign(m, 0);
      break;
    }

    solved = SolveOrthogonalSystem(pts, closed, corners, active90, collinear, edgeUsable, pinned);
    if (solved.parityConflict) {
      if (solved.conflictCorner < n && active90[solved.conflictCorner]) {
        active90[solved.conflictCorner] = 0;
        outOfAngle[solved.conflictCorner] = 1;
        continue;
      }
      solved.adjusted = pts;
      solved.edgeActive.assign(m, 0);
      break;
    }

    // Check maxCornerMove and edge non-inversion on all active vertices/edges.
    std::vector<char> badVertex(n, 0);
    bool anyViolation = false;
    for (std::size_t i = 0; i < n; ++i) {
      const double mv = std::hypot(solved.adjusted[i].x - pts[i].x, solved.adjusted[i].y - pts[i].y);
      if (!std::isfinite(mv) || mv > maxMove + 1e-9) {
        badVertex[i] = 1;
        anyViolation = true;
      }
    }
    for (std::size_t e = 0; e < m; ++e) {
      if (!solved.edgeActive[e]) continue;
      const std::size_t a = e;
      const std::size_t b = (e + 1) % n;
      const double odx = pts[b].x - pts[a].x;
      const double ody = pts[b].y - pts[a].y;
      const double ndx = solved.adjusted[b].x - solved.adjusted[a].x;
      const double ndy = solved.adjusted[b].y - solved.adjusted[a].y;
      const double newLen = std::hypot(ndx, ndy);
      if (!(newLen > kSqMinEdgeLen) || (odx * ndx + ody * ndy) <= 0.0) {
        badVertex[a] = 1;
        badVertex[b] = 1;
        anyViolation = true;
      }
    }

    if (!anyViolation) break;

    // Pick the active90 corner most responsible for the violation: prefer corners touching a bad vertex or bad edge,
    // breaking ties by largest deviation from 90°, then largest vertex move.
    std::size_t dropIdx = n;
    double bestScore = -1.0;
    auto cornerTouchesBad = [&](std::size_t ci) {
      if (badVertex[ci]) return true;
      const std::size_t eIn = corners[ci].inEdge;
      const std::size_t eOut = corners[ci].outEdge;
      return badVertex[eIn] || badVertex[(eOut + 1) % n];
    };

    for (std::size_t i = 0; i < n; ++i) {
      if (!active90[i]) continue;
      if (!cornerTouchesBad(i)) continue;
      const double mv = std::hypot(solved.adjusted[i].x - pts[i].x, solved.adjusted[i].y - pts[i].y);
      const double score = corners[i].dev90Deg * 1000.0 + mv;
      if (score > bestScore) {
        bestScore = score;
        dropIdx = i;
      }
    }
    // Fallback if violation was on an endpoint connected via collinear edge: drop worst active90 corner in same comp.
    if (dropIdx == n) {
      for (std::size_t i = 0; i < n; ++i) {
        if (!active90[i]) continue;
        const double mv = std::hypot(solved.adjusted[i].x - pts[i].x, solved.adjusted[i].y - pts[i].y);
        const double score = corners[i].dev90Deg * 1000.0 + mv;
        if (score > bestScore) {
          bestScore = score;
          dropIdx = i;
        }
      }
    }
    if (dropIdx == n) break;
    // Record the largest offending move touching this corner for the diagnostic message.
    const std::size_t eIn = corners[dropIdx].inEdge;
    const std::size_t eOut = corners[dropIdx].outEdge;
    double offendingMove = std::hypot(solved.adjusted[dropIdx].x - pts[dropIdx].x,
                                      solved.adjusted[dropIdx].y - pts[dropIdx].y);
    for (std::size_t vi : {eIn, (eOut + 1) % n}) {
      const double mv = std::hypot(solved.adjusted[vi].x - pts[vi].x, solved.adjusted[vi].y - pts[vi].y);
      if (std::isfinite(mv)) offendingMove = std::max(offendingMove, mv);
    }
    active90[dropIdx] = 0;
    droppedForMoveCap[dropIdx] = 1;
    droppedAttemptedMove[dropIdx] = std::max(droppedAttemptedMove[dropIdx], offendingMove);
  }

  // Build per-corner residual report.
  double sumSqMove = 0.0;
  std::size_t movedCount = 0;
  report.corners.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    BuildingCornerResidual cr;
    cr.vertexIndex = i;
    cr.pointId = i < pointIds.size() ? pointIds[i] : 0;
    cr.originalAngleDeg = corners[i].valid ? corners[i].cornerAngleDeg : 180.0;
    cr.deltaX = solved.adjusted[i].x - pts[i].x;
    cr.deltaY = solved.adjusted[i].y - pts[i].y;
    cr.moveDistance = std::hypot(cr.deltaX, cr.deltaY);
    cr.attemptedMove = droppedAttemptedMove[i];

    if (active90[i]) {
      cr.status = BuildingCornerStatus::Squared;
      ++report.squaredCornerCount;
    } else if (droppedForMoveCap[i]) {
      cr.status = BuildingCornerStatus::ExceededMoveCap;
      ++report.flaggedCornerCount;
    } else if (outOfAngle[i]) {
      cr.status = BuildingCornerStatus::OutOfAngleTol;
      ++report.flaggedCornerCount;
    } else {
      cr.status = BuildingCornerStatus::LeftFree;
    }

    // Track move stats across all unpinned vertices participating in any squared edge.
    const bool touchesSquaredEdge =
        (i < m && solved.edgeActive[i]) ||
        ((i > 0 || closed) && solved.edgeActive[(i + n - 1) % n]);
    if (touchesSquaredEdge && !pinned[i]) {
      report.maxMove = std::max(report.maxMove, cr.moveDistance);
      sumSqMove += cr.moveDistance * cr.moveDistance;
      ++movedCount;
    }
    report.corners.push_back(cr);
  }

  if (movedCount > 0) {
    report.rmsMove = std::sqrt(sumSqMove / static_cast<double>(movedCount));
  }

  report.active = (report.squaredCornerCount > 0 || report.flaggedCornerCount > 0);
  if (applyToPoints && report.squaredCornerCount > 0) {
    pts = std::move(solved.adjusted);
  }
  return report;
}

}  // namespace GoSurvey::Survey::f2f::detail
