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

// --- REQ-331: CHAMFER, the flat bevel (ADR-046 amendment (k)) ------------------------------------
//
// The chamfer has exactly the fillet's TOPOLOGY delta and none of its geometry, which is why this
// is a sibling of the builder above rather than a mode of it. `V + 2`, `E + 3`, `F + 1` per edge,
// box 8/12/6 -> 10/15/7 — but a `Plane` where the fillet builds a `Cylinder`, and a `Line` where it
// builds an `Arc`.
//
// Three things are genuinely simpler here, and each is a place the fillet had to work:
//
//   * **There is no model to convert.** The fillet states "a rolling ball" because the model decides
//     the setback, `d = r / tan(theta/2)`. A chamfer's input IS the setback, at every dihedral.
//     Where the fillet lands is derived; where the chamfer lands is given.
//   * **The bevel plane is the plane through the two cut lines**, and its outward normal is
//     `-normalize(uA + uB)` — the in-face perpendiculars the precondition block already computes
//     (they are what the concavity test is built on). Nothing new is derived.
//   * **A corner is a VERTEX, not a facet.** Three planes in general position meet at exactly one
//     point; three cylinders do not, which is precisely why the fillet needs a spherical patch to
//     close the gap it leaves. So a corner gains one vertex, three edges and NO face.
//     The visible consequence is that each bevel face is a HEXAGON — a rectangle with a V-notch
//     bitten out of each end by its two neighbours — which is a six-vertex straight-edged loop on a
//     plane, and `PlaneFaceArea` integrates over loops already.
//
// Everywhere else a cut line simply runs on until it meets the next face, whatever that face's slant:
// the end face at an open end, and the third edge where only two of a corner's edges are bevelled. Two
// planes meet in a straight line, so nothing curved appears. In the second case both bevels must reach
// the sharp edge at the same place, which they do when the two faces beside it lean alike.
//
// One pass over the original solid, per amendment (j)(4) and for the identical reason: after the
// first chamfer the shared vertex is gone.


/// One requested edge, and everything derived from it. The fillet's twin, minus the axis (a bevel
/// has no axis) and with a straight end edge in place of the arc.
struct ChamferEdgePlan {
  int edge = -1;
  int face[2] = {-1, -1};      ///< [0] = A, [1] = B, in `BuildEdgeUseTable` order.
  bool rev[2] = {false, false};
  int loop[2] = {-1, -1};
  int slot[2] = {-1, -1};
  Vec3 t{};                    ///< unit, from `v[0]` toward `v[1]`
  Vec3 n[2]{};                 ///< the two faces' outward normals
  Vec3 u[2]{};                 ///< in-face unit perpendicular to the edge, INTO the material
  int v[2] = {-1, -1};         ///< the original endpoints
  int tan[2] = {-1, -1};       ///< the two cut-line edges, stored end0 -> end1
  int endEdge[2] = {-1, -1};   ///< the closing line of an end that is not a corner; -1 at a corner
  bool endFromB[2] = {false, false};  ///< that line is stored B-side -> A-side rather than A -> B
  Vec3 planeN{};               ///< the bevel's outward normal
  double planeD = 0.0;         ///< `planeN . x = planeD`
};

/// A vertex where all three edges are being chamfered. Unlike the fillet's, it carries no face —
/// the three bevel planes meet at `point`, so there is nothing to close.
struct ChamferCornerPlan {
  int vertex = -1;
  Vec3 point{};
};

}  // namespace

