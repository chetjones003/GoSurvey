// REQ-443 / #803: preserve DWG SPLINE data as a native curve.
static bool ImportSpline(AppCommandState& st, const Dwg_Entity_SPLINE* sp, const Xf2& xf,
                         const EntityAttributes& at) {
  if (sp == nullptr)
    return false;
  CadSpline s;
  s.degree = sp->degree;
  s.periodic = sp->periodic != 0 || (sp->splineflags & SPLINE_SPLINEFLAGS_CLOSED) != 0 || sp->closed_b != 0;
  if (sp->num_knots > 0 && sp->knots != nullptr)
    s.knots.assign(sp->knots, sp->knots + sp->num_knots);
  if (sp->num_ctrl_pts > 0 && sp->ctrl_pts != nullptr) {
    for (BITCODE_BL i = 0; i < sp->num_ctrl_pts; ++i) {
      const auto& p = sp->ctrl_pts[i];
      double x = 0.0, y = 0.0;
      xf.apply(p.x, p.y, &x, &y);
      s.ctrl.push_back({x - st.drawing.worldDocumentOriginX, y - st.drawing.worldDocumentOriginY, p.z});
      if (sp->weighted || sp->rational) s.weights.push_back(p.w > 0.0 ? p.w : 1.0);
    }
  }
  if (sp->num_fit_pts > 0 && sp->fit_pts != nullptr) {
    for (BITCODE_BS i = 0; i < sp->num_fit_pts; ++i) {
      const auto& p = sp->fit_pts[i];
      double x = 0.0, y = 0.0;
      xf.apply(p.x, p.y, &x, &y);
      s.fit.push_back({x - st.drawing.worldDocumentOriginX, y - st.drawing.worldDocumentOriginY, p.z});
    }
  }
  if (!spline::Validate(s).empty()) return false;
  st.drawing.cadSplines.push_back(std::move(s));
  st.drawing.cadSplineAttrs.push_back(at);
  return true;
}

static void EllipseParamPoint(const Dwg_Entity_ELLIPSE* e, double t, double* outX, double* outY,
                              double* outZ) {
  const double mx = e->sm_axis.x;
  const double my = e->sm_axis.y;
  const double mlen = std::hypot(mx, my);
  if (mlen < 1.e-12) {
    *outX = e->center.x;
    *outY = e->center.y;
    *outZ = e->center.z;
    return;
  }
  const double minX = -my / mlen * mlen * e->axis_ratio;
  const double minY = mx / mlen * mlen * e->axis_ratio;
  *outX = e->center.x + std::cos(t) * mx + std::sin(t) * minX;
  *outY = e->center.y + std::cos(t) * my + std::sin(t) * minY;
  *outZ = e->center.z;
}

// REQ-170, issue #613: partial elliptical arcs become an open polyline approximation.
static bool ImportTrimmedEllipseAsPolyline(AppCommandState& st, const Dwg_Entity_ELLIPSE* e, const Xf2& xf,
                                           const EntityAttributes& at) {
  if (e == nullptr)
    return false;
  double a0 = e->start_angle;
  double a1 = e->end_angle;
  while (a1 < a0)
    a1 += 2.0 * kPi;
  double span = a1 - a0;
  while (span > 2.0 * kPi)
    span -= 2.0 * kPi;
  if (span < 1.e-9)
    return false;
  const int nseg = std::max(8, static_cast<int>(std::ceil(span / (kPi / 12.0))));
  std::vector<double> xyz;
  xyz.reserve(static_cast<size_t>(nseg + 1) * 3);
  for (int i = 0; i <= nseg; ++i) {
    const double t = a0 + span * (static_cast<double>(i) / static_cast<double>(nseg));
    double px = 0.0, py = 0.0, pz = 0.0;
    EllipseParamPoint(e, t, &px, &py, &pz);
    double wx = 0.0, wy = 0.0;
    xf.apply(px, py, &wx, &wy);
    xyz.push_back(wx);
    xyz.push_back(wy);
    xyz.push_back(pz);
  }
  if (xyz.size() < 6)
    return false;
  LocalPolyline(st, xyz, false, at);
  return true;
}

static bool CornersEqual2d(const BITCODE_2RD& a, const BITCODE_2RD& b) {
  return std::fabs(a.x - b.x) < 1.e-9 && std::fabs(a.y - b.y) < 1.e-9;
}

