#include <GoSurvey/Geometry/brep.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <unordered_map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>
#include "brep_internal.hpp"

namespace brep {

namespace {

// --- REQ-323 FILLET: round an edge with a rolling ball (ADR-046 amendment (j)) -------------------
//
// The first kernel operation that changes the TOPOLOGY. Amendment (i)'s `PushPullFace` moves what is
// already there, so the same faces, edges and vertices come out as went in; this one deletes an edge
// and creates a face, two edges and four vertices in its place.
//
// Every refusal below is a PRE-check, before anything is built, for the reason amendment (i)
// recorded: `Validate` sees topology and not geometry, and `SelfIntersects` is documented as not
// general, so a radius that would eat past the far side of a face cannot be caught afterwards.


/// Which faces use \p edgeIndex, and whether each traverses it reversed. Exactly two in a valid
/// solid — `EdgeNotUsedTwice` is what guarantees that, so a different count here means the caller
/// handed us something that is not a solid.
struct EdgeUsers {
  int face[2] = {-1, -1};
  int loop[2] = {-1, -1};
  int slot[2] = {-1, -1};
  bool reversed[2] = {false, false};
  int count = 0;
};

[[nodiscard]] EdgeUsers FindEdgeUsers(const Solid& s, int edgeIndex) {
  EdgeUsers u;
  for (std::size_t fi = 0; fi < s.faces.size(); ++fi) {
    const Face& f = s.faces[fi];
    for (std::size_t li = 0; li < f.loops.size(); ++li) {
      const Loop& lp = f.loops[li];
      for (std::size_t si = 0; si < lp.uses.size(); ++si) {
        if (lp.uses[si].edge != edgeIndex)
          continue;
        if (u.count < 2) {
          u.face[u.count] = static_cast<int>(fi);
          u.loop[u.count] = static_cast<int>(li);
          u.slot[u.count] = static_cast<int>(si);
          u.reversed[u.count] = lp.uses[si].reversed;
        }
        ++u.count;
      }
    }
  }
  return u;
}
}  // namespace

/// Solve the 3x3 system `dot(w, n0) = d0`, `dot(w, n1) = d1`, `dot(w, n2) = d2` by Cramer's rule.
/// False when the rows are near-dependent, which here means the two faces are parallel.
[[nodiscard]] bool SolveThreePlanes(const Vec3& n0, double d0, const Vec3& n1, double d1,
                                    const Vec3& n2, double d2, Vec3* outW) {
  const double det = ray3d::Dot(n0, ray3d::Cross(n1, n2));
  if (!(std::fabs(det) > 1e-12))
    return false;
  const Vec3 c12 = ray3d::Cross(n1, n2);
  const Vec3 c20 = ray3d::Cross(n2, n0);
  const Vec3 c01 = ray3d::Cross(n0, n1);
  *outW = ray3d::Scale(ray3d::Add(ray3d::Add(ray3d::Scale(c12, d0), ray3d::Scale(c20, d1)),
                                  ray3d::Scale(c01, d2)),
                       1.0 / det);
  return true;
}

/// Every distinct vertex a face's loops touch.
[[nodiscard]] std::vector<int> FaceVertexSet(const Solid& s, const Face& f) {
  std::vector<int> out;
  CollectFaceVertices(s, f, &out);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

/// Drop the vertices and edges nothing uses any more, and re-point every index that survives.
///
/// Its own pass rather than bookkeeping woven through the edit: the edit is much easier to read when
/// it may leave `v0`, `v1` and the old edge behind, and `UnusedVertex` is a `Validate` failure, so
/// forgetting the sweep fails loudly rather than quietly.
void CompactUnused(Solid* s) {
  std::vector<bool> edgeUsed(s->edges.size(), false);
  for (const Face& f : s->faces)
    for (const Loop& lp : f.loops)
      for (const EdgeUse& u : lp.uses)
        if (u.edge >= 0 && static_cast<std::size_t>(u.edge) < edgeUsed.size())
          edgeUsed[static_cast<std::size_t>(u.edge)] = true;

  std::vector<bool> vertUsed(s->vertices.size(), false);
  for (std::size_t ei = 0; ei < s->edges.size(); ++ei) {
    if (!edgeUsed[ei])
      continue;
    for (const int v : {s->edges[ei].v0, s->edges[ei].v1})
      if (v >= 0 && static_cast<std::size_t>(v) < vertUsed.size())
        vertUsed[static_cast<std::size_t>(v)] = true;
  }

  std::vector<int> vertMap(s->vertices.size(), -1);
  std::vector<Vertex> verts;
  for (std::size_t i = 0; i < s->vertices.size(); ++i) {
    if (!vertUsed[i])
      continue;
    vertMap[i] = static_cast<int>(verts.size());
    verts.push_back(s->vertices[i]);
  }
  std::vector<int> edgeMap(s->edges.size(), -1);
  std::vector<Edge> edges;
  for (std::size_t i = 0; i < s->edges.size(); ++i) {
    if (!edgeUsed[i])
      continue;
    edgeMap[i] = static_cast<int>(edges.size());
    Edge e = s->edges[i];
    e.v0 = vertMap[static_cast<std::size_t>(e.v0)];
    e.v1 = vertMap[static_cast<std::size_t>(e.v1)];
    edges.push_back(std::move(e));
  }
  for (Face& f : s->faces)
    for (Loop& lp : f.loops)
      for (EdgeUse& u : lp.uses)
        u.edge = edgeMap[static_cast<std::size_t>(u.edge)];
  // Shells index faces, and no face is removed here, so they need no remapping pass.
  s->vertices = std::move(verts);
  s->edges = std::move(edges);
}


// Both public entry points are one call into the general builder below. They were two separate
// implementations while increment 1 could only round one edge at a time; increment 2's corner patch
// made the sequential form impossible - after the first fillet the shared vertex is gone, so the
// second arrives at a CYLINDER rather than a plane - so the builder does every requested edge in one
// pass and a single edge is simply the case with no corners. That also retired increment 1's
// position-based re-lookup (TASK-210 DEBT-1), which existed only to survive the compaction between
bool FilletEdgesGeneral(const Solid& s, const std::vector<int>& edgeIndices, double radius,
                        Solid* out, Problem* outWhy);

// sequential passes.
bool FilletEdge(const Solid& s, int edgeIndex, double radius, Solid* out, Problem* outWhy) {
  return FilletEdgesGeneral(s, std::vector<int>{edgeIndex}, radius, out, outWhy);
}

bool FilletEdges(const Solid& s, const std::vector<int>& edgeIndices, double radius, Solid* out,
                 Problem* outWhy) {
  return FilletEdgesGeneral(s, edgeIndices, radius, out, outWhy);
}

namespace {

// --- REQ-323 increment 2: edge CHAINS, and the spherical patch where their fillets meet ----------
//
// Increment 1 rounded one edge at a time and refused any two that shared a corner. This is the
// construction that lifts that, and it replaces the sequential one rather than looping it: after the
// first fillet the corner vertex is gone, so a second fillet arriving at it has a CYLINDER for a
// neighbour rather than a plane, and no amount of iterating gets past that. Everything below is
// built in one pass from the original solid.
//
// The geometry that makes it work, and it is worth stating because it is what keeps every number
// closed-form:
//
//   * The corner ball touches all three faces, so its centre `c` is at distance `r` from all three
//     planes — one 3x3 solve, the same one a single edge uses with two planes and the edge direction.
//   * **Each of the three cylinder axes passes through `c`.** An axis is the locus of points at
//     distance `r` from its own two planes, and `c` is at distance `r` from all three. So the
//     cylinders do not merely approach the corner, they terminate exactly at it.
//   * A cylinder of radius `r` whose axis passes through `c`, and a sphere of radius `r` centred on
//     `c`, meet exactly on the GREAT circle in the plane through `c` perpendicular to that axis.
//     So each boundary between a fillet and the corner patch is a great-circle arc, and the patch is
//     a spherical triangle whose corners are `c + r*n_i` — the same tangent points the three fillets
//     already land on.
//   * When one face is square to the other two, its normal is the pole of that triangle and the
//     other two normals lie on the equator, so the patch is exactly the parameter rectangle
//     `u in [0, angle between them], v in [0, pi/2]`. Every corner of a box or an upright prism is
//     like that. With no such face the triangle is bounded by three great circles that are not
//     iso-parameter lines, and it is refused.
//
// Every other end is the fillet's cylinder cut by a plane, which gives an arc where the plane is
// square to the edge and an ellipse where it is not:
//
//   * At an open end the plane is the end face.
//   * Where two of a corner's three edges are rounded and the third stays sharp, both cylinders have
//     radius `r` and their axes cross at `c`, so they meet on an ellipse in the plane that mirrors
//     one onto the other. It runs from the face the two share down to the sharp edge, and reaches
//     that edge from both sides at once only when the other two faces lean on the shared one by the
//     same angle.

/// One requested edge, and everything derived from it.
struct FilletEdgePlan {
  int edge = -1;
  int face[2] = {-1, -1};      ///< [0] = A, [1] = B, in `FindEdgeUsers` order.
  bool rev[2] = {false, false};
  int loop[2] = {-1, -1};
  int slot[2] = {-1, -1};
  Vec3 t{};                    ///< unit, from `v[0]` toward `v[1]`
  Vec3 n[2]{};                 ///< the two faces' outward normals
  Vec3 u[2]{};                 ///< in-face unit perpendicular to the edge, INTO the material
  double setback = 0.0;        ///< r / tan(theta/2): how far the fillet cuts into each face
  double length = 0.0;
  int v[2] = {-1, -1};         ///< the original endpoints
  Vec3 axisPt[2]{};            ///< where the fillet's axis meets the plane that cuts each end
  Vec3 cut[2]{};               ///< that plane's unit normal
  int tan[2] = {-1, -1};       ///< the two tangent-line edges, stored end0 -> end1
  int endCurve[2] = {-1, -1};  ///< the arc or ellipse closing each end
  bool endCurveFromB[2] = {false, false};  ///< stored B-side -> A-side rather than A -> B
  bool cylCurveRev[2] = {false, false};    ///< how the CYLINDER used each of those curves

  /// From the axis to the fillet, \p f of the way round from face A to face B.
  [[nodiscard]] Vec3 Radial(double radius, double f) const {
    const double turn = std::acos(std::clamp(ray3d::Dot(n[0], n[1]), -1.0, 1.0));
    return ray3d::Scale(ray3d::Add(ray3d::Scale(n[0], std::sin((1.0 - f) * turn)), ray3d::Scale(n[1], std::sin(f * turn))),
                        radius / std::sin(turn));
  }

  /// How far along the edge from `axisPt[k]` the cut is, on the line that is \p radial off the axis.
  [[nodiscard]] double CutOffset(int k, const Vec3& radial) const {
    return -ray3d::Dot(cut[k], radial) / ray3d::Dot(cut[k], t);
  }
};

/// A vertex where two of the three edges are being filleted and the third stays sharp.
struct FilletMitrePlan {
  int vertex = -1;
  int sharedFace = -1;  ///< the face between the two rounded edges
  Vec3 onShared{};      ///< where their two tangent lines meet in it
  Vec3 onSharp{};       ///< where both fillets reach the sharp edge
  int plan[2] = {-1, -1};
};

/// A vertex where all three edges are being filleted.
struct FilletCornerPlan {
  int vertex = -1;
  Vec3 centre{};
  int face[3] = {-1, -1, -1};  ///< [2] is square to the other two
  int arc[3] = {-1, -1, -1};
  bool arcRevForSphere[3] = {false, false, false};
};
}  // namespace

[[nodiscard]] EdgeUseTable BuildEdgeUseTable(const Solid& s) {
  EdgeUseTable t;
  t.face.assign(s.edges.size(), {-1, -1});
  t.loop.assign(s.edges.size(), {-1, -1});
  t.slot.assign(s.edges.size(), {-1, -1});
  t.rev.assign(s.edges.size(), {false, false});
  t.count.assign(s.edges.size(), 0);
  for (std::size_t fi = 0; fi < s.faces.size(); ++fi)
    for (std::size_t li = 0; li < s.faces[fi].loops.size(); ++li) {
      const Loop& lp = s.faces[fi].loops[li];
      for (std::size_t si = 0; si < lp.uses.size(); ++si) {
        const int ei = lp.uses[si].edge;
        if (ei < 0 || static_cast<std::size_t>(ei) >= s.edges.size())
          continue;
        const std::size_t e = static_cast<std::size_t>(ei);
        if (t.count[e] < 2) {
          t.face[e][t.count[e]] = static_cast<int>(fi);
          t.loop[e][t.count[e]] = static_cast<int>(li);
          t.slot[e][t.count[e]] = static_cast<int>(si);
          t.rev[e][t.count[e]] = lp.uses[si].reversed;
        }
        ++t.count[e];
      }
    }
  return t;
}

/// Do the strips two blends take from one face meet? \p ka and \p kb pick that face on each. Two rectangles are
/// apart only when they are apart along a side of one of them.
[[nodiscard]] bool StripsTouch(const BlendSpan& a, int ka, const BlendSpan& b, int kb) {
  const auto corners = [](const BlendSpan& s, int k) {
    const Vec3 deep = ray3d::Scale(s.u[k], s.setback);
    const Vec3 p0 = ray3d::Add(s.p[0], ray3d::Scale(s.t, std::min(0.0, s.consumed[0])));
    const Vec3 p1 = ray3d::Sub(s.p[1], ray3d::Scale(s.t, std::min(0.0, s.consumed[1])));
    return std::array<Vec3, 4>{p0, p1, ray3d::Add(p0, deep), ray3d::Add(p1, deep)};
  };
  const std::array<Vec3, 4> ca = corners(a, ka), cb = corners(b, kb);
  for (const Vec3& along : {a.t, a.u[ka], b.t, b.u[kb]}) {
    const auto range = [&](const std::array<Vec3, 4>& at) {
      double lo = std::numeric_limits<double>::infinity(), hi = -lo;
      for (const Vec3& p : at) {
        const double d = ray3d::Dot(ray3d::Sub(p, a.p[0]), along);
        lo = std::min(lo, d);
        hi = std::max(hi, d);
      }
      return std::pair{lo, hi};
    };
    const auto [loA, hiA] = range(ca);
    const auto [loB, hiB] = range(cb);
    if (loA > hiB + 1e-9 || loB > hiA + 1e-9)
      return false;
  }
  return true;
}

/// Does the whole REQUEST fit — not merely each edge of it one at a time?
///
/// **ADR-046 amendment (l), and this exists because the original precondition was measured one edge
/// at a time.** Amendment (i)'s rule — a modifying operation owns its own precondition, because
/// `Validate` checks topology and not geometry — was implemented as "for this edge, does the setback
/// reach the far boundary of each adjacent face?". That question is answered against the ORIGINAL
/// face, so it sees nothing of what the other requested edges take out of the same face, and nothing
/// of one edge's two ends eating each other at their corners. Both let a request through whose
/// blends overlap, and the result is a self-intersecting solid that `Validate` accepts and whose
/// mass properties are meaningless. On a 20 x 10 x 8 box, `FILLET 6` and `CHAMFER 6` on the two
/// 20-long top edges — 10 apart across a 10-wide face — were both accepted.
///
/// Two things have to hold, and they are separate statements rather than one:
///
///  1. **An edge must survive its own two ends.** At a corner the blend runs `consumed` along the
///     edge before it begins, so the blend face is `length - consumed[0] - consumed[1]` long and
///     that has to be positive.
///  2. **Two requested edges bounding one face must not cut into each other.** Their strips are
///     `setback` and `setback'` wide, so the room between them has to exceed the sum. **ADJACENT
///     edges are exempt**: their cuts are *meant* to meet, at the shared corner vertex, and (1) is
///     what covers their interaction instead.
///
/// Equality is refused in both, for the reason the original check already gave: at the limit the
/// face does not become thin, it vanishes.
///
/// (2) compares the two strips as rectangles on the shared face, each as long as its edge, or longer where the
/// blend runs on past the edge's end round an inside corner.
[[nodiscard]] BlendFit BlendsFit(const std::vector<BlendSpan>& spans) {
  constexpr double kEps = 1e-9;

  for (const BlendSpan& a : spans)
    if (!(a.consumed[0] + a.consumed[1] < a.length - kEps))
      return BlendFit::EdgeTooShort;

  for (std::size_t ia = 0; ia < spans.size(); ++ia)
    for (std::size_t ib = 0; ib < spans.size(); ++ib) {
      if (ia == ib)
        continue;
      const BlendSpan& a = spans[ia];
      const BlendSpan& b = spans[ib];
      if (a.v[0] == b.v[0] || a.v[0] == b.v[1] || a.v[1] == b.v[0] || a.v[1] == b.v[1])
        continue;  // adjacent: their cuts meet at the shared corner by construction
      for (int ka = 0; ka < 2; ++ka)
        for (int kb = 0; kb < 2; ++kb) {
          if (b.face[kb] != a.face[ka])
            continue;
          if (StripsTouch(a, ka, b, kb))
            return BlendFit::Overlaps;
        }
    }
  return BlendFit::Ok;
}



/// True when moving a straight edge's ends, from \p was in \p before to \p now in \p after, used the edge up.
[[nodiscard]] bool LineTurnedRound(const Solid& before, const Edge& was, const Solid& after, const Edge& now) {
  if (now.kind != CurveKind::Line || (now.v0 == was.v0 && now.v1 == was.v1))
    return false;
  const auto span = [](const Solid& s, const Edge& e) {
    return ray3d::Sub(s.vertices[static_cast<std::size_t>(e.v1)].p, s.vertices[static_cast<std::size_t>(e.v0)].p);
  };
  const Vec3 had = span(before, was);
  return !(ray3d::Dot(span(after, now), had) > 1e-9 * ray3d::Length(had));
}

bool FilletEdgesGeneral(const Solid& s, const std::vector<int>& edgeIndices, double radius,
                        Solid* out, Problem* outWhy) {
  if (!out)
    return false;
  const auto fail = [&](Problem why) { return Fail(why, outWhy); };
  if (!AllFinite({radius}))
    return fail(Problem::NonFiniteParameter);
  if (!(radius > 0.0))
    return fail(Problem::FilletRadiusNotPositive);
  if (edgeIndices.empty())
    return fail(Problem::IndexOutOfRange);

  const EdgeUseTable uses = BuildEdgeUseTable(s);
  std::vector<int> req = edgeIndices;
  std::sort(req.begin(), req.end());
  if (std::adjacent_find(req.begin(), req.end()) != req.end())
    return fail(Problem::IndexOutOfRange);  // the same edge twice is a caller mistake, not a shape
  for (const int ei : req)
    if (ei < 0 || static_cast<std::size_t>(ei) >= s.edges.size())
      return fail(Problem::IndexOutOfRange);

  const auto isRequested = [&](int ei) {
    return std::binary_search(req.begin(), req.end(), ei);
  };

  // --- Per-edge validation and geometry, exactly increment 1's ------------------------------------
  std::vector<FilletEdgePlan> plans;
  plans.reserve(req.size());
  for (const int ei : req) {
    const std::size_t e = static_cast<std::size_t>(ei);
    if (uses.count[e] != 2)
      return fail(Problem::EdgeNotUsedTwice);
    const Edge& ed = s.edges[e];
    if (ed.kind != CurveKind::Line)
      return fail(Problem::FilletEdgeNotLine);

    FilletEdgePlan p;
    p.edge = ei;
    for (int k = 0; k < 2; ++k) {
      p.face[k] = uses.face[e][static_cast<std::size_t>(k)];
      p.loop[k] = uses.loop[e][static_cast<std::size_t>(k)];
      p.slot[k] = uses.slot[e][static_cast<std::size_t>(k)];
      p.rev[k] = uses.rev[e][static_cast<std::size_t>(k)];
    }
    const Face& fA = s.faces[static_cast<std::size_t>(p.face[0])];
    const Face& fB = s.faces[static_cast<std::size_t>(p.face[1])];
    if (fA.surface.kind != SurfaceKind::Plane || fB.surface.kind != SurfaceKind::Plane)
      return fail(Problem::FilletFaceNotPlanar);
    p.v[0] = ed.v0;
    p.v[1] = ed.v1;
    const Vec3 p0 = s.vertices[static_cast<std::size_t>(ed.v0)].p;
    const Vec3 p1 = s.vertices[static_cast<std::size_t>(ed.v1)].p;
    const double len = ray3d::Length(ray3d::Sub(p1, p0));
    if (!(len > 1e-12))
      return fail(Problem::DegenerateEdge);
    p.t = ray3d::Scale(ray3d::Sub(p1, p0), 1.0 / len);
    p.n[0] = ray3d::Normalize(fA.surface.frame.zAxis);
    p.n[1] = ray3d::Normalize(fB.surface.frame.zAxis);
    if (std::fabs(ray3d::Dot(p.n[0], p.n[1])) > 1.0 - 1e-9)
      return fail(Problem::FilletFacesParallel);

    const Vec3 dirA = p.rev[0] ? ray3d::Scale(p.t, -1.0) : p.t;
    const Vec3 dirB = p.rev[1] ? ray3d::Scale(p.t, -1.0) : p.t;
    const Vec3 uA = ray3d::Normalize(ray3d::Cross(p.n[0], dirA));
    const Vec3 uB = ray3d::Normalize(ray3d::Cross(p.n[1], dirB));
    if (!(ray3d::Dot(uA, p.n[1]) < -1e-9))
      return fail(Problem::FilletEdgeConcave);
    p.u[0] = uA;
    p.u[1] = uB;
    p.length = len;

    const double cosTheta = std::clamp(ray3d::Dot(uA, uB), -1.0, 1.0);
    const double halfT = 0.5 * std::acos(cosTheta);
    if (!(std::tan(halfT) > 1e-12))
      return fail(Problem::FilletFacesParallel);
    const double setback = radius / std::tan(halfT);
    p.setback = setback;
    const auto reach = [&](const Face& f, const Vec3& dir) {
      double m = 0.0;
      for (const int vi : FaceVertexSet(s, f))
        m = std::max(m, ray3d::Dot(ray3d::Sub(s.vertices[static_cast<std::size_t>(vi)].p, p0), dir));
      return m;
    };
    if (!(setback < reach(fA, uA) - 1e-9) || !(setback < reach(fB, uB) - 1e-9))
      return fail(Problem::FilletRadiusTooLarge);

    // The axis offset from the edge line: distance `radius` from each plane, on the material side.
    Vec3 w{};
    if (!SolveThreePlanes(p.n[0], -radius, p.n[1], -radius, p.t, 0.0, &w))
      return fail(Problem::FilletFacesParallel);
    p.axisPt[0] = ray3d::Add(p0, w);
    p.axisPt[1] = ray3d::Add(p1, w);
    plans.push_back(p);
  }

  // --- Classify every vertex a requested edge touches ---------------------------------------------
  std::map<int, std::vector<int>> atVertex;  // original vertex -> requested plan slots
  for (std::size_t i = 0; i < plans.size(); ++i)
    for (const int vk : plans[i].v)
      atVertex[vk].push_back(static_cast<int>(i));

  std::vector<int> degree(s.vertices.size(), 0);
  for (const Edge& ed : s.edges) {
    ++degree[static_cast<std::size_t>(ed.v0)];
    ++degree[static_cast<std::size_t>(ed.v1)];
  }

  std::vector<FilletCornerPlan> corners;
  std::vector<FilletMitrePlan> mitres;
  const auto endOf = [&](int plan, int vk) { return plans[static_cast<std::size_t>(plan)].v[0] == vk ? 0 : 1; };
  for (const auto& [vk, slots] : atVertex) {
    if (degree[static_cast<std::size_t>(vk)] != 3)
      return fail(Problem::FilletVertexNotSimple);
    std::vector<int> fs;
    for (std::size_t fi = 0; fi < s.faces.size(); ++fi) {
      const std::vector<int> vs = FaceVertexSet(s, s.faces[fi]);
      if (std::binary_search(vs.begin(), vs.end(), vk))
        fs.push_back(static_cast<int>(fi));
    }
    if (fs.size() != 3)
      return fail(Problem::FilletVertexNotSimple);
    const auto normalOf = [&](int face) {
      return ray3d::Normalize(s.faces[static_cast<std::size_t>(face)].surface.frame.zAxis);
    };
    const auto isPlane = [&](int face) {
      return s.faces[static_cast<std::size_t>(face)].surface.kind == SurfaceKind::Plane;
    };
    const Vec3 at = s.vertices[static_cast<std::size_t>(vk)].p;

    if (slots.size() == 1) {
      // An open end: the third face cuts the fillet off.
      FilletEdgePlan& p = plans[static_cast<std::size_t>(slots.front())];
      const int k = endOf(slots.front(), vk);
      for (const int f : fs) {
        if (f == p.face[0] || f == p.face[1])
          continue;
        if (!isPlane(f))
          return fail(Problem::FilletEndFaceUnsupported);
        p.cut[k] = normalOf(f);
      }
      const double along = ray3d::Dot(p.cut[k], p.t);
      if (!(std::fabs(along) > 1e-6))
        return fail(Problem::FilletVertexNotSimple);
      p.axisPt[k] = ray3d::Add(
          p.axisPt[k], ray3d::Scale(p.t, ray3d::Dot(p.cut[k], ray3d::Sub(at, p.axisPt[k])) / along));
      continue;
    }

    // Two or three rounded edges: a ball touching all three faces, on whose centre their axes cross.
    if (!isPlane(fs[0]) || !isPlane(fs[1]) || !isPlane(fs[2]))
      return fail(Problem::FilletFaceNotPlanar);
    Vec3 w{};
    if (!SolveThreePlanes(normalOf(fs[0]), -radius, normalOf(fs[1]), -radius, normalOf(fs[2]), -radius, &w))
      return fail(Problem::FilletVertexNotSimple);
    const Vec3 centre = ray3d::Add(at, w);
    for (const int si : slots) {
      FilletEdgePlan& p = plans[static_cast<std::size_t>(si)];
      p.axisPt[endOf(si, vk)] = centre;
      p.cut[endOf(si, vk)] = p.t;
    }

    if (slots.size() == 2) {
      FilletMitrePlan m;
      m.vertex = vk;
      Vec3 away[2];
      for (int i = 0; i < 2; ++i) {
        m.plan[i] = slots[static_cast<std::size_t>(i)];
        const FilletEdgePlan& p = plans[static_cast<std::size_t>(m.plan[i])];
        away[i] = endOf(m.plan[i], vk) == 0 ? p.t : ray3d::Scale(p.t, -1.0);
      }
      const Vec3 mirror = ray3d::Normalize(ray3d::Sub(away[0], away[1]));
      Vec3 reached[2];
      for (int i = 0; i < 2; ++i) {
        FilletEdgePlan& p = plans[static_cast<std::size_t>(m.plan[i])];
        const FilletEdgePlan& other = plans[static_cast<std::size_t>(m.plan[1 - i])];
        const int shared = p.face[0] == other.face[0] || p.face[0] == other.face[1] ? 0 : 1;
        const int k = endOf(m.plan[i], vk);
        p.cut[k] = mirror;
        m.sharedFace = p.face[shared];
        m.onShared = ray3d::Add(centre, ray3d::Scale(p.n[shared], radius));
        const Vec3 radial = ray3d::Scale(p.n[1 - shared], radius);
        reached[i] = ray3d::Add(ray3d::Add(centre, radial), ray3d::Scale(p.t, p.CutOffset(k, radial)));
      }
      if (ray3d::Length(ray3d::Sub(reached[0], reached[1])) > 1e-9 * (1.0 + radius))
        return fail(Problem::FilletCornerPartial);
      m.onSharp = reached[0];
      mitres.push_back(m);
      continue;
    }

    FilletCornerPlan c;
    c.vertex = vk;
    c.centre = centre;
    const auto square = [&](int i, int j) {
      return std::fabs(ray3d::Dot(normalOf(fs[static_cast<std::size_t>(i)]), normalOf(fs[static_cast<std::size_t>(j)]))) <=
             1e-9;
    };
    int pole = -1;
    for (int i = 0; i < 3; ++i)
      if (square(i, (i + 1) % 3) && square(i, (i + 2) % 3))
        pole = i;
    if (pole < 0)
      return fail(Problem::FilletCornerNotOrthogonal);
    c.face[0] = fs[static_cast<std::size_t>((pole + 1) % 3)];
    c.face[1] = fs[static_cast<std::size_t>((pole + 2) % 3)];
    c.face[2] = fs[static_cast<std::size_t>(pole)];
    corners.push_back(c);
  }

  // Does the whole REQUEST fit? The per-edge check above asks only whether THIS radius reaches the
  // far side of THIS edge's own faces, measured against the ORIGINAL solid - so it sees nothing of
  // what the other requested edges take out of the same face, and nothing of one edge's two ends
  // eating each other. ADR-046 amendment (l), and the case that forced it: `FILLET 6` on the two
  // 20-long top edges of a 20 x 10 x 8 box (10 apart across a 10-wide face) was ACCEPTED and
  // returned a self-intersecting solid reporting volume 1290.97336.
  //
  // Here rather than in the per-edge loop because it needs every edge's setback at once, and after
  // the end cuts are known because they are what take length off an edge. `consumed` is the most any
  // line of the fillet loses there; it is negative where the fillet runs on past the edge's own end,
  // as it does round an inside corner.
  {
    std::vector<BlendSpan> spans;
    spans.reserve(plans.size());
    for (const FilletEdgePlan& p : plans) {
      BlendSpan b;
      for (int k = 0; k < 2; ++k) {
        b.v[k] = p.v[k];
        b.p[k] = s.vertices[static_cast<std::size_t>(p.v[k])].p;
        b.face[k] = p.face[k];
        b.u[k] = p.u[k];
      }
      b.t = p.t;
      b.length = p.length;
      b.setback = p.setback;
      for (int k = 0; k < 2; ++k) {
        const double axis = ray3d::Dot(ray3d::Sub(p.axisPt[k], b.p[k]), p.t);
        const double sense = k == 0 ? 1.0 : -1.0;
        b.consumed[k] = -std::numeric_limits<double>::infinity();
        constexpr int kLines = 16;
        for (int i = 0; i <= kLines; ++i)
          b.consumed[k] = std::max(b.consumed[k], sense * (axis + p.CutOffset(k, p.Radial(radius, double(i) / kLines))));
      }
      spans.push_back(b);
    }
    switch (BlendsFit(spans)) {
    case BlendFit::EdgeTooShort:
      return fail(Problem::FilletEdgeTooShortForItsCorners);
    case BlendFit::Overlaps:
      return fail(Problem::FilletRadiusOverlapsAnother);
    case BlendFit::Ok:
      break;
    }
  }

  // --- Build ---------------------------------------------------------------------------------------
  Solid r = s;
  // Every new vertex is named by (original vertex, original face): the point where the fillet lands
  // on that face. At a corner three faces give three points; at an open end only the edge's own two
  // faces do, and the third face's corner is closed by the end curve instead. Beside a sharp edge the
  // two faces it divides share the one point on it.
  std::map<std::pair<int, int>, int> tangentVert;
  for (const FilletMitrePlan& m : mitres) {
    tangentVert[{m.vertex, m.sharedFace}] = AddVertex(&r, m.onShared);
    const int sharp = AddVertex(&r, m.onSharp);
    for (const int pi : m.plan)
      for (const int f : plans[static_cast<std::size_t>(pi)].face)
        if (f != m.sharedFace)
          tangentVert[{m.vertex, f}] = sharp;
  }
  const auto tangentPoint = [&](const FilletEdgePlan& p, int k, int which) {
    const std::pair<int, int> key{p.v[k], p.face[which]};
    const auto it = tangentVert.find(key);
    if (it != tangentVert.end())
      return it->second;
    const Vec3 radial = ray3d::Scale(p.n[which], radius);
    const int id = AddVertex(
        &r, ray3d::Add(ray3d::Add(p.axisPt[k], radial), ray3d::Scale(p.t, p.CutOffset(k, radial))));
    tangentVert.emplace(key, id);
    return id;
  };

  for (FilletEdgePlan& p : plans) {
    const int a0 = tangentPoint(p, 0, 0);
    const int a1 = tangentPoint(p, 1, 0);
    const int b0 = tangentPoint(p, 0, 1);
    const int b1 = tangentPoint(p, 1, 1);
    p.tan[0] = AddLine(&r, a0, a1);
    p.tan[1] = AddLine(&r, b0, b1);
    // Which way round the cylinder the fillet runs, in the frame whose X points at the face-A
    // tangent line: face A sits at 0 and face B at `phi`, which is +-(pi - theta).
    const Vec3 frameX = p.n[0];
    const Vec3 frameY = ray3d::Normalize(ray3d::Cross(p.t, p.n[0]));
    const double phi = std::atan2(ray3d::Dot(p.n[1], frameY), ray3d::Dot(p.n[1], frameX));
    const Vec3 arcNormal = phi > 0.0 ? p.t : ray3d::Scale(p.t, -1.0);
    const double arcSweep = std::fabs(phi);
    // The end curve runs from the face-A tangent point to the face-B one. An ellipse's parameter is
    // the angle round the cylinder, so it sweeps what the arc would.
    const int from[2] = {a0, a1};
    const int to[2] = {b0, b1};
    for (int k = 0; k < 2; ++k) {
      for (const FilletMitrePlan& m : mitres) {
        const FilletEdgePlan& first = plans[static_cast<std::size_t>(m.plan[0])];
        if (m.vertex != p.v[k] || &first == &p)
          continue;
        const int fk = first.v[0] == m.vertex ? 0 : 1;
        p.endCurve[k] = first.endCurve[fk];  // the two fillets share it
        p.endCurveFromB[k] = r.edges[static_cast<std::size_t>(p.endCurve[k])].v0 != from[k];
      }
      if (p.endCurve[k] >= 0)
        continue;
      const double along = ray3d::Dot(p.cut[k], arcNormal);
      const Vec3 minor = ray3d::Cross(arcNormal, p.cut[k]);
      if (!(ray3d::Length(minor) > 1e-9)) {
        p.endCurve[k] = AddArc(&r, from[k], to[k], p.axisPt[k], arcNormal, arcSweep);
        continue;
      }
      const Vec3 normal = along > 0.0 ? p.cut[k] : ray3d::Scale(p.cut[k], -1.0);
      p.endCurve[k] = AddEllipse(&r, from[k], to[k], p.axisPt[k], normal, ray3d::Cross(minor, normal),
                                 radius / std::fabs(along), radius, arcSweep);
    }
  }

  // Unrequested edges ending on a touched vertex follow the face they share with the fillet: at an
  // open end the one face, and beside two rounded edges either face, which end at the same point.
  for (std::size_t ei = 0; ei < r.edges.size(); ++ei) {
    if (isRequested(static_cast<int>(ei)) || ei >= uses.count.size())
      continue;
    Edge& x = r.edges[ei];
    for (int endSel = 0; endSel < 2; ++endSel) {
      const int vk = endSel == 0 ? x.v0 : x.v1;
      const auto it = atVertex.find(vk);
      if (it == atVertex.end())
        continue;
      const FilletEdgePlan& p = plans[static_cast<std::size_t>(it->second.front())];
      int repl = -1;
      for (int which = 0; which < 2 && repl < 0; ++which)
        for (const int xf : uses.face[ei])
          if (xf == p.face[which]) {
            const auto vt = tangentVert.find({vk, p.face[which]});
            if (vt != tangentVert.end())
              repl = vt->second;
            break;
          }
      if (repl < 0)
        continue;
      if (endSel == 0)
        x.v0 = repl;
      else
        x.v1 = repl;
    }
    if (LineTurnedRound(s, s.edges[ei], r, x))
      return fail(Problem::FilletRadiusTooLarge);
    // A shortened arc keeps its centre and radius; only its start direction is re-anchored.
    if (x.kind == CurveKind::Arc || x.kind == CurveKind::Ellipse) {
      const Vec3 toStart = ray3d::Sub(r.vertices[static_cast<std::size_t>(x.v0)].p, x.frame.origin);
      const Vec3 z = ray3d::Normalize(x.frame.zAxis);
      const Vec3 nx = ray3d::Sub(toStart, ray3d::Scale(z, ray3d::Dot(toStart, z)));
      if (ray3d::Length(nx) > 1e-12) {
        x.frame.xAxis = ray3d::Normalize(nx);
        x.frame.yAxis = ray3d::Normalize(ray3d::Cross(z, x.frame.xAxis));
      }
    }
  }

  // Each requested edge becomes its face's tangent line, keeping the sense the loop already had.
  for (const FilletEdgePlan& p : plans)
    for (int which = 0; which < 2; ++which)
      r.faces[static_cast<std::size_t>(p.face[which])]
          .loops[static_cast<std::size_t>(p.loop[which])]
          .uses[static_cast<std::size_t>(p.slot[which])] = EdgeUse{p.tan[which], p.rev[which]};

  // Close whatever gaps that left. At a corner the lines already meet, so nothing is inserted; at an
  // open end the third face gets the end curve.
  const auto useFrom = [&](const EdgeUse& u) {
    const Edge& x = r.edges[static_cast<std::size_t>(u.edge)];
    return u.reversed ? x.v1 : x.v0;
  };
  const auto useTo = [&](const EdgeUse& u) {
    const Edge& x = r.edges[static_cast<std::size_t>(u.edge)];
    return u.reversed ? x.v0 : x.v1;
  };
  std::map<std::pair<int, int>, int> arcByEnds;
  for (const FilletEdgePlan& p : plans)
    for (int k = 0; k < 2; ++k) {
      const Edge& a = r.edges[static_cast<std::size_t>(p.endCurve[k])];
      arcByEnds[{std::min(a.v0, a.v1), std::max(a.v0, a.v1)}] = p.endCurve[k];
    }
  for (Face& f : r.faces)
    for (Loop& lp : f.loops) {
      for (std::size_t i = 0; i < lp.uses.size(); ++i) {
        const std::size_t j = (i + 1) % lp.uses.size();
        const int to = useTo(lp.uses[i]);
        const int from = useFrom(lp.uses[j]);
        if (to == from)
          continue;
        const auto it = arcByEnds.find({std::min(to, from), std::max(to, from)});
        if (it == arcByEnds.end())
          continue;  // not a gap this fillet opened; Validate will report it
        const Edge& a = r.edges[static_cast<std::size_t>(it->second)];
        lp.uses.insert(lp.uses.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                       EdgeUse{it->second, to == a.v1});
        ++i;  // step over what was just inserted
      }
    }

  // The cylinders. The ring takes the OPPOSITE sense to face A's use of the tangent line, which is
  // what makes every edge used once each way; the rest of it follows from where that leaves off.
  for (FilletEdgePlan& p : plans) {
    const int kEnd = p.rev[0] ? 1 : 0;
    const int kFar = 1 - kEnd;
    Loop lp;
    lp.uses.push_back(EdgeUse{p.tan[0], !p.rev[0]});
    p.cylCurveRev[kEnd] = p.endCurveFromB[kEnd];
    p.cylCurveRev[kFar] = !p.endCurveFromB[kFar];
    lp.uses.push_back(EdgeUse{p.endCurve[kEnd], p.cylCurveRev[kEnd]});
    lp.uses.push_back(EdgeUse{p.tan[1], kEnd == 1});
    lp.uses.push_back(EdgeUse{p.endCurve[kFar], p.cylCurveRev[kFar]});

    const Vec3 frameX = p.n[0];
    const double phi = std::atan2(ray3d::Dot(p.n[1], ray3d::Normalize(ray3d::Cross(p.t, p.n[0]))),
                                  ray3d::Dot(p.n[1], frameX));
    const Vec3 axisZ = phi > 0.0 ? p.t : ray3d::Scale(p.t, -1.0);
    Face f;
    f.surface.kind = SurfaceKind::Cylinder;
    f.surface.radius = radius;
    f.surface.height =
        ray3d::Length(ray3d::Sub(p.axisPt[1], p.axisPt[0]));  // shorter than the edge at a corner
    f.surface.frame.zAxis = axisZ;
    f.surface.frame.xAxis = frameX;
    f.surface.frame.yAxis = ray3d::Normalize(ray3d::Cross(axisZ, frameX));
    f.surface.frame.origin = phi > 0.0 ? p.axisPt[0] : p.axisPt[1];
    f.uStart = 0.0;
    f.uEnd = std::fabs(phi);
    f.loops.push_back(std::move(lp));
    r.faces.push_back(std::move(f));
    if (!r.shells.empty())
      r.shells.front().faces.push_back(static_cast<int>(r.faces.size()) - 1);
  }

  // The corner patches. Three great-circle arcs, each shared with one cylinder and used the other
  // way round here — which is what keeps the shell orientable without a second rule.
  for (FilletCornerPlan& c : corners) {
    int found = 0;
    for (const FilletEdgePlan& p : plans)
      for (int k = 0; k < 2; ++k) {
        if (p.v[k] != c.vertex)
          continue;
        if (found >= 3)
          return fail(Problem::FilletVertexNotSimple);
        c.arc[found] = p.endCurve[k];
        c.arcRevForSphere[found] = !p.cylCurveRev[k];
        ++found;
      }
    if (found != 3)
      return fail(Problem::FilletVertexNotSimple);

    // Chain the three into a ring head-to-tail rather than assuming the order they were collected.
    Loop lp;
    std::array<bool, 3> used{false, false, false};
    int at = -1;
    for (int step = 0; step < 3; ++step) {
      int pick = -1;
      for (int i = 0; i < 3 && pick < 0; ++i) {
        if (used[static_cast<std::size_t>(i)])
          continue;
        const Edge& a = r.edges[static_cast<std::size_t>(c.arc[i])];
        const int from = c.arcRevForSphere[i] ? a.v1 : a.v0;
        if (at < 0 || from == at)
          pick = i;
      }
      if (pick < 0)
        return fail(Problem::FilletResultInvalid);
      used[static_cast<std::size_t>(pick)] = true;
      const Edge& a = r.edges[static_cast<std::size_t>(c.arc[pick])];
      at = c.arcRevForSphere[pick] ? a.v0 : a.v1;
      lp.uses.push_back(EdgeUse{c.arc[pick], c.arcRevForSphere[pick]});
    }

    // The patch, in a frame whose pole is the normal square to the other two and whose X is the one of
    // those two that makes the turn to the other CCW. The three tangent points then sit at
    // (u,v) = (0,0), (turn,0) and the pole, so the patch IS the rectangle [0, turn] x [0, pi/2].
    Vec3 nx = ray3d::Normalize(s.faces[static_cast<std::size_t>(c.face[0])].surface.frame.zAxis);
    Vec3 ny = ray3d::Normalize(s.faces[static_cast<std::size_t>(c.face[1])].surface.frame.zAxis);
    const Vec3 nz = ray3d::Normalize(s.faces[static_cast<std::size_t>(c.face[2])].surface.frame.zAxis);
    if (ray3d::Dot(ray3d::Cross(nx, ny), nz) < 0.0)
      std::swap(nx, ny);
    Face f;
    f.surface.kind = SurfaceKind::Sphere;
    f.surface.radius = radius;
    f.surface.frame.origin = c.centre;
    f.surface.frame.xAxis = nx;
    f.surface.frame.yAxis = ray3d::Normalize(ray3d::Cross(nz, nx));
    f.surface.frame.zAxis = nz;
    f.uStart = 0.0;
    f.uEnd = std::acos(std::clamp(ray3d::Dot(nx, ny), -1.0, 1.0));
    f.vStart = 0.0;
    f.vEnd = kHalfPi;
    f.loops.push_back(std::move(lp));
    r.faces.push_back(std::move(f));
    if (!r.shells.empty())
      r.shells.front().faces.push_back(static_cast<int>(r.faces.size()) - 1);
  }

  CompactUnused(&r);
  r.recipe = Recipe{};
  const Problem why = Validate(r);
  if (why != Problem::Ok)
    return fail(Problem::FilletResultInvalid);
  *out = std::move(r);
  if (outWhy)
    *outWhy = Problem::Ok;
  return true;
}

} // namespace brep
