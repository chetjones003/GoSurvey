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

// --- REQ-496.3 Civil 3D alignments (D-2026-11-04-m) ---

/// Where the lines through two tangents cross: their PI. False for parallel tangents.
[[nodiscard]] bool TangentsMeet(const libredwgcivil::AlignmentTangentRecord& a,
                                const libredwgcivil::AlignmentTangentRecord& b, alignment::Point2* pi) {
  assert(pi != nullptr);
  const double ux = a.bx - a.ax, uy = a.by - a.ay, vx = b.bx - b.ax, vy = b.by - b.ay;
  const double cross = ux * vy - uy * vx;
  assert(std::isfinite(cross));
  if (std::fabs(cross) <= 1e-12 * std::hypot(ux, uy) * std::hypot(vx, vy)) return false;
  const double t = ((b.ax - a.ax) * vy - (b.ay - a.ay) * vx) / cross;
  *pi = {a.ax + t * ux, a.ay + t * uy};
  return true;
}

/// The PIs (world coordinates) and per-PI curve settings of a decoded Civil 3D alignment, walking from the tangent
/// with nothing before it through the sub-entity links. False, naming the problem, when a link leads to a sub-entity
/// that was not decoded. A decoded record no link reaches cannot change the road and is left out.
[[nodiscard]] bool CivilAlignmentPis(const libredwgcivil::AlignmentRecord& rec, std::vector<alignment::Point2>* pis,
                                     std::vector<alignment::CurveSettings>* settings, std::string* why) {
  assert(pis != nullptr && settings != nullptr && why != nullptr);
  assert(!rec.tangents.empty());
  auto tangentWith = [&](uint32_t id) {
    return std::find_if(rec.tangents.begin(), rec.tangents.end(), [&](const auto& t) { return t.id == id; });
  };
  auto cornerWith = [&](uint32_t id) {
    return std::find_if(rec.corners.begin(), rec.corners.end(), [&](const auto& c) { return c.id == id; });
  };
  const auto first = std::find_if(rec.tangents.begin(), rec.tangents.end(), [](const auto& t) { return t.previous == 0; });
  if (first == rec.tangents.end()) {
    *why = "it does not start with a fixed tangent";
    return false;
  }
  pis->assign(1, {first->ax, first->ay});
  settings->assign(1, alignment::CurveSettings{});
  auto current = first;
  const size_t limit = rec.tangents.size() + rec.corners.size();
  for (size_t step = 0; step <= limit && current->next != 0; ++step) {
    alignment::CurveSettings corner{false, 0.0, 0.0, 0.0};
    uint32_t nextTangent = current->next;
    if (const auto c = cornerWith(current->next); c != rec.corners.end()) {
      corner = {true, c->radius, c->spiralIn, c->spiralOut};
      nextTangent = c->next;
    }
    const auto next = tangentWith(nextTangent);
    alignment::Point2 pi;
    if (next == rec.tangents.end()) {
      *why = "sub-entity " + std::to_string(nextTangent) +
             " is not a fixed tangent, free curve or free spiral-curve-spiral group, which are the kinds GoSurvey reads";
      return false;
    }
    if (!TangentsMeet(*current, *next, &pi)) {
      *why = "tangents " + std::to_string(current->id) + " and " + std::to_string(next->id) + " are parallel";
      return false;
    }
    pis->push_back(pi);
    settings->push_back(corner);
    current = next;
  }
  if (current->next != 0) {
    *why = "its sub-entity links loop back on themselves";
    return false;
  }
  pis->push_back({current->bx, current->by});
  settings->push_back(alignment::CurveSettings{});
  return true;
}

/// Imports every Civil 3D alignment GoSurvey can rebuild exactly; the others are named in the log (REQ-201). Returns
/// the handles of the imported ones, whose proxy previews are then not also read as display geometry.
std::unordered_set<BITCODE_RLL> ImportCivilAlignments(AppCommandState& st, Dwg_Data* dwg,
                                                      std::vector<std::string>& log) {
  assert(dwg != nullptr);
  assert(st.drawing.alignments.size() < st.drawing.alignments.max_size());
  std::unordered_set<BITCODE_RLL> imported;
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
    std::vector<alignment::Point2> pis;
    std::vector<alignment::CurveSettings> settings;
    std::string why = "its data could not be read";
    std::vector<std::string> warnings;
    alignment::Alignment made;
    bool ok = rec.has_value() && CivilAlignmentPis(*rec, &pis, &settings, &why);
    for (alignment::Point2& p : pis) p = {p.x - st.drawing.worldDocumentOriginX, p.y - st.drawing.worldDocumentOriginY};
    ok = ok && alignment::BuildFromPis(pis, settings, &made, &why, &warnings);
    if (ok && !warnings.empty()) {
      why = warnings.front();  // a curve that does not fit as decoded would not be Civil 3D's geometry
      ok = false;
    }
    if (!ok) {
      log.push_back("DWG import — Civil 3D alignment \"" + name + "\" was not imported: " + why + ".");
      continue;
    }
    name = UniqueAlignmentName(st, name);
    made.name = name;
    made.layer = AttrFromEnt(dwg, object.tio.entity).layer;
    if (made.layer.empty()) made.layer = "0";
    if (rec->startingStation) made.startingStation = *rec->startingStation;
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
    made.id = st.nextEntityId++;
    log.push_back("DWG import — Civil 3D alignment \"" + name + "\": " + std::to_string(made.Entities().size()) +
                  " entities, " + std::to_string(equations) + " station equation(s)" +
                  (rec->startingStation ? "" : "; its starting station was not decoded (0+00 used)") +
                  (refused.empty() ? "" : "; station equations refused (raw station back -> ahead):" + refused) + ".");
    // REQ-496.3 / REQ-201: say what was not read, so nothing is dropped silently.
    const bool hasSpiral = std::any_of(made.Entities().begin(), made.Entities().end(),
                                       [](const alignment::Entity& e) { return e.kind == alignment::EntityKind::Spiral; });
    log.push_back("  not decoded for \"" + name + "\": type, description, alignment style, label set, labels, design "
                  "criteria and design speeds (Standard and defaults used)" +
                  (hasSpiral ? "; the spiral type is not decoded and its spirals are read as clothoids" : "") + ".");
    st.drawing.alignments.push_back(std::move(made));
    imported.insert(object.handle.value);
  }
  return imported;
}
