#include "CadCommandsInternal.hpp"
#include "modify/CadModifyInternal.hpp"
#include "modify/CadCurveEditInternal.hpp"
#include "CadBlocks.hpp"
#include "CadCoordinateFrame.hpp"
#include <GoSurvey/Geometry/geom2d.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

void ExecuteJoinSelection(AppCommandState& st, std::vector<std::string>& log);

void ExecuteJoinSelection(AppCommandState& st, std::vector<std::string>& log) {
  if (PaperLayout* paper = ActivePaperGeometryTarget(st)) {
    // Keep the established JOIN edge walk as the single source of connectivity and path rules.
    // Its input is a small, isolated command state populated only from this layout's paper stores;
    // no model-space geometry is read or modified by this branch.
    AppCommandState paperJoin;
    paperJoin.activeSpaceIndex = kModelSpaceIndex;
    paperJoin.drawing.currentLayer = st.drawing.currentLayer;
    paperJoin.drawing.currentColor = st.drawing.currentColor;
    paperJoin.drawing.userLinesFlat.assign(paper->paperLines.begin(), paper->paperLines.end());
    paperJoin.drawing.userLineAttrs = paper->paperLineAttrs;
    paperJoin.drawing.userPolylineOffsets = paper->paperPolyOffsets;
    paperJoin.drawing.userPolylineVerts.assign(paper->paperPolyVerts.begin(), paper->paperPolyVerts.end());
    paperJoin.drawing.userPolylineVertsBulge = paper->paperPolyVertsBulge;
    paperJoin.drawing.userPolylineClosed = paper->paperPolyClosed;
    paperJoin.drawing.userPolylineAttrs = paper->paperPolyAttrs;

    int unsupported = 0;
    for (const PaperEntityRef& ref : st.selectedPaperEntities) {
      if (ref.type == PaperEntityRef::Type::Line) {
        if (ref.index < 0 || static_cast<size_t>(ref.index) >= paperJoin.drawing.lineCount()) {
          ++unsupported;
          continue;
        }
        paperJoin.selection.push_back({SelectedEntity::Type::LineSeg, ref.index});
      } else if (ref.type == PaperEntityRef::Type::Polyline) {
        if (ref.index < 0 || static_cast<size_t>(ref.index) + 1 >= paperJoin.drawing.userPolylineOffsets.size()) {
          ++unsupported;
          continue;
        }
        paperJoin.selection.push_back({SelectedEntity::Type::Polyline, ref.index});
      } else {
        ++unsupported;
      }
    }
    if (unsupported > 0)
      log.push_back("JOIN — " + std::to_string(unsupported) + " selected paper object" +
                    (unsupported == 1 ? " ignored" : "s ignored") +
                    ": paper JOIN supports lines and polylines.");

    std::vector<std::string> paperLog;
    ExecuteJoinSelection(paperJoin, paperLog);
    const bool joined = std::any_of(paperLog.begin(), paperLog.end(), [](const std::string& entry) {
      return entry.rfind("JOIN — created ", 0) == 0;
    });
    if (!joined) {
      log.insert(log.end(), paperLog.begin(), paperLog.end());
      st.selectedPaperEntities.clear();
      return;
    }

    PushUndoSnapshot(st, "Join paper geometry");
    paper->paperLines.assign(paperJoin.drawing.userLinesFlat.begin(), paperJoin.drawing.userLinesFlat.end());
    paper->paperLineAttrs = std::move(paperJoin.drawing.userLineAttrs);
    paper->paperPolyOffsets = std::move(paperJoin.drawing.userPolylineOffsets);
    paper->paperPolyVerts.assign(paperJoin.drawing.userPolylineVerts.begin(), paperJoin.drawing.userPolylineVerts.end());
    paper->paperPolyVertsBulge = std::move(paperJoin.drawing.userPolylineVertsBulge);
    paper->paperPolyClosed = std::move(paperJoin.drawing.userPolylineClosed);
    paper->paperPolyAttrs = std::move(paperJoin.drawing.userPolylineAttrs);
    st.selectedPaperEntities.clear();
    BumpCadGpuCache(st);
    log.insert(log.end(), paperLog.begin(), paperLog.end());
    return;
  }

  // Same space guard as OVERKILL (issue 02). JOIN reaches model geometry from a sheet because a
  // MODEL selection survives the switch to paper space, so "JOIN - created 1 polyline(s)" could
  // consume two model lines the user could not see. That the selection persists is arguably right;
  // acting on it from a space that cannot show it is not.
  if (st.activeSpaceIndex != kModelSpaceIndex && !InFloatingModelSpace(st)) {
    log.push_back("JOIN — not available in paper space; switch to model space or a floating viewport.");
    return;
  }
  PushUndoSnapshot(st, "Join");
  using ST = SelectedEntity::Type;

  // REQ-087 / REQ-201. Feature lines in the selection are skipped by the edge walk below, and until
  // now that skip was silent — the user would see "JOIN — 2 edges joined" on a selection of three
  // objects and have no way to learn which one was left out. Joining two feature lines is not
  // merely unimplemented: it is undefined, because the shared endpoint would need one elevation and
  // the two lines each supply their own, and nothing in REQ-087 or REQ-088 says which wins.
  int featureLinesSkipped = 0;
  for (const auto& se : st.selection)
    if (se.type == ST::FeatureLine)
      ++featureLinesSkipped;
  if (featureLinesSkipped > 0)
    log.push_back("JOIN — " + std::to_string(featureLinesSkipped) + " feature line" +
                  (featureLinesSkipped == 1 ? "" : "s") +
                  " ignored: joining feature lines has no defined elevation at the shared end.");

  // The same disclosure for surfaces (issue 08). The edge walk below ignores them, and until now it
  // did so silently: real work would be reported ("JOIN — created 1 polyline(s)") while one selected
  // object was quietly left out. That is the failure mode ADR-036 (c) and req068-surface-selection's
  // own header describe - a skip and a success look identical right up until the user notices their
  // surface did not change and cannot find out why. MOVE already names it; this is the neighbour
  // that was missed.
  int surfacesSkipped = 0;
  for (const auto& se : st.selection)
    if (se.type == ST::Surface)
      ++surfacesSkipped;
  if (surfacesSkipped > 0)
    log.push_back("JOIN — " + std::to_string(surfacesSkipped) + " surface" +
                  (surfacesSkipped == 1 ? "" : "s") +
                  " ignored: a surface is derived from its definition, not linework that can be joined.");
  const int splinesSkipped = static_cast<int>(std::count_if(st.selection.begin(), st.selection.end(),
      [](const SelectedEntity& e) { return e.type == ST::Spline; }));
  if (splinesSkipped > 0)
    log.push_back("JOIN — " + std::to_string(splinesSkipped) + " spline" +
                  (splinesSkipped == 1 ? "" : "s") + " ignored: spline joining is not supported.");

  // z0/z1 carry each edge's endpoint elevations through the join (issue 01). Without them the
  // rebuilt polyline was written flat at datum, so joining two lines surveyed at 286 ft produced a
  // polyline at 0 - a silent loss of the one quantity that was actually measured in the field.
  struct Edge {
    double x0, y0, x1, y1;
    double z0 = 0.0, z1 = 0.0;  // issue #373: JOIN must respect Z, not just plan position
    int lineIx;
    int polyIx;
    double bulge = 0.0;  // REQ-316 / ADR-047: bulge traversing x0,y0 -> x1,y1 (0 = straight)
    // REQ-325 / ADR-053: the plane the bulge is measured in — world +Z for every straight edge and
    // every flat arc, an arc's own nx,ny,nz when it is tilted. Meaningless when bulge == 0.
    double nx = 0.0, ny = 0.0, nz = 1.0;
    int arcIx = -1;
  };
  std::vector<Edge> edges;
  // The same reach as PEDIT Join. It must not grow with the drawing: on a two-mile site that moved corners a foot.
  const double tol = 1e-3;

  auto readLine = [&](int idx, double* x0, double* y0, double* z0, double* x1, double* y1, double* z1) -> bool {
    const size_t k = static_cast<size_t>(idx);
    if (k >= st.drawing.lineCount())
      return false;
    *x0 = st.drawing.line(k).x0;
    *y0 = st.drawing.line(k).y0;
    *z0 = st.drawing.line(k).z0;
    *x1 = st.drawing.line(k).x1;
    *y1 = st.drawing.line(k).y1;
    *z1 = st.drawing.line(k).z1;
    return true;
  };

  auto polyBulgeAt = [&](int vi) -> double {
    return static_cast<size_t>(vi) < st.drawing.userPolylineVertsBulge.size()
               ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)]
               : 0.0;
  };
  // REQ-325 / ADR-053: a Polyline's own curved segment already carries a plane (e.g. re-joining a
  // polyline a previous JOIN gave a tilted arc) — read it instead of assuming world +Z.
  auto polyNormalAt = [&](int vi, double* nx, double* ny, double* nz) {
    const size_t k = static_cast<size_t>(vi) * 3;
    if (k + 2 < st.drawing.userPolylineVertsNormal.size()) {
      *nx = st.drawing.userPolylineVertsNormal[k];
      *ny = st.drawing.userPolylineVertsNormal[k + 1];
      *nz = st.drawing.userPolylineVertsNormal[k + 2];
    } else {
      *nx = 0.0; *ny = 0.0; *nz = 1.0;
    }
  };

  for (const auto& se : st.selection) {
    if (se.type == ST::LineSeg && se.index >= 0) {
      double x0 = 0.0, y0 = 0.0, z0 = 0.0, x1 = 0.0, y1 = 0.0, z1 = 0.0;
      if (!readLine(se.index, &x0, &y0, &z0, &x1, &y1, &z1))
        continue;
      Edge e{};
      e.x0 = x0; e.y0 = y0; e.x1 = x1; e.y1 = y1; e.z0 = z0; e.z1 = z1;
      e.lineIx = se.index; e.polyIx = -1;
      edges.push_back(e);
    } else if (se.type == ST::Arc && se.index >= 0) {
      // REQ-316 / ADR-047 + REQ-325 / ADR-053: an ARC contributes one bulge edge, flat or tilted —
      // its own plane rides along as this edge's normal (\ref Edge::nx). A tilted arc is only
      // refused later, per-component, when it turns out NOT coplanar with what it would join to.
      const size_t k = static_cast<size_t>(se.index);
      if (k >= st.drawing.userArcs.size())
        continue;
      const CadArc& a = st.drawing.userArcs[k];
      if (std::fabs(a.sweepRad) > 6.28318530717958647692 - 1e-6)
        continue;  // a full turn has no ends to meet anything
      // REQ-325 / ADR-053: an arc's true 3D endpoints are only ever `a.cx + r*cos/sin(angle)` when
      // it is flat — that formula assumes world X/Y are the arc's own in-plane axes, which is exactly
      // what a tilted arc's Arbitrary-Axis-Algorithm frame (`CurvePlane`) does NOT agree with. Using
      // it for a tilted arc silently computed a point nowhere near the real geometry (the bug this
      // fixed: JOIN's endpoint-coincidence test then finds nothing to connect at all).
      const ucs::Ucs plane = CurvePlane(a);
      const ray3d::Vec3 p0 = CurvePointAt(plane, a.r, a.startRad);
      const ray3d::Vec3 p1 = CurvePointAt(plane, a.r, a.startRad + a.sweepRad);
      const double bulge = std::tan(a.sweepRad * 0.25);
      Edge e{};
      e.x0 = p0.x; e.y0 = p0.y; e.z0 = p0.z;
      e.x1 = p1.x; e.y1 = p1.y; e.z1 = p1.z;
      e.lineIx = -1; e.polyIx = -1; e.bulge = bulge;
      e.nx = a.nx; e.ny = a.ny; e.nz = a.nz;
      e.arcIx = static_cast<int>(k);
      edges.push_back(e);
    } else if (se.type == ST::Polyline && se.index >= 0) {
      const int pi = se.index;
      if ((static_cast<size_t>(pi)+ 1) >= st.drawing.userPolylineOffsets.size())
        continue;
      const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
      const int v1 = st.drawing.userPolylineOffsets[(static_cast<size_t>(pi)+ 1)];
      const bool closed =
          static_cast<size_t>(pi) < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[static_cast<size_t>(pi)];
      for (int vi = v0; vi + 1 < v1; ++vi) {
        const double ax = st.drawing.vertex(vi).x;
        const double ay = st.drawing.vertex(vi).y;
        const double az = st.drawing.vertex(vi).z;
        const double bx = st.drawing.vertex(static_cast<size_t>(vi + 1)).x;
        const double by = st.drawing.vertex(static_cast<size_t>(vi + 1)).y;
        const double bz = st.drawing.vertex(static_cast<size_t>(vi + 1)).z;
        Edge e{};
        e.x0 = ax; e.y0 = ay; e.x1 = bx; e.y1 = by; e.z0 = az; e.z1 = bz;
        e.lineIx = -1; e.polyIx = pi; e.bulge = polyBulgeAt(vi);
        polyNormalAt(vi, &e.nx, &e.ny, &e.nz);
        edges.push_back(e);
      }
      if (closed && v1 - v0 >= 2) {
        const double ax = st.drawing.vertex(static_cast<size_t>(v1 - 1)).x;
        const double ay = st.drawing.vertex(static_cast<size_t>(v1 - 1)).y;
        const double az = st.drawing.vertex(static_cast<size_t>(v1 - 1)).z;
        const double bx = st.drawing.vertex(v0).x;
        const double by = st.drawing.vertex(v0).y;
        const double bz = st.drawing.vertex(v0).z;
        Edge e{};
        e.x0 = ax; e.y0 = ay; e.x1 = bx; e.y1 = by; e.z0 = az; e.z1 = bz;
        e.lineIx = -1; e.polyIx = pi; e.bulge = polyBulgeAt(v1 - 1);
        polyNormalAt(v1 - 1, &e.nx, &e.ny, &e.nz);
        edges.push_back(e);
      }
    }
  }
  if (edges.size() < 2) {
    log.push_back("JOIN — select at least two connected lines, arcs, or polylines.");
    st.selection.clear();
    return;
  }

  const int n = static_cast<int>(edges.size());
  struct UF {
    std::vector<int> p;
    explicit UF(int nn) : p(static_cast<size_t>(nn)) { std::iota(p.begin(), p.end(), 0); }
    int find(int x) {
      return p[static_cast<size_t>(x)] == x ? x : (p[static_cast<size_t>(x)] = find(p[static_cast<size_t>(x)]));
    }
    void unite(int a, int b) {
      a = find(a);
      b = find(b);
      if (a != b)
        p[static_cast<size_t>(a)] = b;
    }
  };
  UF uf(2 * n);
  // issue #373: two endpoints only coincide when they share the same 3D position, not just the
  // same plan (X/Y) position — otherwise a vertical run sharing a plan location at a different
  // elevation gets fused with the wrong endpoint and its vertices are discarded.
  auto nearPt = [&](double ax, double ay, double az, double bx, double by, double bz) {
    const double dx = ax - bx;
    const double dy = ay - by;
    const double dz = az - bz;
    return dx * dx + dy * dy + dz * dz <= tol * tol;
  };
  for (int i = 0; i < n; ++i) {
    for (int j = i + 1; j < n; ++j) {
      const Edge& A = edges[static_cast<size_t>(i)];
      const Edge& B = edges[static_cast<size_t>(j)];
      if (nearPt(A.x0, A.y0, A.z0, B.x0, B.y0, B.z0))
        uf.unite(2 * i, 2 * j);
      if (nearPt(A.x0, A.y0, A.z0, B.x1, B.y1, B.z1))
        uf.unite(2 * i, 2 * j + 1);
      if (nearPt(A.x1, A.y1, A.z1, B.x0, B.y0, B.z0))
        uf.unite(2 * i + 1, 2 * j);
      if (nearPt(A.x1, A.y1, A.z1, B.x1, B.y1, B.z1))
        uf.unite(2 * i + 1, 2 * j + 1);
    }
  }

  auto clusterOf = [&](int ep) { return uf.find(ep); };
  std::vector<char> edgeUsed(static_cast<size_t>(n), 0);
  std::unordered_set<int> lineDel;
  std::unordered_set<int> polyDel;
  std::unordered_set<int> arcDel;  // REQ-316 / ADR-047
  int polysOut = 0;
  int lonelyEdges = 0;  // REQ-316: selected objects that connect to nothing else

  for (int ei = 0; ei < n; ++ei) {
    if (edgeUsed[static_cast<size_t>(ei)])
      continue;
    std::vector<int> comp;
    std::vector<int> stk = {ei};
    edgeUsed[static_cast<size_t>(ei)] = 1;
    while (!stk.empty()) {
      const int cur = stk.back();
      stk.pop_back();
      comp.push_back(cur);
      const int cua = clusterOf(2 * cur);
      const int cub = clusterOf(2 * cur + 1);
      for (int ej = 0; ej < n; ++ej) {
        if (edgeUsed[static_cast<size_t>(ej)])
          continue;
        const int cva = clusterOf(2 * ej);
        const int cvb = clusterOf(2 * ej + 1);
        if (cua == cva || cua == cvb || cub == cva || cub == cvb) {
          edgeUsed[static_cast<size_t>(ej)] = 1;
          stk.push_back(ej);
        }
      }
    }

    // REQ-316 acceptance: a lone object that connects to nothing else in the selection is NOT
    // silently turned into a polyline — the drawing is left unchanged and the miss is reported.
    // A single multi-segment polyline is still allowed to normalise itself (comp holds >1 edge).
    if (comp.size() < 2) {
      ++lonelyEdges;
      continue;
    }

    // REQ-325 / ADR-053: a tilted-arc edge is only accepted into this component when its own plane
    // (already known — REQ-312 gives every ARC its own centre+normal, nothing to derive) agrees, to
    // JOIN's own tolerance, with the FAR endpoint of every edge directly touching it. The far
    // endpoint of a straight neighbor is enough to prove the whole neighbor lies in that plane (it
    // is a straight line, and its near end already sits on the plane by construction); a curved
    // neighbor is checked at its own endpoint only, an increment-1 approximation (full-curve
    // coplanarity is increment 2's rendering work, not JOIN's).
    {
      bool badTiltedArc = false;
      for (int ej : comp) {
        const Edge& E = edges[static_cast<size_t>(ej)];
        if (E.bulge == 0.0 || IsFlatNormal(E.nx, E.ny, E.nz) || E.arcIx < 0)
          continue;
        if (static_cast<size_t>(E.arcIx) >= st.drawing.userArcs.size()) {
          badTiltedArc = true;
          break;
        }
        const CadArc& a = st.drawing.userArcs[static_cast<size_t>(E.arcIx)];
        ucs::Ucs arcPlane{};
        if (!ucs::FromNormal(ray3d::Vec3{a.cx, a.cy, a.z}, ray3d::Vec3{a.nx, a.ny, a.nz}, &arcPlane)) {
          badTiltedArc = true;
          break;
        }
        const int k0 = clusterOf(2 * ej), k1 = clusterOf(2 * ej + 1);
        for (int oj : comp) {
          if (oj == ej)
            continue;
          const Edge& N = edges[static_cast<size_t>(oj)];
          const int u = clusterOf(2 * oj), v = clusterOf(2 * oj + 1);
          const bool uTouches = (u == k0 || u == k1), vTouches = (v == k0 || v == k1);
          if (!uTouches && !vTouches)
            continue;
          if (uTouches && vTouches)
            continue;  // both ends of a tiny loop touch the arc — nothing "far" to check
          const ray3d::Vec3 farPt = uTouches ? ray3d::Vec3{N.x1, N.y1, N.z1} : ray3d::Vec3{N.x0, N.y0, N.z0};
          if (std::fabs(ucs::SignedDistanceToPlane(arcPlane, farPt)) > static_cast<double>(tol)) {
            badTiltedArc = true;
            break;
          }
        }
        if (badTiltedArc)
          break;
      }
      if (badTiltedArc) {
        log.push_back("JOIN — skipped a group: a tilted arc does not share a plane with the edges it "
                      "would be joined to.");
        continue;
      }
    }

    struct Pt3 { double x, y, z; };
    std::unordered_map<int, Pt3> rep;
    // A corner a line or polyline gave is kept to the last digit; an arc's end is worked out from its angle.
    std::vector<int> drawnFirst = comp;
    std::stable_partition(drawnFirst.begin(), drawnFirst.end(), [&](int ej) { return edges[static_cast<size_t>(ej)].arcIx < 0; });
    for (int ej : drawnFirst) {
      const Edge& E = edges[static_cast<size_t>(ej)];
      const int k0 = clusterOf(2 * ej);
      const int k1 = clusterOf(2 * ej + 1);
      if (!rep.count(k0))
        rep[k0] = {E.x0, E.y0, E.z0};
      if (!rep.count(k1))
        rep[k1] = {E.x1, E.y1, E.z1};
    }

    std::unordered_map<int, int> deg;
    for (int ej : comp) {
      const int u = clusterOf(2 * ej);
      const int v = clusterOf(2 * ej + 1);
      deg[u]++;
      deg[v]++;
    }
    int odd = 0;
    for (const auto& kv : deg)
      if (kv.second % 2 == 1)
        odd++;
    if (odd != 0 && odd != 2) {
      log.push_back("JOIN — skipped a group (branching junction).");
      continue;
    }

    std::vector<int> clusters;
    clusters.reserve(rep.size());
    for (const auto& kv : rep)
      clusters.push_back(kv.first);
    std::sort(clusters.begin(), clusters.end());
    std::unordered_map<int, int> dense;
    for (size_t i = 0; i < clusters.size(); ++i)
      dense[clusters[static_cast<size_t>(i)]] = static_cast<int>(i);
    const int K = static_cast<int>(clusters.size());
    std::vector<std::vector<std::pair<int, int>>> adj(static_cast<size_t>(K));
    std::vector<char> eu(static_cast<size_t>(n), 0);
    for (int ej : comp) {
      const int u = dense[clusterOf(2 * ej)];
      const int v = dense[clusterOf(2 * ej + 1)];
      adj[static_cast<size_t>(u)].push_back({v, ej});
      adj[static_cast<size_t>(v)].push_back({u, ej});
    }

    int start = 0;
    if (odd == 2) {
      start = -1;
      for (const auto& kv : deg) {
        if (kv.second % 2 == 1) {
          start = dense[kv.first];
          break;
        }
      }
      if (start < 0)
        start = 0;
    } else if (!comp.empty())
      start = dense[clusterOf(2 * comp[0])];

    std::vector<std::vector<std::pair<int, int>>> adjW = adj;
    std::vector<int> stkE = {start};
    std::vector<int> stkVia = {-1};  // edge used to arrive at the matching stkE entry
    std::vector<int> pathVerts;
    std::vector<int> pathEdges;  // REQ-316: parallel to pathVerts; pathEdges[i>=1] joins i-1 and i
    while (!stkE.empty()) {
      const int v = stkE.back();
      while (!adjW[static_cast<size_t>(v)].empty() &&
             eu[static_cast<size_t>(adjW[static_cast<size_t>(v)].back().second)])
        adjW[static_cast<size_t>(v)].pop_back();
      if (adjW[static_cast<size_t>(v)].empty()) {
        pathVerts.push_back(v);
        pathEdges.push_back(stkVia.back());
        stkE.pop_back();
        stkVia.pop_back();
      } else {
        const auto pr = adjW[static_cast<size_t>(v)].back();
        adjW[static_cast<size_t>(v)].pop_back();
        const int to = pr.first;
        const int eix = pr.second;
        if (eu[static_cast<size_t>(eix)])
          continue;
        eu[static_cast<size_t>(eix)] = 1;
        stkE.push_back(to);
        stkVia.push_back(eix);
      }
    }
    std::reverse(pathVerts.begin(), pathVerts.end());
    std::reverse(pathEdges.begin(), pathEdges.end());
    if (pathVerts.size() < 2)
      continue;

    std::vector<double> pv;
    std::vector<double> pvBulge;  // REQ-316 / ADR-047: bulge of the segment leaving each vertex
    std::vector<double> pvNormal;  // REQ-325 / ADR-053: plane of that same leaving segment, 3 per vertex
    for (size_t i = 0; i < pathVerts.size(); ++i) {
      const int cid = clusters[static_cast<size_t>(pathVerts[i])];
      const auto& pt = rep[cid];
      pv.push_back(pt.x);
      pv.push_back(pt.y);
      pv.push_back(pt.z);
      // The bulge for the segment LEAVING vertex i is the edge that joins i to i+1 (pathEdges[i+1]),
      // negated when that edge is traversed against its stored x0->x1 direction. A curve's PLANE is
      // not sign-sensitive the way its bulge is — traversing an arc backwards reverses which way it
      // bows (the bulge sign) but not which plane it lies in — so the normal carries straight across.
      double leave = 0.0;
      double leaveNx = 0.0, leaveNy = 0.0, leaveNz = 1.0;
      if (i + 1 < pathVerts.size()) {
        const int e = pathEdges[i + 1];
        if (e >= 0) {
          const Edge& E = edges[static_cast<size_t>(e)];
          const bool forward = clusterOf(2 * e) == cid;  // stored x0 sits at this vertex
          leave = forward ? E.bulge : -E.bulge;
          leaveNx = E.nx; leaveNy = E.ny; leaveNz = E.nz;
        }
      }
      pvBulge.push_back(leave);
      pvNormal.push_back(leaveNx);
      pvNormal.push_back(leaveNy);
      pvNormal.push_back(leaveNz);
    }

    bool closed = pathVerts.front() == pathVerts.back();
    if (closed && pv.size() >= 9) {
      // Drop the repeated closing vertex; its leaving-bulge (the closing segment) moves onto the
      // last kept vertex, which is where userPolylineClosed expects the closing arc.
      const double closeBulge = pvBulge[pvBulge.size() - 2];  // edge from vert n-2 -> repeated last
      const size_t closeN = pvNormal.size() - 6;  // the same edge's normal, 3 floats back from last
      const double closeNx = pvNormal[closeN], closeNy = pvNormal[closeN + 1], closeNz = pvNormal[closeN + 2];
      pv.resize(pv.size() - 3);
      pvBulge.resize(pvBulge.size() - 1);
      pvNormal.resize(pvNormal.size() - 3);
      if (!pvBulge.empty())
        pvBulge.back() = closeBulge;
      if (pvNormal.size() >= 3) {
        pvNormal[pvNormal.size() - 3] = closeNx;
        pvNormal[pvNormal.size() - 2] = closeNy;
        pvNormal[pvNormal.size() - 1] = closeNz;
      }
    }

    if (pv.size() < 6)
      continue;

    if (st.drawing.userPolylineOffsets.empty())
      st.drawing.userPolylineOffsets.push_back(0);
    const int baseVert = st.drawing.userPolylineOffsets.back();
    const int nv = static_cast<int>(pv.size() / 3);
    st.drawing.userPolylineVerts.insert(st.drawing.userPolylineVerts.end(), pv.begin(), pv.end());
    st.drawing.userPolylineOffsets.push_back(baseVert + nv);
    st.drawing.userPolylineClosed.push_back(static_cast<uint8_t>(closed ? 1 : 0));
    st.drawing.userPolylineAttrs.push_back(MakeNewEntityAttrs(st));
    // REQ-316 / ADR-047: carry the joined bulges through. Only materialise the array when a
    // segment is actually curved, so a straight-only JOIN keeps its export byte-stable.
    {
      bool anyArc = false;
      for (double b : pvBulge)
        if (b != 0.0) { anyArc = true; break; }
      if (anyArc || !st.drawing.userPolylineVertsBulge.empty()) {
        SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
        const size_t tail = st.drawing.userPolylineVertsBulge.size() >= static_cast<size_t>(nv)
                                ? st.drawing.userPolylineVertsBulge.size() - static_cast<size_t>(nv)
                                : 0;
        for (size_t k = 0; k < static_cast<size_t>(nv) && k < pvBulge.size(); ++k)
          st.drawing.userPolylineVertsBulge[tail + k] = pvBulge[k];
      }
      // REQ-325 / ADR-053: same rule, one level up — materialise the normal array only when a
      // joined segment is actually TILTED, so a flat-only JOIN (the overwhelming common case)
      // leaves it untouched.
      bool anyTilted = false;
      for (size_t k = 0; k + 2 < pvNormal.size(); k += 3)
        if (!IsFlatNormal(pvNormal[k], pvNormal[k + 1], pvNormal[k + 2])) { anyTilted = true; break; }
      if (anyTilted || !st.drawing.userPolylineVertsNormal.empty()) {
        SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
        const size_t tail3 = st.drawing.userPolylineVertsNormal.size() >= static_cast<size_t>(nv) * 3
                                 ? st.drawing.userPolylineVertsNormal.size() - static_cast<size_t>(nv) * 3
                                 : 0;
        for (size_t k = 0; k < static_cast<size_t>(nv) * 3 && k < pvNormal.size(); ++k)
          st.drawing.userPolylineVertsNormal[tail3 + k] = pvNormal[k];
      }
    }
    polysOut++;

    for (int ej : comp) {
      const Edge& E = edges[static_cast<size_t>(ej)];
      if (E.lineIx >= 0)
        lineDel.insert(E.lineIx);
      if (E.arcIx >= 0)
        arcDel.insert(E.arcIx);
      if (E.polyIx >= 0)
        polyDel.insert(E.polyIx);
    }
  }

  std::vector<int> pDel(polyDel.begin(), polyDel.end());
  std::sort(pDel.begin(), pDel.end(), std::greater<int>());
  for (int ix : pDel)
    ErasePolylineByIndex(st, ix);

  std::vector<int> lDel(lineDel.begin(), lineDel.end());
  std::sort(lDel.begin(), lDel.end(), std::greater<int>());
  for (int idx : lDel) {
    const size_t k = static_cast<size_t>(idx);
    if (k >= st.drawing.lineCount())
      continue;
    st.drawing.eraseLine(k);
    if (static_cast<size_t>(idx) < st.drawing.userLineAttrs.size())
      st.drawing.userLineAttrs.erase(st.drawing.userLineAttrs.begin() + static_cast<std::ptrdiff_t>(idx));
  }

  // REQ-316 / ADR-047: arcs consumed by the join. Descending index, mirror the attr array — the
  // same shape as the line-delete block above.
  std::vector<int> aDel(arcDel.begin(), arcDel.end());
  std::sort(aDel.begin(), aDel.end(), std::greater<int>());
  for (int idx : aDel) {
    if (static_cast<size_t>(idx) >= st.drawing.userArcs.size())
      continue;
    st.drawing.userArcs.erase(st.drawing.userArcs.begin() + static_cast<std::ptrdiff_t>(idx));
    if (static_cast<size_t>(idx) < st.drawing.userArcAttrs.size())
      st.drawing.userArcAttrs.erase(st.drawing.userArcAttrs.begin() + static_cast<std::ptrdiff_t>(idx));
  }

  st.selection.clear();
  if (polysOut > 0) {
    BumpCadGpuCache(st);
    log.push_back("JOIN — created " + std::to_string(polysOut) + " polyline(s).");
    if (lonelyEdges > 0)
      log.push_back("JOIN — " + std::to_string(lonelyEdges) + " object" + (lonelyEdges == 1 ? "" : "s") +
                    " left unchanged: endpoints do not meet any other selected object.");
  } else if (lonelyEdges > 0) {
    log.push_back("JOIN — nothing merged: the selected objects' endpoints do not connect.");
  } else
    log.push_back("JOIN — nothing merged.");
}

