// REQ-057 / D-2026-10-01-a, issue #603: attaches GOSURVEY-appid XDATA string entries to an
// entity — one group-0 EED per string, chained under the one APPID handle registered in the
// first entry (mirrors encode.c's own internal `add_DUMMY_eed`, the only precedent in this
// vendored library for hand-building an EED record; see that function for the byte layout this
// follows byte-for-byte, generalized from one string to N). Invisible in AutoCAD/Civil 3D, which
// is the point — it survives for a future GoSurvey-aware reader without cluttering the drawing;
// GoSurvey's own reopen never reads it, since ImportDwgFile prefers the lossless ADR-044 trailer.
// Returns false (leaving the entity's EED untouched) if the APPID could not be registered.
bool AppendGosurveyStringEed(Dwg_Data* dwg, Dwg_Object_Entity* ent, const std::vector<std::string>& strs) {
  if (ent == nullptr || strs.empty())
    return false;
  BITCODE_H appid = dwg_find_tablehandle(dwg, "GOSURVEY", "APPID");
  if (appid == nullptr) {
    if (dwg_add_APPID(dwg, "GOSURVEY") == nullptr)
      return false;
    appid = dwg_find_tablehandle(dwg, "GOSURVEY", "APPID");
    if (appid == nullptr)
      return false;
  }
  const BITCODE_BL n = static_cast<BITCODE_BL>(strs.size());
  Dwg_Eed* eed = static_cast<Dwg_Eed*>(calloc(n, sizeof(Dwg_Eed)));
  if (eed == nullptr)
    return false;
  ent->eed = eed;
  ent->num_eed = n;
  for (BITCODE_BL i = 0; i < n; ++i) {
    size_t len = strs[static_cast<size_t>(i)].size();
    if (len > 255)
      len = 255;  // RC length field (non-TU eed_0)
    const BITCODE_BS size = static_cast<BITCODE_BS>(1 + 3 + (len & 0xFF) + 1);
    Dwg_Eed_Data* data = static_cast<Dwg_Eed_Data*>(calloc(static_cast<size_t>(size) + 3, 1));
    if (data == nullptr)
      return i > 0;  // earlier entries are still valid; this one and later are simply absent
    data->code = 0;
    data->u.eed_0.is_tu = 0;
    data->u.eed_0.length = static_cast<unsigned short>(len & 0xFF);
    data->u.eed_0.codepage = 30;
    std::memcpy(data->u.eed_0.string, strs[static_cast<size_t>(i)].data(), len);
    eed[i].data = data;
    if (i == 0) {
      eed[i].size = size;
      dwg_add_handle(&eed[i].handle, 5, appid->absolute_ref, nullptr);
    } else {
      eed[i].size = 0;
      eed[0].size = static_cast<BITCODE_BS>(eed[0].size + size);
    }
  }
  return true;
}

// --- REQ-496.2 alignment interchange entities ---

/// "<x> <y> <station>" of an alignment's start (world coordinates), at full double precision.
std::string AlignmentStartTag(double x, double y, double station) {
  assert(std::isfinite(x) && std::isfinite(y));
  assert(std::isfinite(station));
  std::array<char, 96> buf{};
  const int n = std::snprintf(buf.data(), buf.size(), "%.17g %.17g %.17g", x, y, station);
  return n > 0 && static_cast<size_t>(n) < buf.size() ? std::string(buf.data(), static_cast<size_t>(n)) : std::string();
}

/// Reads AlignmentStartTag's text; false when it is not three finite numbers.
[[nodiscard]] bool ParseAlignmentStartTag(const std::string& text, double* x, double* y, double* station) {
  assert(x != nullptr && y != nullptr && station != nullptr);
  assert(text.size() < 4096);
  if (x == nullptr || y == nullptr || station == nullptr) return false;
  return std::sscanf(text.c_str(), "%lf %lf %lf", x, y, station) == 3 && std::isfinite(*x) && std::isfinite(*y) &&
         std::isfinite(*station);
}

/// A spiral as polyline vertices (world coordinates) whose chords stay within kSpiralChordHeight of the true
/// clothoid: spacing √(8·h/κmax), the sagitta bound at the spiral's sharpest curvature (GoSurvey rule, REQ-496.2).
std::vector<dwg_point_2d> SpiralPolylinePoints(const alignment::Alignment& al, int entity, double ox, double oy) {
  assert(entity >= 0 && static_cast<size_t>(entity) < al.Entities().size());
  constexpr double kSpiralChordHeight = 0.001;
  constexpr int kMaxSpiralVertices = 20000;
  const alignment::Entity& e = al.Entities()[static_cast<size_t>(entity)];
  assert(e.length > 0.0);
  const double kappa = std::max(e.radius > 0.0 ? 1.0 / e.radius : 0.0, e.startRadius > 0.0 ? 1.0 / e.startRadius : 0.0);
  const double step = kappa > 0.0 ? std::sqrt(8.0 * kSpiralChordHeight / kappa) : e.length;
  const int segs = std::clamp(static_cast<int>(std::ceil(e.length / step)), 1, kMaxSpiralVertices - 1);
  const double sta0 = al.EntityStartStation(entity);
  std::vector<dwg_point_2d> pts(static_cast<size_t>(segs) + 1);
  for (int k = 0; k <= segs; ++k) {
    const alignment::Point2 p = al.GetPointAtStation(sta0 + e.length * static_cast<double>(k) / static_cast<double>(segs));
    pts[static_cast<size_t>(k)].x = p.x + ox;
    pts[static_cast<size_t>(k)].y = p.y + oy;
  }
  return pts;
}

/// The GOSURVEY strings on an entity's XDATA ("ALIGNMENT", name[, "START", tag]); empty when it has none.
std::vector<std::string> GosurveyEedStrings(Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  assert(dwg != nullptr);
  assert(ent == nullptr || ent->num_eed < 100000);
  std::vector<std::string> out;
  if (dwg == nullptr || ent == nullptr || ent->eed == nullptr || ent->num_eed == 0) return out;
  const BITCODE_H appid = dwg_find_tablehandle(dwg, "GOSURVEY", "APPID");
  if (appid == nullptr || !EntityEedHasAppidHandle(ent, appid->absolute_ref)) return out;
  for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
    std::string s;
    if (GosurveyEedCode0String(ent->eed[i].data, &s)) out.push_back(std::move(s));
  }
  return out;
}

/// The entities of one alignment found in a DWG without GoSurvey's trailer (REQ-496.2).
struct TaggedAlignment {
  std::string name;
  std::string layer;
  bool hasStart = false;
  alignment::Point2 start;  ///< Drawing-local.
  double startingStation = 0.0;
  std::vector<alignment::SourceSegment> segments;
  std::vector<Dwg_Object*> objects;  ///< Imported as plain linework when the alignment cannot be rebuilt.
  int polylines = 0;
};

