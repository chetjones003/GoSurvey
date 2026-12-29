#include "NetworkApproximation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg2Rad = kPi / 180.0;
/// Sine of the flattest angle two sight lines may cross at and still place a station.
constexpr double kMinCrossing = 0.05;

using Points = std::unordered_map<int, NetworkPlanPoint>;

double Wrap(double a) { return std::remainder(a, 2.0 * kPi); }
double Length(const NetworkPlanPoint& a, const NetworkPlanPoint& b) { return std::hypot(b.e - a.e, b.n - a.n); }
double AzimuthOf(const NetworkPlanPoint& a, const NetworkPlanPoint& b) { return std::atan2(b.e - a.e, b.n - a.n); }
NetworkPlanPoint Along(const NetworkPlanPoint& from, double azimuth, double distance) {
    return {from.e + distance * std::sin(azimuth), from.n + distance * std::cos(azimuth)};
}

/// An angle turned at a station, clockwise from one target to another, radians.
struct Turn {
    int at = 0, from = 0, to = 0;
    double angle = 0.0;
};

/// One frame of coordinates that grows outward from the stations already in it.
class PlanFrame {
public:
    PlanFrame(const std::vector<Turn>& turns, const std::vector<NetworkDistObs>& dists, Points& placed)
        : m_Turns(turns), m_Dists(dists), m_Placed(placed) {
        for (const NetworkDistObs& dist : dists) {
            m_Neighbours[dist.fromId].push_back({dist.toId, dist.distance});
            m_Neighbours[dist.toId].push_back({dist.fromId, dist.distance});
        }
        for (const Turn& turn : turns) m_TurnsAt[turn.at].push_back(turn);
    }

    void SetAzimuth(int from, int to, double azimuth) {
        m_Azimuths[Key(from, to)] = azimuth;
        m_Azimuths[Key(to, from)] = Wrap(azimuth + kPi);
        m_Rays.insert({from, to});
        m_Rays.insert({to, from});
    }

    void Grow(const std::set<int>& wanted) {
        for (bool grew = true; grew;) {
            grew = false;
            while (CarryAzimuths()) grew = true;
            while (PlaceByRadiation()) grew = true;
            if (grew) continue;
            // The weaker fixes run only when nothing better is left, one station at a time.
            for (const int id : wanted) {
                if (m_Placed.count(id)) continue;
                NetworkPlanPoint at;
                if (!Intersect(id, at) && !CrossDistances(id, at) && !Resect(id, at)) continue;
                m_Placed[id] = at;
                grew = true;
                break;
            }
        }
    }

private:
    struct Neighbour {
        int id = 0;
        double distance = 0.0;
    };