// =============================================================================
// OVERKILL — batch cleanup of model geometry or the active paper layout.
//   • Lines: delete zero-length, exact duplicates, merge collinear overlapping
//            / contiguous segments into the shortest covering segment.
//   • Circles: delete exact duplicates (same center + radius).
//   • Arcs: delete arcs that lie on an existing full circle; delete arcs
//           with the same ends and middle as another.
//   • Polylines: remove zero-length (coincident) vertex steps.
// Tolerance is a fixed 1e-4.
// =============================================================================
void ExecuteOverkill(AppCommandState& st, std::vector<std::string>& log) {
  if (PaperLayout* layout = ActivePaperGeometryTarget(st)) {
    PushUndoSnapshot(st, "Overkill paper layout");
    AppCommandState cleanup;
    cleanup.activeSpaceIndex = kModelSpaceIndex;
    cleanup.drawing.userLinesFlat.reserve(layout->paperLines.size());
    for (double value : layout->paperLines)
      cleanup.drawing.userLinesFlat.push_back(value);
    cleanup.drawing.userLineAttrs = layout->paperLineAttrs;
    cleanup.drawing.userArcs = layout->paperArcs;
    cleanup.drawing.userArcAttrs = layout->paperArcAttrs;
    cleanup.drawing.userPolylineOffsets = layout->paperPolyOffsets;
    cleanup.drawing.userPolylineVerts.reserve(layout->paperPolyVerts.size());
    for (double value : layout->paperPolyVerts)
      cleanup.drawing.userPolylineVerts.push_back(value);
    cleanup.drawing.userPolylineClosed = layout->paperPolyClosed;
    cleanup.drawing.userPolylineVertsBulge = layout->paperPolyVertsBulge;
    cleanup.drawing.userPolylineAttrs = layout->paperPolyAttrs;
    for (size_t i = 0; i + 2 < layout->paperCircles.size(); i += 3) {
      cleanup.drawing.pushCircle(CadCircleRecord{layout->paperCircles[i], layout->paperCircles[i + 1], 0.0,
                                         layout->paperCircles[i + 2]});
      PushCircleNormal(cleanup.drawing.userCircleNormals);
    }
    cleanup.drawing.userCircleAttrs = layout->paperCircleAttrs;
    ExecuteOverkill(cleanup, log);
    layout->paperLines.clear();
    layout->paperLines.reserve(cleanup.drawing.userLinesFlat.size());
    for (double value : cleanup.drawing.userLinesFlat)
      layout->paperLines.push_back(value);
    layout->paperLineAttrs = std::move(cleanup.drawing.userLineAttrs);
    layout->paperArcs = std::move(cleanup.drawing.userArcs);
    layout->paperArcAttrs = std::move(cleanup.drawing.userArcAttrs);
    layout->paperPolyOffsets = std::move(cleanup.drawing.userPolylineOffsets);
    layout->paperPolyVerts.clear();
    layout->paperPolyVerts.reserve(cleanup.drawing.userPolylineVerts.size());
    for (double value : cleanup.drawing.userPolylineVerts)
      layout->paperPolyVerts.push_back(value);
    layout->paperPolyClosed = std::move(cleanup.drawing.userPolylineClosed);
    layout->paperPolyVertsBulge = std::move(cleanup.drawing.userPolylineVertsBulge);
    layout->paperPolyAttrs = std::move(cleanup.drawing.userPolylineAttrs);
    layout->paperCircles.clear();
    layout->paperCircleAttrs = std::move(cleanup.drawing.userCircleAttrs);
    for (size_t i = 0; i < cleanup.drawing.circleCount(); ++i) {
      const CadCircleRecord c = cleanup.drawing.circle(i);
      layout->paperCircles.insert(layout->paperCircles.end(),
                                  {c.cx, c.cy, c.r});
    }
    st.selectedPaperEntities.clear();
    BumpCadGpuCache(st);
    return;
  }
  // OVERKILL is a MODEL-space tool and has no paper branch (issue 02). Run from a layout it used to
  // ignore the sheet entirely - the only geometry the user can see, and the reason they ran it -
  // while rewriting every model line, and then report "nothing to clean up", which was accurate
  // about neither. The drawing commands have routed by space since issue #84; the editing commands
  // were never given the same treatment. Refusing is the honest half of that fix: acting on a space
  // the user is not looking at is worse than not acting.
  if (st.activeSpaceIndex != kModelSpaceIndex && !InFloatingModelSpace(st)) {
    log.push_back("OVERKILL — not available in paper space; switch to model space or a floating viewport.");
    return;
  }
  PushUndoSnapshot(st, "Overkill");
  // Two objects closer than this are the same object. It must not grow with the drawing: at a ten-thousandth of the
  // span, a two-mile site lost every line under a foot and had its slight bends straightened.
  constexpr double tol = 1e-4;
  const double tolSq = tol * tol;
  int nRemoved = 0;

  // =========================================================================
  // 1. LINE SEGMENTS — in space, so elevation counts (issue 01): a fence line and the contour beneath it are two
  //    objects. A line that is kept is not touched: same place in the list, same direction, same ends.
  // =========================================================================
  {
    using namespace ray3d;
    struct LSeg { Vec3 a, b; EntityAttributes attr; bool dead = false; };
    std::vector<LSeg> segs;
    segs.reserve(st.drawing.lineCount());
    for (size_t i = 0; i < st.drawing.lineCount(); ++i) {
      const CadLineRecord ln = st.drawing.line(i);
      LSeg s{{ln.x0, ln.y0, ln.z0}, {ln.x1, ln.y1, ln.z1},
             i < st.drawing.userLineAttrs.size() ? st.drawing.userLineAttrs[i] : MakeNewEntityAttrs(st)};
      s.dead = Length(Sub(s.b, s.a)) < tol;
      nRemoved += s.dead ? 1 : 0;
      segs.push_back(std::move(s));
    }

    // Longest first: every shorter line that lies on it and touches it, or touches one already taken in, joins it.
    // Each is measured against the long line itself, so a chain of slight bends is never straightened.
    // Lines as long as the longest left, within the tolerance, go in the order they were drawn.
    std::vector<size_t> order(segs.size());
    std::iota(order.begin(), order.end(), size_t{0});
    const auto length = [&](size_t i) { return Length(Sub(segs[i].b, segs[i].a)); };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return length(a) > length(b); });
    for (auto tied = order.begin(); tied != order.end();) {
      const auto shorter = std::find_if(tied, order.end(), [&](size_t i) { return length(i) < length(*tied) - tol; });
      std::sort(tied, shorter);
      tied = shorter;
    }
    std::vector<Vec3> low(segs.size()), high(segs.size());  // the box of each line
    for (size_t i = 0; i < segs.size(); ++i) {
      const Vec3 &a = segs[i].a, &b = segs[i].b;
      low[i] = {std::min(a.x, b.x) - tol, std::min(a.y, b.y) - tol, std::min(a.z, b.z) - tol};
      high[i] = {std::max(a.x, b.x) + tol, std::max(a.y, b.y) + tol, std::max(a.z, b.z) + tol};
    }
    for (size_t oi = 0; oi < order.size(); ++oi) {
      LSeg& longest = segs[order[oi]];
      if (longest.dead)
        continue;
      const Vec3 from = longest.a, dir = Scale(Sub(longest.b, longest.a), 1.0 / Length(Sub(longest.b, longest.a)));
      struct Lies { double t0, t1; size_t index; };
      std::vector<Lies> on;
      double t0 = 0.0, t1 = Length(Sub(longest.b, longest.a));
      const auto along = [&](const Vec3& p) { return Dot(Sub(p, from), dir); };
      const auto off = [&](const Vec3& p) { return Length(Sub(Sub(p, from), Scale(dir, along(p)))); };
      const auto reaches = [&](size_t k) {  // could it touch the endless line at all?
        double lo = -std::numeric_limits<double>::max(), hi = -lo;
        const double f[3] = {from.x, from.y, from.z}, d[3] = {dir.x, dir.y, dir.z};
        const double l[3] = {low[k].x, low[k].y, low[k].z}, h[3] = {high[k].x, high[k].y, high[k].z};
        for (int c = 0; c < 3; ++c) {
          if (std::fabs(d[c]) < 1e-15) {
            if (f[c] < l[c] || f[c] > h[c]) return false;
            continue;
          }
          const double u = (l[c] - f[c]) / d[c], v = (h[c] - f[c]) / d[c];
          lo = std::max(lo, std::min(u, v));
          hi = std::min(hi, std::max(u, v));
        }
        return lo <= hi;
      };
      for (size_t oj = oi + 1; oj < order.size(); ++oj) {
        const LSeg& s = segs[order[oj]];
        if (s.dead || !reaches(order[oj]) || off(s.a) > tol || off(s.b) > tol)
          continue;
        on.push_back({std::min(along(s.a), along(s.b)), std::max(along(s.a), along(s.b)), order[oj]});
      }
      std::sort(on.begin(), on.end(), [](const Lies& a, const Lies& b) { return a.t0 < b.t0; });
      // The ends of the result are ends that were drawn, not points worked out along the line.
      const auto take = [&](const Lies& l) {
        LSeg& s = segs[l.index];
        const bool forward = along(s.a) <= along(s.b);
        if (l.t0 < t0 - tol) { t0 = l.t0; longest.a = forward ? s.a : s.b; }
        if (l.t1 > t1 + tol) { t1 = l.t1; longest.b = forward ? s.b : s.a; }
        s.dead = true;
        ++nRemoved;
      };
      for (bool more = true; more;) {
        more = false;
        for (const Lies& l : on)
          if (!segs[l.index].dead && l.t0 <= t1 + tol && l.t1 >= t0 - tol) {
            take(l);
            more = true;
          }
      }
    }

    st.drawing.userLinesFlat.clear();
    st.drawing.userLineAttrs.clear();
    for (const LSeg& s : segs)
      if (!s.dead) {
        st.drawing.pushLine(CadLineRecord{s.a.x, s.a.y, s.a.z, s.b.x, s.b.y, s.b.z});
        st.drawing.userLineAttrs.push_back(s.attr);
      }
  }

  // =========================================================================
  // 2. CIRCLES — remove exact duplicates (same center + radius)
  // =========================================================================
  {
    const size_t nC = st.drawing.circleCount();
    struct Circ { double cx, cy, z, r; double nx, ny, nz; EntityAttributes attr; };
    std::vector<Circ> cs;
    cs.reserve(nC);
    for (size_t i = 0; i < nC; ++i) {
      double cnx = 0.0, cny = 0.0, cnz = 1.0;
      CircleNormalAt(st.drawing.userCircleNormals, i, &cnx, &cny, &cnz);
      const CadCircleRecord c = st.drawing.circle(i);
      cs.push_back({ c.cx, c.cy, c.cz, c.r, cnx, cny, cnz,
                     i < st.drawing.userCircleAttrs.size() ? st.drawing.userCircleAttrs[i] : MakeNewEntityAttrs(st) });
    }
    // Sort by radius then center; allows early break on radius mismatch
    std::sort(cs.begin(), cs.end(), [](const Circ& a, const Circ& b) {
      if (a.r != b.r) return a.r < b.r;
      if (a.cx != b.cx) return a.cx < b.cx;
      return a.cy < b.cy;
    });
    std::vector<bool> dead(cs.size(), false);
    for (size_t i = 0; i + 1 < cs.size(); ++i) {
      if (dead[i]) continue;
      for (size_t j = i + 1; j < cs.size(); ++j) {
        if (cs[j].r - cs[i].r > tol) break; // sorted by r; no more matching radii
        if (dead[j]) continue;
        // Z participates: two circles sharing a centre in plan but sitting at different
        // elevations are distinct objects in 3D, not duplicates (REQ-057).
        const double dx = cs[j].cx - cs[i].cx, dy = cs[j].cy - cs[i].cy, dz = cs[j].z - cs[i].z;
        const double dr = cs[j].r  - cs[i].r;
        // Two circles sharing a centre and a radius but lying in different planes are distinct
        // objects, not duplicates (REQ-312) - the same reasoning Z already gets just above.
        if (cs[j].nx != cs[i].nx || cs[j].ny != cs[i].ny || cs[j].nz != cs[i].nz) continue;
        if (dx * dx + dy * dy + dz * dz < tolSq && dr * dr < tolSq) { dead[j] = true; ++nRemoved; }
      }
    }
    st.drawing.userCirclesCxCyZR.clear();
    st.drawing.userCircleAttrs.clear();
    st.drawing.userCircleNormals.clear();
    for (size_t i = 0; i < cs.size(); ++i) {
      if (!dead[i]) {
        st.drawing.pushCircle(CadCircleRecord{cs[i].cx, cs[i].cy, cs[i].z, cs[i].r});
        st.drawing.userCircleAttrs.push_back(cs[i].attr);
        PushCircleNormal(st.drawing.userCircleNormals, cs[i].nx, cs[i].ny, cs[i].nz);
      }
    }
  }

  // =========================================================================
  // 3. ARCS
  //   3a. Delete arcs whose (center, radius) matches an existing full circle.
  //   3b. Delete exact duplicate arcs.
  // =========================================================================
  {
    const size_t nA = st.drawing.userArcs.size();
    const size_t nC = st.drawing.circleCount();
    std::vector<bool> dead(nA, false);

    // Three points say whether two arcs are one, in space and whichever way they were drawn: an angle does not, since
    // on a 5000 ft curve a ten-thousandth of a radian is half a foot.
    using Three = std::array<ray3d::Vec3, 3>;
    const auto apart = [](const ray3d::Vec3& p, const ray3d::Vec3& q) { return ray3d::Length(ray3d::Sub(p, q)); };
    std::vector<Three> at;
    for (const CadArc& a : st.drawing.userArcs) {
      const ucs::Ucs plane = CurvePlane(a);
      at.push_back({CurvePointAt(plane, a.r, a.startRad), CurvePointAt(plane, a.r, a.startRad + 0.5 * a.sweepRad),
                    CurvePointAt(plane, a.r, a.startRad + a.sweepRad)});
    }

    // 3a — arcs over full circles
    for (size_t i = 0; i < nA; ++i) {
      const CadArc& a = st.drawing.userArcs[i];
      for (size_t c = 0; c < nC && !dead[i]; ++c) {
        const CadCircleRecord cc = st.drawing.circle(c);
        double nx = 0.0, ny = 0.0, nz = 1.0;
        CircleNormalAt(st.drawing.userCircleNormals, c, &nx, &ny, &nz);
        const bool samePlane = std::fabs(a.nx * nx + a.ny * ny + a.nz * nz) > 1.0 - 1e-12;
        if (samePlane && apart({a.cx, a.cy, a.z}, {cc.cx, cc.cy, cc.cz}) < tol && std::fabs(a.r - cc.r) < tol) {
          dead[i] = true;
          ++nRemoved;
        }
      }
    }

    // 3b — the same arc twice
    for (size_t i = 0; i < nA; ++i) {
      if (dead[i]) continue;
      for (size_t j = i + 1; j < nA; ++j) {
        if (dead[j] || apart(at[i][1], at[j][1]) >= tol) continue;
        const bool forward = apart(at[i][0], at[j][0]) < tol && apart(at[i][2], at[j][2]) < tol;
        const bool backward = apart(at[i][0], at[j][2]) < tol && apart(at[i][2], at[j][0]) < tol;
        if (forward || backward) { dead[j] = true; ++nRemoved; }
      }
    }

    std::vector<CadArc>           newArcs;
    std::vector<EntityAttributes> newArcAttrs;
    newArcs.reserve(nA);
    newArcAttrs.reserve(nA);
    for (size_t i = 0; i < nA; ++i) {
      if (!dead[i]) {
        newArcs.push_back(st.drawing.userArcs[i]);
        newArcAttrs.push_back(i < st.drawing.userArcAttrs.size() ? st.drawing.userArcAttrs[i] : MakeNewEntityAttrs(st));
      }
    }
    st.drawing.userArcs     = std::move(newArcs);
    st.drawing.userArcAttrs = std::move(newArcAttrs);
  }

  // =========================================================================
  // 4. POLYLINES — remove zero-length (coincident) vertex steps
  // =========================================================================
  {
    const int nP = static_cast<int>(st.drawing.userPolylineOffsets.size()) > 0
                     ? static_cast<int>(st.drawing.userPolylineOffsets.size()) - 1
                     : 0;
    // Collect polylines to erase (those that become degenerate after cleanup).
    // Iterate high→low so earlier polyline offsets stay valid while we mutate.
    std::vector<int> polyToErase;

    for (int pi = nP - 1; pi >= 0; --pi) {
      const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
      const int v1 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi) + 1];
      if (v1 - v0 < 2) { polyToErase.push_back(pi); continue; }

      const bool closed = static_cast<size_t>(pi) < st.drawing.userPolylineClosed.size() &&
                          st.drawing.userPolylineClosed[static_cast<size_t>(pi)];

      // Collect this polyline's vertices, elevation included (issue 01) - the rebuild below used to
      // write every Z back as 0, flattening any polyline OVERKILL touched.
      const PolyVerts verts = PolylineVertsOf(st, pi);

      // Drop every segment that goes nowhere. A vertical step (same plan, new elevation) and a full arc back to the
      // same spot do go somewhere.
      const auto goesNowhere = [tol](const PolyVerts& p, size_t k) {
        return std::hypot(PolySegmentLength(p, k), p[(k + 1) % p.size()].z - p[k].z) < tol;
      };
      PolyVerts clean;
      clean.reserve(verts.size());
      for (size_t k = 0; k < verts.size(); ++k) {
        PolyVert v = verts[k];
        // The first corner of a run stays put and takes over the segment that leaves the run.
        while (k + 1 < verts.size() && goesNowhere(verts, k)) {
          const PolyVert& next = verts[++k];
          v.bulge = next.bulge, v.nx = next.nx, v.ny = next.ny, v.nz = next.nz;
          ++nRemoved;
        }
        clean.push_back(v);
      }
      while (closed && clean.size() >= 2 && goesNowhere(clean, clean.size() - 1)) {
        clean.pop_back();
        ++nRemoved;
      }

      if (clean.size() < 2)   { polyToErase.push_back(pi); continue; }
      if (clean.size() == verts.size()) continue; // unchanged

      ReplacePolylineVerts(st, pi, clean);
    }

    // polyToErase is in descending order (loop ran high→low, push_back is stable)
    for (int pi : polyToErase)
      ErasePolylineByIndex(st, pi);
  }

  // ── report ────────────────────────────────────────────────────────────────
  st.selection.clear();
  if (nRemoved > 0) {
    BumpCadGpuCache(st);
    char buf[128];
    std::snprintf(buf, sizeof(buf), "OVERKILL — cleaned up %d object(s).", nRemoved);
    log.push_back(buf);
  } else {
    log.push_back("OVERKILL — nothing to clean up.");
  }
  // Say what was NOT considered (issue 08, REQ-201). OVERKILL never reported skipping anything of
  // any kind, so on a drawing with surfaces "nothing to clean up" could be read as "your surfaces
  // are clean" when they were never examined. Surfaces are derived from their definitions and are
  // not duplicate linework, so excluding them is correct - being silent about it was not.
  if (!st.drawing.cadSurfaces.empty())
    log.push_back("OVERKILL — " + std::to_string(st.drawing.cadSurfaces.size()) + " surface" +
                  (st.drawing.cadSurfaces.size() == 1 ? " was" : "s were") +
                  " not examined: a surface is derived from its definition, not duplicate linework.");
}

void StartJoinCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  ResetAllCadDraftTools(st);
  st.selectedSurveyPointIndices.clear();
  if (ActivePaperGeometryTarget(st)) {
    if (!st.selectedPaperEntities.empty()) {
      ExecuteJoinSelection(st, log);
      return;
    }
    stepengine::BeginSession(st, std::make_unique<stepengine::JoinSession>(), false);
    log.push_back("JOIN — click paper objects or drag a selection window (Enter when done) to join "
                  "connected lines/polylines. ESC cancels.");
    return;
  }
  if (!st.selection.empty()) {
    ExecuteJoinSelection(st, log);
    return;
  }
  stepengine::BeginSession(st, std::make_unique<stepengine::JoinSession>(), false);
  log.push_back("JOIN — click objects or drag a selection window (Enter when done) to join lines/"
                "polylines that meet at endpoints. ESC cancels.");
}