bool ChamferEdgesGeneral(const Solid& s, const std::vector<int>& edgeIndices, double distance,
                         Solid* out, Problem* outWhy) {
  if (!out)
    return false;
  const auto fail = [&](Problem why) { return Fail(why, outWhy); };
  if (!AllFinite({distance}))
    return fail(Problem::NonFiniteParameter);
  if (!(distance > 0.0))
    return fail(Problem::ChamferDistanceNotPositive);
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

  const auto isRequested = [&](int ei) { return std::binary_search(req.begin(), req.end(), ei); };

  // --- Per-edge validation and geometry ------------------------------------------------------------
  std::vector<ChamferEdgePlan> plans;
  plans.reserve(req.size());
  for (const int ei : req) {
    const std::size_t e = static_cast<std::size_t>(ei);
    if (uses.count[e] != 2)
      return fail(Problem::EdgeNotUsedTwice);
    const Edge& ed = s.edges[e];
    if (ed.kind != CurveKind::Line)
      return fail(Problem::ChamferEdgeNotLine);

    ChamferEdgePlan p;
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
      return fail(Problem::ChamferFaceNotPlanar);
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
      return fail(Problem::ChamferFacesParallel);

    // The in-face perpendiculars, pointing into each face's material. Same construction the fillet's
    // precondition uses, and here they carry the whole bevel: the cut lines sit `distance` along
    // them, and their sum fixes the plane.
    const Vec3 dirA = p.rev[0] ? ray3d::Scale(p.t, -1.0) : p.t;
    const Vec3 dirB = p.rev[1] ? ray3d::Scale(p.t, -1.0) : p.t;
    p.u[0] = ray3d::Normalize(ray3d::Cross(p.n[0], dirA));
    p.u[1] = ray3d::Normalize(ray3d::Cross(p.n[1], dirB));
    if (!(ray3d::Dot(p.u[0], p.n[1]) < -1e-9))
      return fail(Problem::ChamferEdgeConcave);

    // The precondition, per amendment (i): the cut has to stay inside each adjacent face. No trig —
    // `distance` IS the setback (amendment (k)(2)), where the fillet has to convert first.
    const auto reach = [&](const Face& f, const Vec3& dir) {
      double m = 0.0;
      for (const int vi : FaceVertexSet(s, f))
        m = std::max(m, ray3d::Dot(ray3d::Sub(s.vertices[static_cast<std::size_t>(vi)].p, p0), dir));
      return m;
    };
    if (!(distance < reach(fA, p.u[0]) - 1e-9) || !(distance < reach(fB, p.u[1]) - 1e-9))
      return fail(Problem::ChamferDistanceTooLarge);

    // The bevel plane: through both cut lines, so its outward normal bisects the two faces' outward
    // normals. `u` points INTO the material, hence the negation.
    const Vec3 bis = ray3d::Add(p.u[0], p.u[1]);
    if (!(ray3d::Length(bis) > 1e-12))
      return fail(Problem::ChamferFacesParallel);
    p.planeN = ray3d::Scale(ray3d::Normalize(bis), -1.0);
    p.planeD = ray3d::Dot(p.planeN, ray3d::Add(p0, ray3d::Scale(p.u[0], distance)));
    plans.push_back(p);
  }

  // --- Classify every vertex a requested edge touches ----------------------------------------------
  std::map<int, std::vector<int>> atVertex;  // original vertex -> requested plan slots
  for (std::size_t i = 0; i < plans.size(); ++i)
    for (const int vk : plans[i].v)
      atVertex[vk].push_back(static_cast<int>(i));

  std::vector<int> degree(s.vertices.size(), 0);
  for (const Edge& ed : s.edges) {
    ++degree[static_cast<std::size_t>(ed.v0)];
    ++degree[static_cast<std::size_t>(ed.v1)];
  }

  std::vector<ChamferCornerPlan> corners;
  // Where the cut lines end, as an offset from the vertex. Named by (original vertex, original face).
  std::map<std::pair<int, int>, Vec3> cutOffset;
  for (const auto& [vk, slots] : atVertex) {
    if (degree[static_cast<std::size_t>(vk)] != 3)
      return fail(Problem::ChamferVertexNotSimple);
    std::vector<int> around;
    for (std::size_t fi = 0; fi < s.faces.size(); ++fi) {
      const std::vector<int> vs = FaceVertexSet(s, s.faces[fi]);
      if (std::binary_search(vs.begin(), vs.end(), vk))
        around.push_back(static_cast<int>(fi));
    }
    if (around.size() != 3)
      return fail(Problem::ChamferVertexNotSimple);
    for (const int fi : around)
      if (s.faces[static_cast<std::size_t>(fi)].surface.kind != SurfaceKind::Plane)
        return fail(slots.size() == 1 ? Problem::ChamferEndFaceUnsupported : Problem::ChamferFaceNotPlanar);
    const auto normalOf = [&](int fi) {
      return ray3d::Normalize(s.faces[static_cast<std::size_t>(fi)].surface.frame.zAxis);
    };
    std::vector<Vec3> onSharp;
    for (const int fi : around) {
      std::vector<Vec3> cuts;  // the in-face direction of each cut line in this face
      int beyond = -1;         // the face the cut line runs into when it is the only one
      for (const int si : slots) {
        const ChamferEdgePlan& p = plans[static_cast<std::size_t>(si)];
        for (int which = 0; which < 2; ++which)
          if (p.face[which] == fi) {
            cuts.push_back(p.u[which]);
            for (const int other : around)
              if (other != fi && other != p.face[1 - which])
                beyond = other;
          }
      }
      if (cuts.empty())
        continue;
      Vec3 at{};
      const bool alone = cuts.size() == 1;
      if (!SolveThreePlanes(normalOf(fi), 0.0, cuts[0], distance, alone ? normalOf(beyond) : cuts[1],
                            alone ? 0.0 : distance, &at))
        return fail(Problem::ChamferVertexNotSimple);
      cutOffset[{vk, fi}] = at;
      if (alone)
        onSharp.push_back(at);
    }
    if (slots.size() == 2 && ray3d::Length(ray3d::Sub(onSharp[0], onSharp[1])) > 1e-9 * (1.0 + distance))
      return fail(Problem::ChamferCornerPartial);
    if (slots.size() != 3)
      continue;

    // Where the three bevels meet. Three planes, one point — the whole reason this corner needs no
    // face where the fillet needs an octant.
    const ChamferEdgePlan& q0 = plans[static_cast<std::size_t>(slots[0])];
    const ChamferEdgePlan& q1 = plans[static_cast<std::size_t>(slots[1])];
    const ChamferEdgePlan& q2 = plans[static_cast<std::size_t>(slots[2])];
    ChamferCornerPlan c;
    c.vertex = vk;
    if (!SolveThreePlanes(q0.planeN, q0.planeD, q1.planeN, q1.planeD, q2.planeN, q2.planeD, &c.point))
      return fail(Problem::ChamferCornerTooSkewed);
    // Each pair of bevels has to leave a face before the third bevel takes them, and all three to meet
    // inside the solid; a corner that leans far enough over breaks that.
    for (const int fi : around) {
      const Vec3 onFace = ray3d::Add(s.vertices[static_cast<std::size_t>(vk)].p, cutOffset.at({vk, fi}));
      for (const ChamferEdgePlan* q : {&q0, &q1, &q2})
        if (q->face[0] != fi && q->face[1] != fi && !(ray3d::Dot(q->planeN, onFace) < q->planeD - 1e-9 * distance))
          return fail(Problem::ChamferCornerTooSkewed);
      if (!(ray3d::Dot(normalOf(fi), ray3d::Sub(c.point, onFace)) < -1e-9 * distance))
        return fail(Problem::ChamferCornerTooSkewed);
    }
    corners.push_back(c);
  }

  // Does the whole REQUEST fit? Same question, same answer and the same helper as the fillet's —
  // ADR-046 amendment (l). The per-edge check above measures this distance against the ORIGINAL
  // face, so it sees neither what another requested edge takes out of that face nor one edge's two
  // ends eating each other. `CHAMFER 6` on the two 20-long top edges of a 20 x 10 x 8 box was
  // ACCEPTED and returned a self-intersecting solid reporting volume 880.
  //
  // What an end takes off an edge's own LENGTH is the longer of its two cut lines' losses there. It is
  // negative where a cut line runs on past the edge's own end, as it does round an inside corner.
  {
    std::vector<BlendSpan> spans;
    spans.reserve(plans.size());
    for (const ChamferEdgePlan& p : plans) {
      BlendSpan b;
      for (int k = 0; k < 2; ++k) {
        b.v[k] = p.v[k];
        b.p[k] = s.vertices[static_cast<std::size_t>(p.v[k])].p;
        b.face[k] = p.face[k];
        b.u[k] = p.u[k];
        const double sense = k == 0 ? 1.0 : -1.0;
        b.consumed[k] = std::max(sense * ray3d::Dot(cutOffset.at({p.v[k], p.face[0]}), p.t),
                                 sense * ray3d::Dot(cutOffset.at({p.v[k], p.face[1]}), p.t));
      }
      b.t = p.t;
      b.length = ray3d::Length(ray3d::Sub(b.p[1], b.p[0]));
      b.setback = distance;
      spans.push_back(b);
    }
    switch (BlendsFit(spans)) {
    case BlendFit::EdgeTooShort:
      return fail(Problem::ChamferEdgeTooShortForItsCorners);
    case BlendFit::Overlaps:
      return fail(Problem::ChamferDistanceOverlapsAnother);
    case BlendFit::Ok:
      break;
    }
  }

  // --- Build ----------------------------------------------------------------------------------------
  Solid r = s;

  std::map<std::pair<int, int>, int> cutVert;
  for (const auto& [vk, slots] : atVertex) {
    int sharp = -1;  // beside two bevelled edges, the two faces along the third share the point on it
    for (const auto& [key, off] : cutOffset) {
      if (key.first != vk)
        continue;
      const auto touches = std::count_if(slots.begin(), slots.end(), [&](int si) {
        const ChamferEdgePlan& p = plans[static_cast<std::size_t>(si)];
        return p.face[0] == key.second || p.face[1] == key.second;
      });
      const bool shares = slots.size() == 2 && touches == 1;
      const int id = shares && sharp >= 0
                         ? sharp
                         : AddVertex(&r, ray3d::Add(s.vertices[static_cast<std::size_t>(vk)].p, off));
      if (shares)
        sharp = id;
      cutVert[key] = id;
    }
  }

  // Each corner's meeting point, and the three edges that run out to the faces around it.
  std::map<int, int> cornerVert;                    // original vertex -> new vertex
  std::map<std::pair<int, int>, int> cornerSpoke;   // (original vertex, face) -> edge
  for (const ChamferCornerPlan& c : corners) {
    const int kv = AddVertex(&r, c.point);
    cornerVert[c.vertex] = kv;
    for (const int si : atVertex[c.vertex]) {
      const ChamferEdgePlan& p = plans[static_cast<std::size_t>(si)];
      for (const int fi : p.face) {
        const std::pair<int, int> key{c.vertex, fi};
        if (cornerSpoke.count(key))
          continue;
        cornerSpoke[key] = AddLine(&r, kv, cutVert.at(key));
      }
    }
  }

  // The cut lines, and the closing edge of every other end. Two bevels that meet at a corner whose third
  // edge stays sharp share theirs.
  std::map<std::pair<int, int>, int> endByEnds;
  for (ChamferEdgePlan& p : plans) {
    for (int which = 0; which < 2; ++which)
      p.tan[which] = AddLine(&r, cutVert.at({p.v[0], p.face[which]}),
                             cutVert.at({p.v[1], p.face[which]}));
    for (int k = 0; k < 2; ++k)
      if (!cornerVert.count(p.v[k])) {
        const int a = cutVert.at({p.v[k], p.face[0]}), b = cutVert.at({p.v[k], p.face[1]});
        const auto [it, isNew] = endByEnds.try_emplace({std::min(a, b), std::max(a, b)}, -1);
        if (isNew)
          it->second = AddLine(&r, a, b);
        p.endEdge[k] = it->second;
        p.endFromB[k] = r.edges[static_cast<std::size_t>(it->second)].v0 != a;
      }
  }

  // Unrequested edges ending on a touched vertex follow the face they share with the bevel: at an open
  // end the one face, and beside two bevelled edges either face, which end at the same point.
  for (std::size_t ei = 0; ei < r.edges.size(); ++ei) {
    if (isRequested(static_cast<int>(ei)) || ei >= uses.count.size())
      continue;
    Edge& x = r.edges[ei];
    for (int endSel = 0; endSel < 2; ++endSel) {
      const int vk = endSel == 0 ? x.v0 : x.v1;
      const auto it = atVertex.find(vk);
      if (it == atVertex.end())
        continue;
      const ChamferEdgePlan& p = plans[static_cast<std::size_t>(it->second.front())];
      int repl = -1;
      for (int which = 0; which < 2 && repl < 0; ++which)
        for (const int xf : uses.face[ei])
          if (xf == p.face[which]) {
            const auto vt = cutVert.find({vk, p.face[which]});
            if (vt != cutVert.end())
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
      return fail(Problem::ChamferDistanceTooLarge);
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

  // Each requested edge becomes its face's cut line, keeping the sense the loop already had.
  for (const ChamferEdgePlan& p : plans)
    for (int which = 0; which < 2; ++which)
      r.faces[static_cast<std::size_t>(p.face[which])]
          .loops[static_cast<std::size_t>(p.loop[which])]
          .uses[static_cast<std::size_t>(p.slot[which])] = EdgeUse{p.tan[which], p.rev[which]};

  // Close whatever gaps that left in the ORIGINAL faces. At a corner the two cut lines in a shared
  // face already meet at their common vertex, so nothing is inserted; at an open end the third face
  // gets the closing edge. Same shape as the fillet's arc insertion, with a line.
  const auto useFrom = [&](const EdgeUse& u) {
    const Edge& x = r.edges[static_cast<std::size_t>(u.edge)];
    return u.reversed ? x.v1 : x.v0;
  };
  const auto useTo = [&](const EdgeUse& u) {
    const Edge& x = r.edges[static_cast<std::size_t>(u.edge)];
    return u.reversed ? x.v0 : x.v1;
  };
  for (Face& f : r.faces)
    for (Loop& lp : f.loops)
      for (std::size_t i = 0; i < lp.uses.size(); ++i) {
        const std::size_t j = (i + 1) % lp.uses.size();
        const int to = useTo(lp.uses[i]);
        const int from = useFrom(lp.uses[j]);
        if (to == from)
          continue;
        const auto it = endByEnds.find({std::min(to, from), std::max(to, from)});
        if (it == endByEnds.end())
          continue;  // not a gap this chamfer opened; Validate will report it
        const Edge& a = r.edges[static_cast<std::size_t>(it->second)];
        lp.uses.insert(lp.uses.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                       EdgeUse{it->second, to == a.v1});
        ++i;  // step over what was just inserted
      }

  // The bevels. Four uses at a plain edge, six where a corner V-notches an end: cut line A out,
  // whatever closes end 1, cut line B back, whatever closes end 0. The ring takes the OPPOSITE sense
  // to face A's use of its cut line, which is what leaves every edge used once each way.
  for (const ChamferEdgePlan& p : plans) {
    Loop lp;
    const int kEnd = p.rev[0] ? 1 : 0;  // the endpoint face A's cut line is walked TOWARD
    const int kFar = 1 - kEnd;
    // Close endpoint `k`, walking from face A's cut point to face B's when `aToB`, or back the
    // other way when not.
    const auto closeEnd = [&](int k, bool aToB) {
      if (!cornerVert.count(p.v[k])) {
        lp.uses.push_back(EdgeUse{p.endEdge[k], aToB == p.endFromB[k]});
        return;
      }
      // A corner replaces that single edge with two spokes through the meeting point, which is what
      // makes this face a hexagon. Each spoke is stored corner -> face, so the leg TOWARD the corner
      // is reversed and the leg away from it is not.
      const int from = aToB ? p.face[0] : p.face[1];
      const int to = aToB ? p.face[1] : p.face[0];
      lp.uses.push_back(EdgeUse{cornerSpoke.at({p.v[k], from}), true});
      lp.uses.push_back(EdgeUse{cornerSpoke.at({p.v[k], to}), false});
    };
    lp.uses.push_back(EdgeUse{p.tan[0], !p.rev[0]});
    closeEnd(kEnd, true);
    lp.uses.push_back(EdgeUse{p.tan[1], kEnd == 1});
    closeEnd(kFar, false);

    Face f;
    f.surface = PlaneSurface(r.vertices[static_cast<std::size_t>(cutVert.at({p.v[0], p.face[0]}))].p,
                             p.planeN);
    f.loops.push_back(std::move(lp));
    r.faces.push_back(std::move(f));
    if (!r.shells.empty())
      r.shells.front().faces.push_back(static_cast<int>(r.faces.size()) - 1);
  }

  CompactUnused(&r);
  r.recipe = Recipe{};
  const Problem why = Validate(r);
  if (why != Problem::Ok)
    return fail(Problem::ChamferResultInvalid);
  *out = std::move(r);
  if (outWhy)
    *outWhy = Problem::Ok;
  return true;
}

bool ChamferEdge(const Solid& s, int edgeIndex, double distance, Solid* out, Problem* outWhy) {
  return ChamferEdgesGeneral(s, std::vector<int>{edgeIndex}, distance, out, outWhy);
}

bool ChamferEdges(const Solid& s, const std::vector<int>& edgeIndices, double distance, Solid* out,
                  Problem* outWhy) {
  return ChamferEdgesGeneral(s, edgeIndices, distance, out, outWhy);
}

} // namespace brep