/// Adds one LINE / ARC / LWPOLYLINE's plan geometry (drawing-local) to `g`; false for anything else.
[[nodiscard]] bool AppendTaggedSegments(const AppCommandState& st, const Dwg_Object& obj, TaggedAlignment* g) {
  assert(g != nullptr && obj.tio.entity != nullptr);
  assert(g->segments.size() < g->segments.max_size());
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  const Dwg_Object_Entity* ent = obj.tio.entity;
  const int index = static_cast<int>(g->segments.size()) + 1;
  if (obj.fixedtype == DWG_TYPE_LINE && ent->tio.LINE != nullptr) {
    alignment::SourceSegment s;
    s.a = {ent->tio.LINE->start.x - ox, ent->tio.LINE->start.y - oy};
    s.b = {ent->tio.LINE->end.x - ox, ent->tio.LINE->end.y - oy};
    s.sourceIndex = index;
    g->segments.push_back(s);
    return true;
  }
  if (obj.fixedtype == DWG_TYPE_ARC && ent->tio.ARC != nullptr) {
    const Dwg_Entity_ARC* a = ent->tio.ARC;
    if (!DwgExtrusionIsFlat(a->extrusion.x, a->extrusion.y, a->extrusion.z) || a->extrusion.z < 0.0) return false;
    alignment::SourceSegment s;
    s.isArc = true;
    s.center = {a->center.x - ox, a->center.y - oy};
    s.radius = a->radius;
    s.startAngle = a->start_angle;
    s.endAngle = a->end_angle;
    s.sourceIndex = index;
    g->segments.push_back(s);
    return true;
  }
  if (obj.fixedtype == DWG_TYPE_LWPOLYLINE && ent->tio.LWPOLYLINE != nullptr) {
    const Dwg_Entity_LWPOLYLINE* p = ent->tio.LWPOLYLINE;
    if (p->num_points < 2 || p->points == nullptr) return false;
    for (BITCODE_BL i = 0; i + 1 < p->num_points; ++i) {
      const double bulge = p->bulges != nullptr && i < p->num_bulges ? p->bulges[i] : 0.0;
      g->segments.push_back(alignment::SegmentFromBulge({p->points[i].x - ox, p->points[i].y - oy},
                                                        {p->points[i + 1].x - ox, p->points[i + 1].y - oy}, bulge, index));
    }
    ++g->polylines;
    return true;
  }
  return false;
}

/// When `obj` is a GoSurvey alignment interchange entity, files it under its alignment and returns true, so the
/// caller does not import it as linework.
[[nodiscard]] bool CollectTaggedAlignmentEntity(const AppCommandState& st, Dwg_Data* dwg, Dwg_Object* obj,
                                                std::vector<TaggedAlignment>* groups) {
  assert(dwg != nullptr && groups != nullptr);
  assert(groups->size() < groups->max_size());
  if (obj == nullptr || obj->supertype != DWG_SUPERTYPE_ENTITY || obj->tio.entity == nullptr) return false;
  const std::vector<std::string> tag = GosurveyEedStrings(dwg, obj->tio.entity);
  if (tag.size() < 2 || tag[0] != "ALIGNMENT" || tag[1].empty()) return false;
  auto it = std::find_if(groups->begin(), groups->end(), [&](const TaggedAlignment& g) { return g.name == tag[1]; });
  if (it == groups->end()) {
    groups->push_back({});
    it = std::prev(groups->end());
    it->name = tag[1];
    it->layer = AttrFromEnt(dwg, obj->tio.entity).layer;
  }
  if (!AppendTaggedSegments(st, *obj, &*it)) return false;
  it->objects.push_back(obj);
  double x = 0.0, y = 0.0, station = 0.0;
  if (!it->hasStart && tag.size() >= 4 && tag[2] == "START" && ParseAlignmentStartTag(tag[3], &x, &y, &station)) {
    it->hasStart = true;
    it->start = {x - st.drawing.worldDocumentOriginX, y - st.drawing.worldDocumentOriginY};
    it->startingStation = station;
  }
  return true;
}

/// Rebuilds each collected alignment with the REQ-485 conversion, starting at its tagged start. A group the
/// conversion refuses is imported as plain linework, with the reason in the log (REQ-201).
void ImportTaggedAlignments(AppCommandState& st, Dwg_Data* dwg, const std::vector<TaggedAlignment>& groups,
                            std::unordered_map<std::string, int>* skipHist, std::vector<std::string>& log,
                            const LegacyLeaderScaleContext& scaleContext) {
  assert(dwg != nullptr);
  assert(st.drawing.alignments.size() < st.drawing.alignments.max_size());
  for (const TaggedAlignment& g : groups) {
    if (g.segments.empty()) continue;
    alignment::FromObjectsOptions opt;
    opt.hasPick = g.hasStart;
    opt.pick = g.start;
    alignment::Alignment rebuilt;
    std::string why;
    const bool unique = UniqueAlignmentName(st, g.name) == g.name;
    if (!unique) why = "an alignment of that name was already read";
    if (!unique || !alignment::BuildFromSegments(g.segments, opt, &rebuilt, &why)) {
      log.push_back("DWG import — alignment \"" + g.name + "\" could not be rebuilt from its entities (" + why +
                    "); they were read as lines and arcs.");
      for (Dwg_Object* obj : g.objects)
        ImportObject(st, dwg, obj, Xf2{}, 0, skipHist, nullptr, nullptr, scaleContext);
      continue;
    }
    rebuilt.name = g.name;
    rebuilt.layer = g.layer.empty() ? std::string("0") : g.layer;
    rebuilt.startingStation = g.startingStation;
    rebuilt.id = st.nextEntityId++;
    log.push_back("DWG import — alignment \"" + g.name + "\" rebuilt from its " + std::to_string(g.objects.size()) +
                  " drawing entities (the file has no GoSurvey data)" +
                  (g.polylines > 0 ? "; its spirals were read as tangents." : "."));
    st.drawing.alignments.push_back(std::move(rebuilt));
  }
}

// --- REQ-496.3 Civil 3D alignments (D-2026-11-04-m, generalized entity-chain solver) ---

