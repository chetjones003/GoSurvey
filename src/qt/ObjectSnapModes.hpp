#pragma once

#include "CadCommands.hpp"

#include <vector>

/// One running object snap a user can switch on or off, as Settings and the Snap button's menu list it.
struct ObjectSnapMode {
  const char* label;
  bool AppCommandState::*on;
};

inline const std::vector<ObjectSnapMode> kObjectSnapModes = {
    {"Endpoint", &AppCommandState::objectSnapEndpoint},
    {"Midpoint", &AppCommandState::objectSnapMidpoint},
    {"Center", &AppCommandState::objectSnapCenter},
    {"Geometric center", &AppCommandState::objectSnapGeometricCenter},
    {"Quadrant", &AppCommandState::objectSnapQuadrant},
    {"Intersection", &AppCommandState::objectSnapIntersection},
    {"Apparent intersection", &AppCommandState::objectSnapApparentIntersection},
    {"Perpendicular", &AppCommandState::objectSnapPerpendicular},
    {"Station", &AppCommandState::objectSnapStation},
    {"Node", &AppCommandState::objectSnapNode},
    {"Survey point", &AppCommandState::objectSnapSurveyPoint},
    {"Surface", &AppCommandState::objectSnapSurface},
    {"Point cloud", &AppCommandState::objectSnapPointCloud}};

inline const std::vector<ObjectSnapMode> kObjectSnap3dModes = {
    {"Vertex", &AppCommandState::objectSnap3dVertex},
    {"Edge midpoint", &AppCommandState::objectSnap3dMidpointEdge},
    {"Nearest point on face", &AppCommandState::objectSnap3dNearestFace},
    {"Face center", &AppCommandState::objectSnap3dCenterFace},
    {"Knot", &AppCommandState::objectSnap3dKnot},
    {"Perpendicular to face", &AppCommandState::objectSnap3dPerpendicular}};
