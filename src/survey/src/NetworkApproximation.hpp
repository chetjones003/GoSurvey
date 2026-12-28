#pragma once

#include "GoSurvey/Survey/TraverseCalc.hpp"

#include <unordered_map>
#include <vector>

struct NetworkPlanPoint {
    double e = 0.0;
    double n = 0.0;
};

/// The horizontal measurements of a network, as the adjustment uses them.
struct NetworkPlanObs {
    const std::vector<NetworkAngleObs>& angles;
    const std::vector<NetworkDistObs>& dists;
    const std::vector<NetworkAzimuthObs>& azimuths;
    const std::vector<NetworkDirectionObs>& directions;
};

/// Works out starting coordinates for every station the measurements name that is not in
/// \p placed yet, and adds them to it. Only good enough to start an adjustment from.
/// Returns the stations it could not reach, in id order.
std::vector<int> PlaceNetworkStations(const NetworkPlanObs& obs, std::unordered_map<int, NetworkPlanPoint>& placed);