namespace civil_align_detail {

constexpr double kAlignPi = alignment::kPi;
constexpr double kAlignTwoPi = alignment::kTwoPi;

double NormAz(double a) {
  a = std::fmod(a, kAlignTwoPi);
  if (a < 0.0) a += kAlignTwoPi;
  return a;
}

double SignedDeflection(double az1, double az2) {
  double d = std::fmod(az2 - az1, kAlignTwoPi);
  if (d > kAlignPi) d -= kAlignTwoPi;
  if (d <= -kAlignPi) d += kAlignTwoPi;
  return d;
}

double PositiveSweep(double fromAz, double toAz, bool right) {
  double d = right ? NormAz(toAz - fromAz) : NormAz(fromAz - toAz);
  if (d < 1e-12) d = kAlignTwoPi;
  return d;
}

alignment::Point2 EntityEndPoint(const alignment::Entity& e) {
  if (e.kind == alignment::EntityKind::Line)
    return {e.start.x + e.length * std::sin(e.startAzimuth), e.start.y + e.length * std::cos(e.startAzimuth)};
  if (e.kind == alignment::EntityKind::Arc) {
    const double s = e.right ? 1.0 : -1.0;
    const double theta = s * (e.length / e.radius);
    const double half = 0.5 * theta;
    const double sinc = std::fabs(half) < 1e-4 ? (1.0 - half * half / 6.0) : (std::sin(half) / half);
    const double chord = e.length * sinc;
    const double mid = e.startAzimuth + half;
    return {e.start.x + chord * std::sin(mid), e.start.y + chord * std::cos(mid)};
  }
  alignment::Alignment tmp;
  if (tmp.AppendRaw(e)) return tmp.EndPoint();
  return e.start;
}

double EntityEndAzimuth(const alignment::Entity& e) {
  if (e.kind == alignment::EntityKind::Line) return e.startAzimuth;
  if (e.kind == alignment::EntityKind::Arc)
    return NormAz(e.startAzimuth + (e.right ? 1.0 : -1.0) * (e.length / e.radius));
  alignment::Alignment tmp;
  if (tmp.AppendRaw(e)) return tmp.EndAzimuth();
  return e.startAzimuth;
}

alignment::Point2 ArcCenter(const alignment::Entity& e) {
  const double s = e.right ? 1.0 : -1.0;
  return {e.start.x + s * e.radius * std::cos(e.startAzimuth), e.start.y - s * e.radius * std::sin(e.startAzimuth)};
}

/// Exact circumcircle arc from p1 through p2 to p3 (shifted relative to p2 for state-plane precision).
[[nodiscard]] bool ArcFromThreePoints(alignment::Point2 p1, alignment::Point2 p2, alignment::Point2 p3,
                                      alignment::Entity* out) {
  const double ux = p1.x - p2.x, uy = p1.y - p2.y;
  const double vx = p3.x - p2.x, vy = p3.y - p2.y;
  const double d = 2.0 * (ux * vy - uy * vx);
  if (!(std::fabs(d) > 1e-12)) return false;
  const double u2 = ux * ux + uy * uy, v2 = vx * vx + vy * vy;
  const double ocx = (u2 * vy - v2 * uy) / d;
  const double ocy = (ux * v2 - vx * u2) / d;
  const double cx = p2.x + ocx, cy = p2.y + ocy;
  const double radius = std::hypot(ocx, ocy);
  if (!(radius > 1e-9) || !std::isfinite(radius)) return false;
  const double cross = (p2.x - p1.x) * (p3.y - p1.y) - (p2.y - p1.y) * (p3.x - p1.x);
  const bool right = cross < 0.0;
  const double rx = p1.x - cx, ry = p1.y - cy;
  const double startAz = right ? NormAz(std::atan2(ry, -rx)) : NormAz(std::atan2(-ry, rx));
  const double a1 = std::atan2(p1.y - cy, p1.x - cx);
  const double a3 = std::atan2(p3.y - cy, p3.x - cx);
  double sweep = right ? std::fmod(a1 - a3 + 4.0 * kAlignPi, kAlignTwoPi)
                       : std::fmod(a3 - a1 + 4.0 * kAlignPi, kAlignTwoPi);
  if (!(sweep > 1e-12 && sweep < kAlignTwoPi - 1e-12)) return false;
  alignment::Entity e;
  e.kind = alignment::EntityKind::Arc;
  e.start = p1;
  e.startAzimuth = startAz;
  e.radius = radius;
  e.length = radius * sweep;
  e.right = right;
  e.constraint = alignment::Entity::Constraint::Fixed;
  *out = e;
  return true;
}

/// Intersects the infinite supporting lines of `l1` (from l1.start) and `l2` (ending at e2 = EntityEndPoint(l2)).
[[nodiscard]] bool IntersectTangentLines(const alignment::Entity& l1, const alignment::Entity& l2,
                                         alignment::Point2* pi, double* tOut, double* uOut, double* deflOut) {
  const double d1x = std::sin(l1.startAzimuth), d1y = std::cos(l1.startAzimuth);
  const double d2x = std::sin(l2.startAzimuth), d2y = std::cos(l2.startAzimuth);
  const double cross = d1x * d2y - d1y * d2x;
  if (std::fabs(cross) <= 1e-12) return false;
  const alignment::Point2 e2 = EntityEndPoint(l2);
  const double rx = e2.x - l1.start.x, ry = e2.y - l1.start.y;
  const double t = (rx * d2y - ry * d2x) / cross;
  const double u = (d1x * ry - d1y * rx) / cross;
  *pi = {l1.start.x + t * d1x, l1.start.y + t * d1y};
  *tOut = t;
  *uOut = u;
  *deflOut = SignedDeflection(l1.startAzimuth, l2.startAzimuth);
  return true;
}

/// Solves a decoded Civil 3D alignment sub-entity graph into an exact GoSurvey `alignment::Alignment`.
[[nodiscard]] bool BuildCivilAlignment(const libredwgcivil::AlignmentRecord& rec, double ox, double oy,
                                       alignment::Alignment* out, std::string* why, double* preFixedLengthOut) {
  using Kind = libredwgcivil::AlignmentSubEntityKind;
  if (rec.subEntities.empty()) {
    *why = "it has no decoded sub-entities";
    return false;
  }
  std::unordered_map<uint32_t, const libredwgcivil::AlignmentSubEntityRecord*> byId;
  for (const auto& s : rec.subEntities) byId.emplace(s.id, &s);

  const libredwgcivil::AlignmentSubEntityRecord* head = nullptr;
  for (const auto& s : rec.subEntities) {
    if (s.previous == 0) {
      if (head != nullptr) {
        *why = "it has more than one starting sub-entity";
        return false;
      }
      head = &s;
    }
  }
  if (head == nullptr) {
    *why = "it has no starting sub-entity";
    return false;
  }

  std::vector<const libredwgcivil::AlignmentSubEntityRecord*> chain;
  std::unordered_set<uint32_t> visited;
  for (const auto* cur = head; cur != nullptr;) {
    if (!visited.insert(cur->id).second) {
      *why = "its sub-entity links loop back on themselves";
      return false;
    }
    chain.push_back(cur);
    if (cur->next == 0) break;
    const auto it = byId.find(cur->next);
    if (it == byId.end()) {
      *why = "sub-entity " + std::to_string(cur->next) + " is of a Civil 3D type GoSurvey does not decode yet";
      return false;
    }
    cur = it->second;
  }

  const size_t n = chain.size();
  struct SolvedNode {
    bool solved = false;
    bool centerOnly = false;
    alignment::Point2 center{};
    std::vector<alignment::Entity> entities;
  };
  std::vector<SolvedNode> nodes(n);

  auto localPt = [&](double wx, double wy) -> alignment::Point2 { return {wx - ox, wy - oy}; };

  // Pass 1: anchor all Fixed entities.
  for (size_t k = 0; k < n; ++k) {
    const auto& r = *chain[k];
    if (r.kind == Kind::FixedLineTwoPoints) {
      const alignment::Point2 a = localPt(r.ax, r.ay), b = localPt(r.bx, r.by);
      const double len = std::hypot(b.x - a.x, b.y - a.y);
      if (!(len > 1e-9)) {
        *why = "fixed tangent " + std::to_string(r.id) + " has zero length";
        return false;
      }
      alignment::Entity e;
      e.kind = alignment::EntityKind::Line;
      e.start = a;
      e.startAzimuth = NormAz(std::atan2(b.x - a.x, b.y - a.y));
      e.length = len;
      e.constraint = alignment::Entity::Constraint::Fixed;
      nodes[k].entities = {e};
      nodes[k].solved = true;
    } else if (r.kind == Kind::FixedCurveThreePoints) {
      alignment::Entity e;
      if (!ArcFromThreePoints(localPt(r.ax, r.ay), localPt(r.bx, r.by), localPt(r.cx, r.cy), &e)) {
        *why = "fixed three-point curve " + std::to_string(r.id) + " is degenerate";
        return false;
      }
      nodes[k].entities = {e};
      nodes[k].solved = true;
    } else if (r.kind == Kind::FixedCurveCenterRadius) {
      alignment::Entity e;
      e.kind = alignment::EntityKind::Arc;
      e.radius = r.radius;
      e.right = r.clockwise;
      e.length = r.radius * kAlignPi;  // Civil 3D default semicircle unless trimmed by adjacent entities
      e.start = {r.cx - ox - r.radius, r.cy - oy};
      e.startAzimuth = r.clockwise ? 0.0 : kAlignPi;
      e.constraint = alignment::Entity::Constraint::Fixed;
      nodes[k].entities = {e};
      nodes[k].center = localPt(r.cx, r.cy);
      nodes[k].centerOnly = true;
      nodes[k].solved = true;
    }
  }

  auto forwardFloatPass = [&]() -> bool {
    for (size_t k = 1; k < n; ++k) {
      if (nodes[k].solved || !nodes[k - 1].solved || nodes[k - 1].entities.empty()) continue;
      const auto& r = *chain[k];
      alignment::Entity& prevEnt = nodes[k - 1].entities.back();
      const alignment::Point2 pEnd = EntityEndPoint(prevEnt);
      const double azEnd = EntityEndAzimuth(prevEnt);

      if (r.kind == Kind::FloatLinePrevByLength) {
        alignment::Entity e;
        e.kind = alignment::EntityKind::Line;
        e.start = pEnd;
        e.startAzimuth = azEnd;
        e.length = r.length;
        e.constraint = alignment::Entity::Constraint::FloatOnPrev;
        nodes[k].entities = {e};
        nodes[k].solved = true;
      } else if (r.kind == Kind::FloatLinePrevThroughPoint) {
        const alignment::Point2 pt = localPt(r.ax, r.ay);
        alignment::Entity e;
        e.kind = alignment::EntityKind::Line;
        e.constraint = alignment::Entity::Constraint::FloatOnPrev;
        if (prevEnt.kind == alignment::EntityKind::Arc) {
          const alignment::Point2 c = ArcCenter(prevEnt);
          const double s1 = prevEnt.right ? 1.0 : -1.0;
          const double dx = pt.x - c.x, dy = pt.y - c.y;
          const double dist = std::hypot(dx, dy);
          if (!(dist > prevEnt.radius + 1e-9)) {
            *why = "floating tangent " + std::to_string(r.id) + " through-point lies inside preceding curve";
            return false;
          }
          const double L = std::sqrt(dist * dist - prevEnt.radius * prevEnt.radius);
          const double az = NormAz(std::atan2(dx, dy) + std::atan2(s1 * prevEnt.radius, L));
          const double nx = std::cos(az), ny = -std::sin(az);
          const alignment::Point2 t1{c.x - s1 * prevEnt.radius * nx, c.y - s1 * prevEnt.radius * ny};
          const double sweep = PositiveSweep(prevEnt.startAzimuth, az, prevEnt.right);
          if (!(sweep > 1e-9 && sweep < kAlignTwoPi - 1e-9)) {
            *why = "floating tangent " + std::to_string(r.id) + " collapses preceding curve";
            return false;
          }
          prevEnt.length = prevEnt.radius * sweep;
          e.start = t1;
          e.startAzimuth = az;
          e.length = L;
        } else {
          const double along = (pt.x - pEnd.x) * std::sin(azEnd) + (pt.y - pEnd.y) * std::cos(azEnd);
          if (!(along > 1e-9)) {
            *why = "floating tangent " + std::to_string(r.id) + " has non-positive length";
            return false;
          }
          e.start = pEnd;
          e.startAzimuth = azEnd;
          e.length = along;
        }
        nodes[k].entities = {e};
        nodes[k].solved = true;
      } else if (r.kind == Kind::FloatCurvePrevRadiusLength) {
        alignment::Entity e;
        e.kind = alignment::EntityKind::Arc;
        e.start = pEnd;
        e.startAzimuth = azEnd;
        e.radius = r.radius;
        e.length = r.length;
        e.right = r.clockwise;
        e.definedByLength = true;
        e.constraint = alignment::Entity::Constraint::FloatOnPrev;
        nodes[k].entities = {e};
        nodes[k].solved = true;
      } else if (r.kind == Kind::FloatCurvePrevThroughPoint) {
        const alignment::Point2 pt = localPt(r.ax, r.ay);
        const double wx = pt.x - pEnd.x, wy = pt.y - pEnd.y;
        const double ux = std::sin(azEnd), uy = std::cos(azEnd);
        const double nx = std::cos(azEnd), ny = -std::sin(azEnd);
        const double along = wx * ux + wy * uy;
        const double lat = wx * nx + wy * ny;
        if (!(std::fabs(lat) > 1e-9)) {
          *why = "floating curve " + std::to_string(r.id) + " through-point is collinear with previous tangent";
          return false;
        }
        const bool right = lat > 0.0;
        const double w2 = wx * wx + wy * wy;
        const double radius = w2 / (2.0 * std::fabs(lat));
        const double delta = along >= 0.0 ? 2.0 * std::atan2(std::fabs(lat), along)
                                          : 2.0 * (kAlignPi - std::atan2(std::fabs(lat), -along));
        if (!(radius > 1e-9) || !(delta > 1e-12 && delta < kAlignTwoPi - 1e-12)) {
          *why = "floating curve " + std::to_string(r.id) + " is degenerate";
          return false;
        }
        alignment::Entity e;
        e.kind = alignment::EntityKind::Arc;
        e.start = pEnd;
        e.startAzimuth = azEnd;
        e.radius = radius;
        e.length = radius * delta;
        e.right = right;
        e.sizeBy = alignment::Entity::SizeBy::ThroughPoint;
        e.constraint = alignment::Entity::Constraint::FloatOnPrev;
        nodes[k].entities = {e};
        nodes[k].solved = true;
      } else if (r.kind == Kind::FloatSpiralPrev || r.kind == Kind::FixedSpiralOutCurve) {
        alignment::Entity e;
        e.kind = alignment::EntityKind::Spiral;
        e.start = pEnd;
        e.startAzimuth = azEnd;
        e.length = r.length;
        e.startRadius = r.kind == Kind::FloatSpiralPrev ? 0.0 : r.radius;
        e.radius = r.kind == Kind::FloatSpiralPrev ? r.radius : 0.0;
        e.right = r.clockwise;
        e.constraint = alignment::Entity::Constraint::FloatOnPrev;
        nodes[k].entities = {e};
        nodes[k].solved = true;
      }
    }
    return true;
  };

  auto backwardFloatPass = [&]() -> bool {
    for (size_t k = n; k >= 2; --k) {
      const size_t i = k - 2;
      if (nodes[i].solved || !nodes[i + 1].solved || nodes[i + 1].entities.empty()) continue;
      const auto& r = *chain[i];
      const alignment::Entity& nextEnt = nodes[i + 1].entities.front();
      if (r.kind == Kind::FloatCurveNextRadiusLength) {
        alignment::Entity e;
        e.kind = alignment::EntityKind::Arc;
        e.radius = r.radius;
        e.length = r.length;
        e.right = r.clockwise;
        e.definedByLength = true;
        e.constraint = alignment::Entity::Constraint::FloatOnNext;
        const double s = e.right ? 1.0 : -1.0;
        const double theta = s * (e.length / e.radius);
        e.startAzimuth = NormAz(nextEnt.startAzimuth - theta);
        const alignment::Point2 disp = EntityEndPoint(e);  // e.start is (0,0) so EndPoint == displacement
        e.start = {nextEnt.start.x - disp.x, nextEnt.start.y - disp.y};
        nodes[i].entities = {e};
        nodes[i].solved = true;
      } else if (r.kind == Kind::FloatLineNextByLength) {
        alignment::Entity e;
        e.kind = alignment::EntityKind::Line;
        e.startAzimuth = nextEnt.startAzimuth;
        e.length = r.length;
        e.start = {nextEnt.start.x - r.length * std::sin(e.startAzimuth),
                   nextEnt.start.y - r.length * std::cos(e.startAzimuth)};
        e.constraint = alignment::Entity::Constraint::FloatOnNext;
        nodes[i].entities = {e};
        nodes[i].solved = true;
      }
    }
    return true;
  };

  if (!forwardFloatPass() || !backwardFloatPass()) return false;

  // Pass 4: solve Free entities (FreeCurveRadius, FreeCurveThroughPoint, FreeScs, FreeLineBetweenCurves).
  for (size_t k = 1; k + 1 < n; ++k) {
    if (nodes[k].solved) continue;
    const auto& r = *chain[k];
    if (!nodes[k - 1].solved || !nodes[k + 1].solved || nodes[k - 1].entities.empty() || nodes[k + 1].entities.empty()) {
      *why = "free sub-entity " + std::to_string(r.id) + " does not lie between two solved entities";
      return false;
    }
    alignment::Entity& prevEnt = nodes[k - 1].entities.back();
    alignment::Entity& nextEnt = nodes[k + 1].entities.front();

    if (r.kind == Kind::FreeLineBetweenCurves) {
      if (prevEnt.kind != alignment::EntityKind::Arc || nextEnt.kind != alignment::EntityKind::Arc) {
        *why = "free tangent " + std::to_string(r.id) + " does not lie between two curves";
        return false;
      }
      const alignment::Point2 c1 = nodes[k - 1].centerOnly ? nodes[k - 1].center : ArcCenter(prevEnt);
      const alignment::Point2 c2 = nodes[k + 1].centerOnly ? nodes[k + 1].center : ArcCenter(nextEnt);
      const double s1 = prevEnt.right ? 1.0 : -1.0;
      const double s2 = nextEnt.right ? 1.0 : -1.0;
      const double endAz2 = EntityEndAzimuth(nextEnt);
      const double dx = c2.x - c1.x, dy = c2.y - c1.y;
      const double dist = std::hypot(dx, dy);
      const double deltaR = s2 * nextEnt.radius - s1 * prevEnt.radius;
      if (!(dist > std::fabs(deltaR) + 1e-9)) {
        *why = "no common tangent fits for free tangent " + std::to_string(r.id);
        return false;
      }
      const double L = std::sqrt(dist * dist - deltaR * deltaR);
      const double az = NormAz(std::atan2(dx, dy) + std::atan2(-deltaR, L));
      const double nx = std::cos(az), ny = -std::sin(az);
      const alignment::Point2 t1{c1.x - s1 * prevEnt.radius * nx, c1.y - s1 * prevEnt.radius * ny};
      const alignment::Point2 t2{c2.x - s2 * nextEnt.radius * nx, c2.y - s2 * nextEnt.radius * ny};
      if (nodes[k - 1].centerOnly) {
        prevEnt.startAzimuth = NormAz(az - (prevEnt.right ? kAlignPi : -kAlignPi));
        prevEnt.start = {c1.x + s1 * prevEnt.radius * nx, c1.y + s1 * prevEnt.radius * ny};
        prevEnt.length = prevEnt.radius * kAlignPi;
        nodes[k - 1].centerOnly = false;
      } else {
        const double d1 = PositiveSweep(prevEnt.startAzimuth, az, prevEnt.right);
        if (!(d1 > 1e-9 && d1 < kAlignTwoPi - 1e-9)) {
          *why = "free tangent " + std::to_string(r.id) + " collapses preceding curve";
          return false;
        }
        prevEnt.length = prevEnt.radius * d1;
      }
      if (nodes[k + 1].centerOnly) {
        nextEnt.start = t2;
        nextEnt.startAzimuth = az;
        nextEnt.length = nextEnt.radius * kAlignPi;
        nodes[k + 1].centerOnly = false;
      } else {
        const double d2 = PositiveSweep(az, endAz2, nextEnt.right);
        if (!(d2 > 1e-9 && d2 < kAlignTwoPi - 1e-9)) {
          *why = "free tangent " + std::to_string(r.id) + " collapses following curve";
          return false;
        }
        nextEnt.start = t2;
        nextEnt.startAzimuth = az;
        nextEnt.length = nextEnt.radius * d2;
      }
      alignment::Entity line;
      line.kind = alignment::EntityKind::Line;
      line.start = t1;
      line.startAzimuth = az;
      line.length = L;
      line.constraint = alignment::Entity::Constraint::Free;
      nodes[k].entities = {line};
      nodes[k].solved = true;
    } else if (r.kind == Kind::FreeCurveRadius || r.kind == Kind::FreeCurveThroughPoint) {
      if (prevEnt.kind != alignment::EntityKind::Line || nextEnt.kind != alignment::EntityKind::Line) {
        *why = "free curve " + std::to_string(r.id) + " does not lie between two tangents";
        return false;
      }
      alignment::Point2 pi;
      double t = 0.0, u = 0.0, defl = 0.0;
      if (!IntersectTangentLines(prevEnt, nextEnt, &pi, &t, &u, &defl)) {
        *why = "tangents around free curve " + std::to_string(r.id) + " are parallel";
        return false;
      }
      const double phi = 0.5 * std::fabs(defl);
      double radius = r.radius;
      if (r.kind == Kind::FreeCurveThroughPoint) {
        const alignment::Point2 pt = localPt(r.ax, r.ay);
        const double side = defl > 0.0 ? 1.0 : -1.0;
        const double bisAz = NormAz(prevEnt.startAzimuth + 0.5 * defl + side * 0.5 * kAlignPi);
        const double bx = std::sin(bisAz), by = std::cos(bisAz);
        const double wx = pt.x - pi.x, wy = pt.y - pi.y;
        const double wb = wx * bx + wy * by;
        const double tanP = std::tan(phi), cosP = std::cos(phi);
        const double qa = tanP * tanP;
        const double qb = -2.0 * wb / cosP;
        const double qc = wx * wx + wy * wy;
        const double disc = qb * qb - 4.0 * qa * qc;
        if (!(qa > 1e-18) || disc < 0.0) {
          *why = "free curve " + std::to_string(r.id) + " through-point has no tangent circle solution";
          return false;
        }
        const double sd = std::sqrt(disc);
        const double r1 = (-qb - sd) / (2.0 * qa);
        const double r2 = (-qb + sd) / (2.0 * qa);
        auto fits = [&](double rc) {
          if (!(rc > 1e-6)) return false;
          const double T = rc * tanP;
          return t - T > 1e-9 && u - T > 1e-9;
        };
        if (fits(r2)) radius = r2;
        else if (fits(r1)) radius = r1;
        else {
          *why = "free curve " + std::to_string(r.id) + " through-point does not fit between its tangents";
          return false;
        }
      }
      const double T = radius * std::tan(phi);
      if (!(t > 0.0) || !(u > 0.0) || !(t - T > 1e-9) || !(u - T > 1e-9)) {
        *why = "free curve " + std::to_string(r.id) + " does not fit between its tangents";
        return false;
      }
      const double d1x = std::sin(prevEnt.startAzimuth), d1y = std::cos(prevEnt.startAzimuth);
      const double d2x = std::sin(nextEnt.startAzimuth), d2y = std::cos(nextEnt.startAzimuth);
      prevEnt.length = t - T;
      alignment::Entity arc;
      arc.kind = alignment::EntityKind::Arc;
      arc.start = {pi.x - T * d1x, pi.y - T * d1y};
      arc.startAzimuth = prevEnt.startAzimuth;
      arc.radius = radius;
      arc.length = radius * std::fabs(defl);
      arc.right = defl > 0.0;
      arc.constraint = alignment::Entity::Constraint::Free;
      if (r.kind == Kind::FreeCurveThroughPoint) arc.sizeBy = alignment::Entity::SizeBy::ThroughPoint;
      nextEnt.start = {pi.x + T * d2x, pi.y + T * d2y};
      nextEnt.length = u - T;
      nodes[k].entities = {arc};
      nodes[k].solved = true;
    } else if (r.kind == Kind::FreeScs) {
      if (prevEnt.kind != alignment::EntityKind::Line || nextEnt.kind != alignment::EntityKind::Line) {
        *why = "free spiral-curve-spiral " + std::to_string(r.id) + " does not lie between two tangents";
        return false;
      }
      alignment::Point2 pi;
      double t = 0.0, u = 0.0, defl = 0.0;
      if (!IntersectTangentLines(prevEnt, nextEnt, &pi, &t, &u, &defl)) {
        *why = "tangents around free spiral-curve-spiral " + std::to_string(r.id) + " are parallel";
        return false;
      }
      const alignment::Point2 e2 = EntityEndPoint(nextEnt);
      alignment::Alignment mini;
      std::string miniWhy;
      std::vector<std::string> miniWarn;
      const std::vector<alignment::Point2> pis = {prevEnt.start, pi, e2};
      const std::vector<alignment::CurveSettings> settings = {
          alignment::CurveSettings{}, {true, r.radius, r.spiralIn, r.spiralOut}, alignment::CurveSettings{}};
      if (!alignment::BuildFromPis(pis, settings, &mini, &miniWhy, &miniWarn) || !miniWarn.empty() ||
          mini.Entities().size() != 5) {
        *why = !miniWarn.empty() ? miniWarn.front() : (miniWhy.empty() ? "free SCS failed to solve" : miniWhy);
        return false;
      }
      prevEnt.length = mini.Entities()[0].length;
      nodes[k].entities = {mini.Entities()[1], mini.Entities()[2], mini.Entities()[3]};
      nodes[k].solved = true;
      nextEnt.start = mini.Entities()[4].start;
      nextEnt.length = mini.Entities()[4].length;
    }
  }

  // A free entity can trim/reorient an adjacent center-radius arc after the first
  // floating passes. Re-solve trailing previous-anchored entities so their starts
  // follow the updated endpoint; otherwise a solved tail tangent stays on the old
  // semicircle endpoint.
  size_t lastFree = n;
  for (size_t k = 0; k < n; ++k)
    if (std::any_of(nodes[k].entities.begin(), nodes[k].entities.end(), [](const alignment::Entity& e) {
          return e.constraint == alignment::Entity::Constraint::Free;
        }))
      lastFree = k;
  if (lastFree < n) {
    for (size_t k = lastFree + 1; k < n; ++k) {
      const Kind kind = chain[k]->kind;
      if (kind != Kind::FloatLinePrevByLength && kind != Kind::FloatLinePrevThroughPoint &&
          kind != Kind::FloatCurvePrevRadiusLength && kind != Kind::FloatCurvePrevThroughPoint &&
          kind != Kind::FloatSpiralPrev)
        continue;
      nodes[k].entities.clear();
      nodes[k].solved = false;
    }
    if (!forwardFloatPass()) return false;
  }

  if (!forwardFloatPass() || !backwardFloatPass()) return false;

  alignment::Alignment built;
  double preFixedLength = 0.0;
  bool seenNonFloatNext = false;
  for (size_t k = 0; k < n; ++k) {
    if (!nodes[k].solved || nodes[k].entities.empty()) {
      *why = "sub-entity " + std::to_string(chain[k]->id) + " could not be resolved";
      return false;
    }
    for (const alignment::Entity& e : nodes[k].entities) {
      if (!seenNonFloatNext) {
        if (e.constraint == alignment::Entity::Constraint::FloatOnNext) preFixedLength += e.length;
        else seenNonFloatNext = true;
      }
      if (!built.AppendRaw(e)) {
        *why = "sub-entity " + std::to_string(chain[k]->id) + " produced invalid geometry";
        return false;
      }
    }
  }
  if (preFixedLengthOut != nullptr) *preFixedLengthOut = preFixedLength;
  *out = std::move(built);
  return true;
}

float CivilAlignmentLineweightMm(int16_t raw) {
  if (raw < 0) return -1.0f;  // -1 = ByLayer, -2 = ByBlock, -3 = Default
  return static_cast<float>(raw) * 0.01f;
}

std::unordered_map<uint64_t, std::string> ImportCivilAlignmentStyles(AppCommandState& st, Dwg_Data* dwg,
                                                                     std::vector<std::string>& log) {
  std::unordered_map<uint64_t, std::string> byHandle;
  unsigned decoded = 0;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object& obj = dwg->object[i];
    if (!HasCivilClass(dwg, &obj, "AECC_ALIGNMENT_STYLE")) continue;
    const auto strings = CivilStringStart(obj);
    if (!strings) continue;
    const auto rec = libredwgcivil::DecodeAlignmentStyle(obj.unknown_bits, obj.num_unknown_bits, *strings,
                                                         obj.stringstream_size);
    if (!rec) continue;
    std::string styleName = libredwgcad_detail::DecodeDwgString(rec->name.c_str(), true);
    if (styleName.empty()) continue;
    const std::string baseName = styleName;
    for (int suffix = 2; AlignmentStyles::Find(st.drawing.alignmentStyles, styleName) != nullptr; ++suffix)
      styleName = baseName + " (" + std::to_string(suffix) + ")";
    byHandle.emplace(obj.handle.value, styleName);
    AlignmentStyle sty = AlignmentStyles::StandardAlignmentStyle();
    sty.name = styleName;
    auto applyComp = [&](SurfaceComponentStyle& dst, std::size_t idx) {
      dst.visible = rec->components[idx].visible;
      const std::string col = CivilComponentColor(rec->components[idx].color);
      dst.color = col.empty() ? "ByLayer" : col;
      dst.lineweightMm = CivilAlignmentLineweightMm(rec->components[idx].lineweight);
    };
    applyComp(sty.tangent, libredwgcivil::kAlignmentStyleLineDisplay);
    applyComp(sty.curve, libredwgcivil::kAlignmentStyleCurveDisplay);
    applyComp(sty.spiral, libredwgcivil::kAlignmentStyleSpiralDisplay);
    applyComp(sty.arrows, libredwgcivil::kAlignmentStyleArrowDisplay);
    st.drawing.alignmentStyles.push_back(std::move(sty));
    ++decoded;
  }
  if (decoded > 0) log.push_back("Civil alignment styles decoded: " + std::to_string(decoded));
  return byHandle;
}