    static std::uint64_t Key(int a, int b) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a)) << 32) | static_cast<std::uint32_t>(b);
    }

    const NetworkPlanPoint* Find(int id) const {
        const auto it = m_Placed.find(id);
        return it == m_Placed.end() ? nullptr : &it->second;
    }

    bool KnownAzimuth(int from, int to, double& azimuth) const {
        const NetworkPlanPoint* a = Find(from);
        const NetworkPlanPoint* b = Find(to);
        if (a && b && Length(*a, *b) > 1e-6) { azimuth = AzimuthOf(*a, *b); return true; }
        const auto it = m_Azimuths.find(Key(from, to));
        if (it == m_Azimuths.end()) return false;
        azimuth = it->second;
        return true;
    }

    bool CarryAzimuths() {
        bool grew = false;
        for (const Turn& turn : m_Turns) {
            double from = 0.0, to = 0.0;
            const bool hasFrom = KnownAzimuth(turn.at, turn.from, from), hasTo = KnownAzimuth(turn.at, turn.to, to);
            if (hasFrom == hasTo) continue;
            if (hasFrom) SetAzimuth(turn.at, turn.to, Wrap(from + turn.angle));
            else SetAzimuth(turn.at, turn.from, Wrap(to - turn.angle));
            grew = true;
        }
        return grew;
    }

    bool PlaceByRadiation() {
        bool grew = false;
        for (const NetworkDistObs& dist : m_Dists) {
            const NetworkPlanPoint* from = Find(dist.fromId);
            const NetworkPlanPoint* to = Find(dist.toId);
            if (!from == !to) continue;
            const int known = from ? dist.fromId : dist.toId, wanted = from ? dist.toId : dist.fromId;
            double azimuth = 0.0;
            if (!KnownAzimuth(known, wanted, azimuth)) continue;
            m_Placed[wanted] = Along(from ? *from : *to, azimuth, dist.distance);
            grew = true;
        }
        return grew;
    }

    /// Two sight lines of known azimuth from placed stations; the squarest crossing wins.
    bool Intersect(int id, NetworkPlanPoint& out) const {
        struct Ray { NetworkPlanPoint from; double azimuth; };
        std::vector<Ray> rays;
        for (auto it = m_Rays.lower_bound({id, INT32_MIN}); it != m_Rays.end() && it->first == id; ++it)
            if (const NetworkPlanPoint* other = Find(it->second))
                rays.push_back({*other, m_Azimuths.at(Key(it->second, id))});
        double best = kMinCrossing;
        for (std::size_t i = 0; i < rays.size(); ++i)
            for (std::size_t j = i + 1; j < rays.size(); ++j) {
                const Ray& a = rays[i];
                const Ray& b = rays[j];
                const double crossing = std::sin(b.azimuth - a.azimuth);
                if (std::abs(crossing) <= best) continue;
                const double de = b.from.e - a.from.e, dn = b.from.n - a.from.n;
                const double along = (dn * std::sin(b.azimuth) - de * std::cos(b.azimuth)) / crossing;
                const double alongB = (dn * std::sin(a.azimuth) - de * std::cos(a.azimuth)) / crossing;
                if (!(along > 1e-6) || !(alongB > 1e-6)) continue;  // behind an instrument
                best = std::abs(crossing);
                out = Along(a.from, a.azimuth, along);
            }
        return best > kMinCrossing;
    }

    /// Two distances leave two places to choose from; an angle or a third distance picks one.
    bool CrossDistances(int id, NetworkPlanPoint& out) const {
        const auto it = m_Neighbours.find(id);
        if (it == m_Neighbours.end()) return false;
        std::vector<Neighbour> known;
        for (const Neighbour& neighbour : it->second)
            if (Find(neighbour.id)) known.push_back(neighbour);
        for (std::size_t i = 0; i < known.size(); ++i)
            for (std::size_t j = i + 1; j < known.size(); ++j) {
                if (known[i].id == known[j].id) continue;
                const NetworkPlanPoint& a = *Find(known[i].id);
                const NetworkPlanPoint& b = *Find(known[j].id);
                const double base = Length(a, b), da = known[i].distance, db = known[j].distance;
                if (base < 1e-6) continue;
                const double along = (da * da - db * db + base * base) / (2.0 * base);
                const double height2 = da * da - along * along;
                // Measured distances can fall just short of meeting on a nearly straight line.
                if (height2 < -1e-3 * da * da) continue;
                const double height = std::sqrt(std::max(0.0, height2)), azimuth = AzimuthOf(a, b);
                const NetworkPlanPoint foot = Along(a, azimuth, along);
                const NetworkPlanPoint right = Along(foot, azimuth + 0.5 * kPi, height), left = Along(foot, azimuth - 0.5 * kPi, height);
                const double rightMiss = Misfit(id, right), leftMiss = Misfit(id, left);
                if (height > 0.01 * base && std::abs(rightMiss - leftMiss) < 1e-3) continue;
                out = rightMiss < leftMiss ? right : left;
                return true;
            }
        return false;
    }

    /// A placed station sighted from an unplaced one, and the angle to it from any one line of the round, radians.
    struct Sight {
        int target = 0;
        double reading = 0.0;
    };

    /// The placed stations sighted from \p id, one list for each round whose angles tie together.
    std::vector<std::vector<Sight>> RoundsAt(int id) const {
        std::vector<std::vector<Sight>> rounds;
        const auto here = m_TurnsAt.find(id);
        if (here == m_TurnsAt.end()) return rounds;
        std::unordered_map<int, double> reading;
        for (const Turn& start : here->second) {
            if (reading.count(start.from) || reading.count(start.to)) continue;
            std::vector<int> targets{start.from};
            reading[start.from] = 0.0;
            for (bool grew = true; grew;) {
                grew = false;
                for (const Turn& turn : here->second) {
                    const bool hasFrom = reading.count(turn.from) > 0, hasTo = reading.count(turn.to) > 0;
                    if (hasFrom == hasTo) continue;
                    if (hasFrom) reading[turn.to] = reading[turn.from] + turn.angle;
                    else reading[turn.from] = reading[turn.to] - turn.angle;
                    targets.push_back(hasFrom ? turn.to : turn.from);
                    grew = true;
                }
            }
            std::vector<Sight> placed;
            for (const int target : targets)
                if (Find(target)) placed.push_back({target, reading[target]});
            rounds.push_back(std::move(placed));
        }
        return rounds;
    }

    /// How badly \p at disagrees with the measurements to placed stations, radians.
    double Misfit(int id, const NetworkPlanPoint& at) const {
        double miss = 0.0;
        for (const std::vector<Sight>& round : RoundsAt(id))
            for (std::size_t i = 1; i < round.size(); ++i)
                miss += std::abs(Wrap(AzimuthOf(at, *Find(round[i].target)) - AzimuthOf(at, *Find(round[0].target)) -
                                      (round[i].reading - round[0].reading)));
        const auto it = m_Neighbours.find(id);
        if (it != m_Neighbours.end()) for (const Neighbour& neighbour : it->second)
            if (const NetworkPlanPoint* other = Find(neighbour.id))
                miss += std::abs(Length(at, *other) - neighbour.distance) / std::max(1.0, neighbour.distance);
        return miss;
    }

    /// Three placed stations sighted from an unplaced one: where the circles through each pair meet.
    bool Resect(int id, NetworkPlanPoint& out) const {
        for (const std::vector<Sight>& round : RoundsAt(id))
            for (const Sight& shared : round)
                for (std::size_t i = 0; i < round.size(); ++i)
                    for (std::size_t j = i + 1; j < round.size(); ++j)
                        if (round[i].target != shared.target && round[j].target != shared.target &&
                            CrossCircles(shared, round[i], round[j], out))
                            return true;
        return false;
    }

    bool CrossCircles(const Sight& shared, const Sight& first, const Sight& second, NetworkPlanPoint& out) const {
        NetworkPlanPoint c1, c2;
        if (!CircleCentre(shared, first, c1) || !CircleCentre(shared, second, c2)) return false;
        const NetworkPlanPoint& s = *Find(shared.target);
        const double apart = Length(c1, c2), radius = Length(c1, s);
        if (apart < 0.02 * radius) return false;  // all four stations near one circle
        // Both circles pass through the shared station; the wanted one is its mirror across the line of centres.
        const double ue = (c2.e - c1.e) / apart, un = (c2.n - c1.n) / apart;
        const double along = (s.e - c1.e) * ue + (s.n - c1.n) * un;
        const NetworkPlanPoint p{2.0 * (c1.e + along * ue) - s.e, 2.0 * (c1.n + along * un) - s.n};
        if (Length(p, s) < 1e-3 * radius) return false;
        out = p;
        return true;
    }

    /// The centre of the circle on which two placed stations are seen under the angle between their sights.
    bool CircleCentre(const Sight& from, const Sight& to, NetworkPlanPoint& centre) const {
        const NetworkPlanPoint& a = *Find(from.target);
        const NetworkPlanPoint& b = *Find(to.target);
        const double sine = std::sin(to.reading - from.reading);
        if (std::abs(sine) < kMinCrossing || Length(a, b) < 1e-6) return false;
        const double half = 0.5 * std::cos(to.reading - from.reading) / sine;
        centre = {0.5 * (a.e + b.e) + half * (b.n - a.n), 0.5 * (a.n + b.n) - half * (b.e - a.e)};
        return true;
    }

    const std::vector<Turn>& m_Turns;
    const std::vector<NetworkDistObs>& m_Dists;
    Points& m_Placed;
    std::unordered_map<int, std::vector<Neighbour>> m_Neighbours;
    std::unordered_map<int, std::vector<Turn>> m_TurnsAt;
    std::unordered_map<std::uint64_t, double> m_Azimuths;
    std::set<std::pair<int, int>> m_Rays;
};