// REQ-170, issue #613: 2D SOLID / TRACE → solid filled region (ADR-011).
static bool Import2DSolidOrTrace(AppCommandState& st, const BITCODE_2RD& c1, const BITCODE_2RD& c2,
                                 const BITCODE_2RD& c3, const BITCODE_2RD& c4, double elev, const Xf2& xf,
                                 const EntityAttributes& at) {
  CadFilledRegion region;
  region.loopStart.push_back(0);
  auto pushCorner = [&](const BITCODE_2RD& c) {
    double wx = 0.0, wy = 0.0;
    xf.apply(c.x, c.y, &wx, &wy);
    region.vertsXyz.push_back(wx - st.drawing.worldDocumentOriginX);
    region.vertsXyz.push_back(wy - st.drawing.worldDocumentOriginY);
    region.vertsXyz.push_back(elev);
  };
  pushCorner(c1);
  pushCorner(c2);
  pushCorner(c3);
  if (!CornersEqual2d(c3, c4))
    pushCorner(c4);
  if (region.vertsXyz.size() < 9)
    return false;
  region.patternName.clear();
  st.drawing.cadFilledRegions.push_back(std::move(region));
  st.drawing.cadFilledRegionAttrs.push_back(at);
  return true;
}

static bool Import3DFaceAsMesh(AppCommandState& st, Dwg_Data* dwg, Dwg_Object_Entity* owner,
                               const Dwg_Entity__3DFACE* f, const Xf2& xf, const EntityAttributes& at) {
  if (f == nullptr)
    return false;
  auto same3d = [](const BITCODE_3BD& a, const BITCODE_3BD& b) {
    return std::fabs(a.x - b.x) < 1.e-9 && std::fabs(a.y - b.y) < 1.e-9 && std::fabs(a.z - b.z) < 1.e-9;
  };
  const bool triangle = same3d(f->corner3, f->corner4);
  auto mesh = std::make_shared<CadMesh>();
  mesh->sourceName = "DWG 3DFACE";
  auto addVert = [&](const BITCODE_3BD& p) {
    double wx = 0.0, wy = 0.0;
    xf.apply(p.x, p.y, &wx, &wy);
    mesh->vertsXyz.push_back(static_cast<float>(wx - st.drawing.worldDocumentOriginX));
    mesh->vertsXyz.push_back(static_cast<float>(wy - st.drawing.worldDocumentOriginY));
    mesh->vertsXyz.push_back(static_cast<float>(p.z));
    mesh->normalsXyz.push_back(0.f);
    mesh->normalsXyz.push_back(0.f);
    mesh->normalsXyz.push_back(1.f);
  };
  addVert(f->corner1);
  addVert(f->corner2);
  addVert(f->corner3);
  if (!triangle)
    addVert(f->corner4);
  if (triangle) {
    mesh->indices = {0, 1, 2};
  } else {
    mesh->indices = {0, 1, 2, 0, 2, 3};
  }
  CadMeshPart part;
  part.name = "3DFACE";
  part.indexBegin = 0;
  part.indexCount = static_cast<int>(mesh->indices.size());
  mesh->parts.push_back(part);
  PushImportedMesh(st, dwg, owner, std::move(mesh), at);
  return true;
}