std::string EnsureCivilLabelSet(AppCommandState& st, bool majorOn, double majorInc, bool minorOn, bool geomOn,
                                bool speedOn, bool eqOn) {
  AlignmentLabelSet want = AlignmentLabelSets::StandardLabelSet();
  want.majorStationsOn = majorOn;
  want.majorInterval = majorInc > 0.0 ? majorInc : 100.0;
  want.minorStationsOn = minorOn;
  want.geometryPointsOn = geomOn;
  want.designSpeedsOn = speedOn;
  want.equationsOn = eqOn;
  for (const AlignmentLabelSet& existing : st.drawing.alignmentLabelSets) {
    if (existing.majorStationsOn == want.majorStationsOn && existing.minorStationsOn == want.minorStationsOn &&
        std::fabs(existing.majorInterval - want.majorInterval) < 1e-6 &&
        existing.geometryPointsOn == want.geometryPointsOn && existing.designSpeedsOn == want.designSpeedsOn &&
        existing.equationsOn == want.equationsOn)
      return existing.name;
  }
  std::string base = "Civil 3D";
  if (majorOn) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), " %.0f", want.majorInterval);
    base += buf;
  } else {
    base += " No Labels";
  }
  if (geomOn) base += " + Geom";
  std::string name = base;
  for (int suffix = 2; AlignmentLabelSets::Find(st.drawing.alignmentLabelSets, name) != nullptr; ++suffix)
    name = base + " (" + std::to_string(suffix) + ")";
  want.name = name;
  st.drawing.alignmentLabelSets.push_back(std::move(want));
  return name;
}

}  // namespace civil_align_detail

