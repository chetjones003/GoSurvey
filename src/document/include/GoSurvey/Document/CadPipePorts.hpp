#pragma once
// Connection ports for a pipe part that was imported without any, read from its own geometry (issue #1624).
// A SAT file carries solids but no ports, and a part with no ports cannot be aligned to what it joins.

#include "GoSurvey/Document/cadblock.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"

#include <cmath>
#include <string>
#include <vector>

/// Gives \p def the ports its flat, round faces show, when it is a sized pipe part that has none. Returns
/// whether any were added.
///
/// A face as wide as the pipe (its outside diameter, for \p def's nominal size) is an end the pipe butts up
/// to: a pipe-end port. On a flange, the farthest coaxial face on the other side is the gasket face: a
/// flange-face port. A part authored with ports (BCONNECT) keeps exactly those.
inline bool CadBlockDerivePipePorts(CadBlockDefinition* def) {
  double odFeet = 0.0;
  if (!def || !def->connections.empty() || def->partType == CadPipePartType::None ||
      !CadPipeNominalOdFeet(def->nominalSize, &odFeet))
    return false;
  struct RoundFace {
    ray3d::Vec3 centre, normal;
    double radius;
  };
  std::vector<RoundFace> faces;
  for (const CadSolidPtr& solid : def->content.cadSolids) {
    if (!solid)
      continue;
    const brep::Bounds box = brep::ComputeBounds(*solid);
    const ray3d::Vec3 middle = ray3d::Scale(ray3d::Add(box.mn, box.mx), 0.5);
    for (const brep::Face& face : solid->faces) {
      if (face.surface.kind != brep::SurfaceKind::Plane)
        continue;
      // The face's outline is its widest wholly circular loop: a bore or bolt hole is always narrower.
      RoundFace round{{}, face.surface.frame.zAxis, 0.0};
      for (const brep::Loop& loop : face.loops) {
        const brep::Edge* first = nullptr;
        bool circle = !loop.uses.empty();
        for (const brep::EdgeUse& use : loop.uses) {
          if (use.edge < 0 || static_cast<std::size_t>(use.edge) >= solid->edges.size() ||
              solid->edges[static_cast<std::size_t>(use.edge)].kind != brep::CurveKind::Arc) {
            circle = false;
            break;
          }
          const brep::Edge& e = solid->edges[static_cast<std::size_t>(use.edge)];
          if (!first)
            first = &e;
          else if (std::fabs(e.radius - first->radius) > 1e-6 ||
                   ray3d::Length(ray3d::Sub(e.frame.origin, first->frame.origin)) > 1e-6)
            circle = false;
        }
        if (circle && first && first->radius > round.radius) {
          round.radius = first->radius;
          round.centre = first->frame.origin;
        }
      }
      if (!(round.radius > 0.0))
        continue;
      if (ray3d::Dot(round.normal, ray3d::Sub(round.centre, middle)) < 0.0)
        round.normal = ray3d::Scale(round.normal, -1.0);  // out of the part
      faces.push_back(round);
    }
  }

  const auto add = [&](const RoundFace& f, std::string name, CadConnectionModeTarget target) {
    CadBlockConnection c;
    c.name = std::move(name);
    c.x = static_cast<float>(f.centre.x);
    c.y = static_cast<float>(f.centre.y);
    c.z = static_cast<float>(f.centre.z);
    c.nx = static_cast<float>(f.normal.x);
    c.ny = static_cast<float>(f.normal.y);
    c.nz = static_cast<float>(f.normal.z);
    c.nominalSize = def->nominalSize;
    CadBlockConnectionMode mode;
    mode.name = "Mode 1";
    mode.target = target;
    mode.isDefault = true;
    c.modes.push_back(std::move(mode));
    def->connections.push_back(std::move(c));
  };
  std::vector<RoundFace> ends;
  for (const RoundFace& f : faces)
    if (std::fabs(f.radius - odFeet * 0.5) <= odFeet * 0.015)
      ends.push_back(f);
  for (std::size_t i = 0; i < ends.size(); ++i)
    add(ends[i], ends.size() == 1 ? "pipeEnd" : "pipeEnd" + std::to_string(i + 1), CadConnectionModeTarget::PipeEnd);
  if (def->partType == CadPipePartType::Flange && ends.size() == 1) {
    const RoundFace& end = ends.front();
    const RoundFace* gasket = nullptr;
    double farthest = 0.0;
    for (const RoundFace& f : faces) {
      const ray3d::Vec3 to = ray3d::Sub(f.centre, end.centre);
      const double along = -ray3d::Dot(to, end.normal);
      const double off = ray3d::Length(ray3d::Add(to, ray3d::Scale(end.normal, along)));
      if (ray3d::Dot(f.normal, end.normal) < -0.999 && off < odFeet * 0.01 && along > farthest) {
        farthest = along;
        gasket = &f;
      }
    }
    if (gasket)
      add(*gasket, "gasketFace", CadConnectionModeTarget::FlangeFace);
  }
  return !def->connections.empty();
}