/// Builds a loose piece of the network in its own frame, then swings it onto two stations it shares with \p placed.
bool PlaceLoosePiece(const std::vector<Turn>& turns, const std::vector<NetworkDistObs>& dists,
                     const std::set<int>& wanted, Points& placed) {
    std::set<int> tried;
    for (const NetworkDistObs& seed : dists) {
        if ((placed.count(seed.fromId) && placed.count(seed.toId)) || (tried.count(seed.fromId) && tried.count(seed.toId)) ||
            !(seed.distance > 1e-6))
            continue;
        Points local{{seed.fromId, {0.0, 0.0}}, {seed.toId, {0.0, seed.distance}}};
        PlanFrame(turns, dists, local).Grow(wanted);
        int a = 0, b = 0;
        double longest = 1e-3;
        std::vector<int> shared;
        for (const auto& entry : local) {
            tried.insert(entry.first);
            if (placed.count(entry.first)) shared.push_back(entry.first);
        }
        std::sort(shared.begin(), shared.end());
        for (const int id : shared) {
            const double apart = Length(local.at(shared.front()), local.at(id));
            if (apart > longest) { longest = apart; a = shared.front(); b = id; }
        }
        if (longest <= 1e-3 || local.size() == shared.size()) continue;
        const NetworkPlanPoint from = placed.at(a), localFrom = local.at(a);
        const double swing = AzimuthOf(from, placed.at(b)) - AzimuthOf(localFrom, local.at(b));
        for (const auto& [id, at] : local)
            if (!placed.count(id) && Length(localFrom, at) > 0.0)
                placed[id] = Along(from, AzimuthOf(localFrom, at) + swing, Length(localFrom, at));
        return true;
    }
    return false;
}

}  // namespace