/// Imports every Civil 3D alignment GoSurvey can rebuild exactly, together with its alignment style, label groups,
/// design speeds, station equations, and station/offset callout labels. Returns the handles of all imported alignment
/// objects and their owned Civil 3D label entities so their proxy bounding boxes are not also read as model polylines.
std::unordered_set<BITCODE_RLL> ImportCivilAlignments(AppCommandState& st, Dwg_Data* dwg,
                                                      std::vector<std::string>& log) {
  assert(dwg != nullptr);
  assert(st.drawing.alignments.size() < st.drawing.alignments.max_size());
  std::unordered_set<BITCODE_RLL> imported;
  const auto styleNamesByHandle = civil_align_detail::ImportCivilAlignmentStyles(st, dwg, log);

  // Pre-scan Civil 3D alignment label groups by owning AECC_ALIGNMENT handle (refs[3]).
  struct CivilLabelGroupInfo {
    bool hasMajor = false;
    double majorInc = 100.0;
    bool hasMinor = false;
    bool hasGeom = false;
    bool hasDesignSpeed = false;
    std::vector<BITCODE_RLL> handles;
  };
  std::unordered_map<uint64_t, CivilLabelGroupInfo> labelGroups;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object& obj = dwg->object[i];
    if (obj.supertype != DWG_SUPERTYPE_ENTITY || obj.tio.entity == nullptr) continue;
    const bool isMajor = HasCivilClass(dwg, &obj, "AECC_ALIGNMENT_STATION_LABEL_GROUP");
    const bool isMinor = HasCivilClass(dwg, &obj, "AECC_ALIGNMENT_MINOR_STATION_LABEL_GROUP");
    const bool isGeom = HasCivilClass(dwg, &obj, "AECC_ALIGNMENT_GEOMPOINT_LABEL_GROUP");
    const bool isSpeed = HasCivilClass(dwg, &obj, "AECC_ALIGNMENT_DESIGN_SPEED_LABEL_GROUP");
    if (!isMajor && !isMinor && !isGeom && !isSpeed) continue;
    const auto refs = CivilReferences(obj);
    if (refs.size() < 4 || refs[3] == 0) continue;
    CivilLabelGroupInfo& info = labelGroups[refs[3]];
    info.handles.push_back(obj.handle.value);
    if (isMajor) {
      info.hasMajor = true;
      if (const auto s = CivilStringStart(obj)) {
        if (const auto decoded = libredwgcivil::DecodeAlignmentStationLabelGroup(
                obj.unknown_bits, obj.num_unknown_bits, *s, obj.stringstream_size))
          info.majorInc = decoded->majorIncrement;
      }
    }
    if (isMinor) info.hasMinor = true;
    if (isGeom) info.hasGeom = true;
    if (isSpeed) info.hasDesignSpeed = true;
  }

  std::unordered_map<uint64_t, size_t> alignmentIdxByHandle;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object& object = dwg->object[i];
    if (object.type < 500 || object.type - 500 >= dwg->num_classes || object.supertype != DWG_SUPERTYPE_ENTITY ||
        object.tio.entity == nullptr)
      continue;
    const char* cls = dwg->dwg_class[object.type - 500].dxfname;
    if (cls == nullptr || std::strcmp(cls, "AECC_ALIGNMENT") != 0) continue;
    std::size_t stringStart = object.num_unknown_bits, stringBits = 0;
    const std::size_t prefix = object.common_size + object.bitsize_pos;
    const std::size_t trailer = object.stringstream_size >= 32768 ? 33 : 17;
    if (object.has_strings && object.bitsize >= prefix + trailer + object.stringstream_size) {
      stringStart = object.bitsize - prefix - trailer - object.stringstream_size;
      stringBits = object.stringstream_size;
    }
    const auto rec = libredwgcivil::DecodeAlignment(object.unknown_bits, object.num_unknown_bits, stringStart, stringBits);
    std::string name = rec && !rec->name.empty() ? libredwgcad_detail::DecodeDwgString(rec->name.c_str(), true)
                                                 : std::string("Civil 3D alignment");
    std::string why = "its data could not be read";
    alignment::Alignment made;
    double preFixedLength = 0.0;
    const bool ok = rec.has_value() && civil_align_detail::BuildCivilAlignment(
                                           *rec, st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY,
                                           &made, &why, &preFixedLength);
    if (!ok) {
      log.push_back("DWG import — Civil 3D alignment \"" + name + "\" was not imported: " + why + ".");
      continue;
    }
    name = UniqueAlignmentName(st, name);
    made.name = name;
    if (!rec->description.empty())
      made.description = libredwgcad_detail::DecodeDwgString(rec->description.c_str(), true);
    if (rec->alignmentType && *rec->alignmentType >= 1 && *rec->alignmentType <= 5)
      made.type = static_cast<alignment::AlignmentType>(*rec->alignmentType);
    made.layer = AttrFromEnt(dwg, object.tio.entity).layer;
    if (made.layer.empty()) made.layer = "0";
    if (rec->startingStation) made.startingStation = *rec->startingStation - preFixedLength;

    // Resolve alignment style reference (handle index 5).
    const auto refs = CivilReferences(object);
    if (refs.size() > 5) {
      if (const auto styIt = styleNamesByHandle.find(refs[5]); styIt != styleNamesByHandle.end())
        made.style = styIt->second;
    }

    size_t equations = 0;
    std::string refused;
    for (const libredwgcivil::AlignmentEquationRecord& e : rec->equations) {
      alignment::StationEquation eq;
      eq.rawBack = e.rawStationBack;
      eq.ahead = e.stationAhead;
      eq.increasing = e.increasing;
      if (made.AddStationEquation(eq)) ++equations;
      else refused += " " + std::to_string(e.rawStationBack) + " -> " + std::to_string(e.stationAhead);
    }

    for (const libredwgcivil::AlignmentDesignSpeedRecord& ds : rec->designSpeeds) {
      if (ds.speed > 0.0) made.designSpeeds.push_back({ds.rawStation, ds.speed});
    }

    // Apply Civil 3D label group configuration when present.
    if (const auto lgIt = labelGroups.find(object.handle.value); lgIt != labelGroups.end()) {
      const CivilLabelGroupInfo& lg = lgIt->second;
      made.labelSet = civil_align_detail::EnsureCivilLabelSet(
          st, lg.hasMajor, lg.majorInc, lg.hasMinor, lg.hasGeom, lg.hasDesignSpeed, !made.equations.empty());
      for (BITCODE_RLL lh : lg.handles) imported.insert(lh);
    }

    made.id = st.nextEntityId++;
    log.push_back("DWG import — Civil 3D alignment \"" + name + "\": " + std::to_string(made.Entities().size()) +
                  " entities, " + std::to_string(equations) + " station equation(s)" +
                  (made.designSpeeds.empty() ? "" : ", " + std::to_string(made.designSpeeds.size()) + " design speed(s)") +
                  (rec->startingStation ? "" : "; its starting station was not decoded (0+00 used)") +
                  (refused.empty() ? "" : "; station equations refused (raw station back -> ahead):" + refused) + ".");
    const bool hasSpiral = std::any_of(made.Entities().begin(), made.Entities().end(),
                                       [](const alignment::Entity& e) { return e.kind == alignment::EntityKind::Spiral; });
    log.push_back("  not decoded for \"" + name + "\": design criteria/checks" +
                  (hasSpiral ? "; non-clothoid spiral types are read as clothoids" : "") + ".");
    alignmentIdxByHandle.emplace(object.handle.value, st.drawing.alignments.size());
    st.drawing.alignments.push_back(std::move(made));
    imported.insert(object.handle.value);
  }

  // Import AECC_STATION_OFFSET_LABEL callouts linked to imported alignments (refs[3] == owning alignment handle).
  unsigned importedSoLabels = 0;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object& obj = dwg->object[i];
    if (obj.supertype != DWG_SUPERTYPE_ENTITY || obj.tio.entity == nullptr ||
        !HasCivilClass(dwg, &obj, "AECC_STATION_OFFSET_LABEL"))
      continue;
    const auto refs = CivilReferences(obj);
    if (refs.size() < 4) continue;
    const auto alIt = alignmentIdxByHandle.find(refs[3]);
    if (alIt == alignmentIdxByHandle.end()) continue;
    const auto decoded = libredwgcivil::DecodeStationOffsetLabel(obj.unknown_bits, obj.num_unknown_bits);
    if (!decoded) continue;
    alignment::StationOffsetLabel sl;
    sl.fixed = true;
    sl.fixedPoint = {decoded->anchor.x - st.drawing.worldDocumentOriginX,
                     decoded->anchor.y - st.drawing.worldDocumentOriginY};
    sl.dragged = decoded->dragged;
    sl.draggedPoint = {decoded->anchor.x + decoded->dragOffset.x - st.drawing.worldDocumentOriginX,
                       decoded->anchor.y + decoded->dragOffset.y - st.drawing.worldDocumentOriginY};
    sl.showCoordinates = true;
    st.drawing.alignments[alIt->second].stationLabels.push_back(sl);
    imported.insert(obj.handle.value);
    ++importedSoLabels;
  }
  if (importedSoLabels > 0)
    log.push_back("Civil station/offset labels decoded: " + std::to_string(importedSoLabels));

  return imported;
}