static bool ImportPolylineMesh(AppCommandState& st, Dwg_Data* dwg, Dwg_Object* obj,
                               const Dwg_Entity_POLYLINE_MESH* pm, const Xf2& xf,
                               const EntityAttributes& at) {
  if (dwg == nullptr || obj == nullptr || pm == nullptr)
    return false;
  const int m = static_cast<int>(pm->num_m_verts);
  const int n = static_cast<int>(pm->num_n_verts);
  if (m < 2 || n < 2)
    return false;
  std::vector<dwg_point_3d> grid;
  grid.reserve(static_cast<size_t>(m * n));
  auto appendVertex = [&](Dwg_Object* v) {
    if (v == nullptr || v->fixedtype != DWG_TYPE_VERTEX_MESH || v->tio.entity == nullptr ||
        v->tio.entity->tio.VERTEX_MESH == nullptr)
      return;
    const Dwg_Entity_VERTEX_3D* p = v->tio.entity->tio.VERTEX_MESH;
    grid.push_back({p->point.x, p->point.y, p->point.z});
  };
  if (pm->num_owned > 0 && pm->vertex != nullptr) {
    for (BITCODE_BL i = 0; i < pm->num_owned; ++i) {
      Dwg_Object* v = pm->vertex[i] != nullptr ? pm->vertex[i]->obj : nullptr;
      if (v == nullptr && pm->vertex[i] != nullptr)
        v = dwg_resolve_handle_silent(dwg, pm->vertex[i]->absolute_ref);
      appendVertex(v);
    }
  } else {
    for (Dwg_Object* v = get_first_owned_entity(obj); v != nullptr; v = get_next_owned_entity(obj, v))
      appendVertex(v);
  }
  if (static_cast<int>(grid.size()) < m * n && pm->first_vertex != nullptr) {
    grid.clear();
    Dwg_Object* v = pm->first_vertex->obj;
    if (v == nullptr)
      v = dwg_resolve_handle_silent(dwg, pm->first_vertex->absolute_ref);
    for (int guard = 0; v != nullptr && guard < m * n + 8; ++guard) {
      if (v->fixedtype == DWG_TYPE_SEQEND)
        break;
      appendVertex(v);
      Dwg_Object_Entity* entVtx = v->tio.entity;
      if (entVtx == nullptr || entVtx->next_entity == nullptr)
        break;
      v = entVtx->next_entity->obj;
      if (v == nullptr)
        v = dwg_resolve_handle_silent(dwg, entVtx->next_entity->absolute_ref);
    }
  }
  if (static_cast<int>(grid.size()) < m * n)
    return false;
  auto mesh = std::make_shared<CadMesh>();
  mesh->sourceName = "DWG POLYLINE_MESH";
  for (const dwg_point_3d& p : grid) {
    double wx = 0.0, wy = 0.0;
    xf.apply(p.x, p.y, &wx, &wy);
    mesh->vertsXyz.push_back(static_cast<float>(wx - st.drawing.worldDocumentOriginX));
    mesh->vertsXyz.push_back(static_cast<float>(wy - st.drawing.worldDocumentOriginY));
    mesh->vertsXyz.push_back(static_cast<float>(p.z));
    mesh->normalsXyz.push_back(0.f);
    mesh->normalsXyz.push_back(0.f);
    mesh->normalsXyz.push_back(1.f);
  }
  auto idx = [&](int mi, int ni) { return static_cast<std::uint32_t>(mi * n + ni); };
  for (int mi = 0; mi + 1 < m; ++mi) {
    for (int ni = 0; ni + 1 < n; ++ni) {
      const std::uint32_t a = idx(mi, ni);
      const std::uint32_t b = idx(mi + 1, ni);
      const std::uint32_t c = idx(mi, ni + 1);
      const std::uint32_t d = idx(mi + 1, ni + 1);
      mesh->indices.push_back(a);
      mesh->indices.push_back(b);
      mesh->indices.push_back(c);
      mesh->indices.push_back(b);
      mesh->indices.push_back(d);
      mesh->indices.push_back(c);
    }
  }
  CadMeshPart part;
  part.name = "Mesh";
  part.indexBegin = 0;
  part.indexCount = static_cast<int>(mesh->indices.size());
  mesh->parts.push_back(part);
  PushImportedMesh(st, dwg, obj != nullptr ? obj->tio.entity : nullptr, std::move(mesh), at);
  return true;
}

static int PfaceVertexIndex(BITCODE_BSd raw) {
  if (raw == 0)
    return -1;
  const int idx = static_cast<int>(raw);
  if (idx < 0)
    return -idx - 1;
  return idx - 1;
}