std::vector<int> PlaceNetworkStations(const NetworkPlanObs& obs, std::unordered_map<int, NetworkPlanPoint>& placed) {
    std::vector<Turn> turns;
    std::set<int> wanted;
    for (const NetworkAngleObs& angle : obs.angles) {
        turns.push_back({angle.atId, angle.fromId, angle.toId, angle.angleDeg * kDeg2Rad});
        wanted.insert({angle.atId, angle.fromId, angle.toId});
    }
    std::unordered_map<int, const NetworkDirectionObs*> firstOfSet;
    for (const NetworkDirectionObs& direction : obs.directions) {
        wanted.insert({direction.atId, direction.toId});
        const auto [it, isFirst] = firstOfSet.insert({direction.setId, &direction});
        if (isFirst || it->second->toId == direction.toId) continue;
        turns.push_back({direction.atId, it->second->toId, direction.toId,
                         (direction.directionDeg - it->second->directionDeg) * kDeg2Rad});
    }
    for (const NetworkDistObs& dist : obs.dists) wanted.insert({dist.fromId, dist.toId});
    for (const NetworkAzimuthObs& azimuth : obs.azimuths) wanted.insert({azimuth.fromId, azimuth.toId});

    const auto allPlaced = [&] {
        return std::all_of(wanted.begin(), wanted.end(), [&](int id) { return placed.count(id) > 0; });
    };
    while (!allPlaced()) {
        PlanFrame frame(turns, obs.dists, placed);
        for (const NetworkAzimuthObs& azimuth : obs.azimuths)
            frame.SetAzimuth(azimuth.fromId, azimuth.toId, azimuth.azimuthDeg * kDeg2Rad);
        frame.Grow(wanted);
        if (allPlaced() || !PlaceLoosePiece(turns, obs.dists, wanted, placed)) break;
    }

    std::vector<int> unreached;
    for (const int id : wanted)
        if (!placed.count(id)) unreached.push_back(id);
    return unreached;
}