static bool ImportPolylinePFace(AppCommandState& st, Dwg_Data* dwg, Dwg_Object* obj,
                                const Dwg_Entity_POLYLINE_PFACE* pf, const Xf2& xf,
                                const EntityAttributes& at) {
  if (dwg == nullptr || obj == nullptr || pf == nullptr)
    return false;
  int nv = static_cast<int>(pf->numverts);
  int nf = static_cast<int>(pf->numfaces);
  std::vector<dwg_point_3d> positions;
  std::vector<Dwg_Entity_VERTEX_PFACE_FACE*> faces;
  positions.reserve(static_cast<size_t>(nv));
  faces.reserve(static_cast<size_t>(nf));
  auto inspectVertexObject = [&](Dwg_Object* v) {
    if (v == nullptr || v->tio.entity == nullptr)
      return;
    if (v->fixedtype == DWG_TYPE_VERTEX_PFACE && v->tio.entity->tio.VERTEX_PFACE != nullptr) {
      const Dwg_Entity_VERTEX_3D* p = v->tio.entity->tio.VERTEX_PFACE;
      positions.push_back({p->point.x, p->point.y, p->point.z});
    } else if (v->fixedtype == DWG_TYPE_VERTEX_PFACE_FACE &&
               v->tio.entity->tio.VERTEX_PFACE_FACE != nullptr) {
      faces.push_back(v->tio.entity->tio.VERTEX_PFACE_FACE);
    }
  };
  if (pf->num_owned > 0 && pf->vertex != nullptr) {
    for (BITCODE_BL i = 0; i < pf->num_owned; ++i) {
      Dwg_Object* v = pf->vertex[i] != nullptr ? pf->vertex[i]->obj : nullptr;
      if (v == nullptr && pf->vertex[i] != nullptr)
        v = dwg_resolve_handle_silent(dwg, pf->vertex[i]->absolute_ref);
      inspectVertexObject(v);
    }
  } else {
    for (Dwg_Object* v = get_first_owned_entity(obj); v != nullptr; v = get_next_owned_entity(obj, v))
      inspectVertexObject(v);
  }
  if ((static_cast<int>(positions.size()) < nv || static_cast<int>(faces.size()) < nf) &&
      pf->first_vertex != nullptr) {
    positions.clear();
    faces.clear();
    Dwg_Object* v = pf->first_vertex->obj;
    if (v == nullptr)
      v = dwg_resolve_handle_silent(dwg, pf->first_vertex->absolute_ref);
    for (int guard = 0; v != nullptr && guard < nv + nf + 8; ++guard) {
      if (v->fixedtype == DWG_TYPE_SEQEND)
        break;
      inspectVertexObject(v);
      Dwg_Object_Entity* entVtx = v->tio.entity;
      if (entVtx == nullptr || entVtx->next_entity == nullptr)
        break;
      v = entVtx->next_entity->obj;
      if (v == nullptr)
        v = dwg_resolve_handle_silent(dwg, entVtx->next_entity->absolute_ref);
    }
  }
  if (static_cast<int>(positions.size()) < 3 || static_cast<int>(faces.size()) < 1) {
    positions.clear();
    faces.clear();
    const BITCODE_RLL owner = obj->handle.value;
    for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
      Dwg_Object* v = &dwg->object[i];
      if (v->supertype != DWG_SUPERTYPE_ENTITY || v->tio.entity == nullptr ||
          v->tio.entity->ownerhandle == nullptr)
        continue;
      if (v->tio.entity->ownerhandle->absolute_ref != owner)
        continue;
      inspectVertexObject(v);
    }
  }
  if (static_cast<int>(positions.size()) < 3)
    return false;
  if (nv <= 0 || nv > static_cast<int>(positions.size()))
    nv = static_cast<int>(positions.size());
  else
    positions.resize(static_cast<size_t>(nv));
  if (static_cast<int>(faces.size()) < 1)
    return false;
  if (nf <= 0 || nf > static_cast<int>(faces.size()))
    nf = static_cast<int>(faces.size());
  auto mesh = std::make_shared<CadMesh>();
  mesh->sourceName = "DWG POLYLINE_PFACE";
  for (const dwg_point_3d& p : positions) {
    double wx = 0.0, wy = 0.0;
    xf.apply(p.x, p.y, &wx, &wy);
    mesh->vertsXyz.push_back(static_cast<float>(wx - st.drawing.worldDocumentOriginX));
    mesh->vertsXyz.push_back(static_cast<float>(wy - st.drawing.worldDocumentOriginY));
    mesh->vertsXyz.push_back(static_cast<float>(p.z));
    mesh->normalsXyz.push_back(0.f);
    mesh->normalsXyz.push_back(0.f);
    mesh->normalsXyz.push_back(1.f);
  }
  auto addTri = [&](int i0, int i1, int i2) {
    if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= nv || i1 >= nv || i2 >= nv)
      return;
    mesh->indices.push_back(static_cast<std::uint32_t>(i0));
    mesh->indices.push_back(static_cast<std::uint32_t>(i1));
    mesh->indices.push_back(static_cast<std::uint32_t>(i2));
  };
  for (int fi = 0; fi < nf; ++fi) {
    const Dwg_Entity_VERTEX_PFACE_FACE* f = faces[static_cast<size_t>(fi)];
    if (f == nullptr)
      continue;
    const int i0 = PfaceVertexIndex(f->vertind[0]);
    const int i1 = PfaceVertexIndex(f->vertind[1]);
    const int i2 = PfaceVertexIndex(f->vertind[2]);
    const int i3 = PfaceVertexIndex(f->vertind[3]);
    if (i3 < 0)
      addTri(i0, i1, i2);
    else {
      addTri(i0, i1, i2);
      addTri(i0, i2, i3);
    }
  }
  if (mesh->indices.empty())
    return false;
  CadMeshPart part;
  part.name = "PFace";
  part.indexBegin = 0;
  part.indexCount = static_cast<int>(mesh->indices.size());
  mesh->parts.push_back(part);
  PushImportedMesh(st, dwg, obj != nullptr ? obj->tio.entity : nullptr, std::move(mesh), at);
  return true;
}
