#include "CadCommands.hpp"
#include "CadCommandsInternal.hpp"
#include "engine/StepEngine.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"
#include "CadBlocks.hpp"
#include <GoSurvey/Document/StandardPipeParts.hpp>
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <sstream>


// ---------------------------------------------------------------------------------------------
// PIPERUN (issue #486 increment B2 / REQ-345): prompted nominal size + pressure class, then
// click-to-add straight vertices — a `CadPipeRun`'s path, committed as one entity on Enter/END.
// Shaped after POLYSOLID immediately above: a path-building command with its own Kind, its own
// draft state, and one prompt-text function both the status bar and the typed-line echo share.
// Unlike POLYSOLID's plane-relative path, a pipe run's vertices are stored as absolute
// storage-coordinate xyz (REQ-057) — the same form `CadPipeRun::vertsXyz` itself uses, so commit
// is a plain copy with no second representation to keep in step.
// ---------------------------------------------------------------------------------------------

namespace {
// Defined with the rest of PIPERUN's commit path below; declared here because the cancel path sits
// above it. Inside the anonymous namespace so this is the SAME function, not a second overload.
void RemoveLivePipeRun(AppCommandState& st);
}  // namespace

// The size as typed, in the form the size table reads: `4`, `4"`, `4 in`, `1/2` and `1-1/2in` all become
// the `4in` / `0.5in` / `1.5in` label. Anything else comes back unchanged for the caller to refuse.
static std::string NormalizeTypedPipeSize(const std::string& typed) {
  std::string t = StringUtil::toLowerAsciiCopy(typed);
  if (t.size() > 1 && t.back() == '"')
    t.pop_back();
  else if (t.size() > 2 && t.compare(t.size() - 2, 2, "in") == 0)
    t.resize(t.size() - 2);
  double whole = 0.0, num = 0.0, den = 1.0;
  int used = 0;
  const int len = static_cast<int>(t.size());
  if (std::sscanf(t.c_str(), "%lf-%lf/%lf%n", &whole, &num, &den, &used) == 3 && used == len) {
  } else if (whole = 0.0, std::sscanf(t.c_str(), "%lf/%lf%n", &num, &den, &used) == 2 && used == len) {
  } else if (den = 1.0, std::sscanf(t.c_str(), "%lf%n", &num, &used) == 1 && used == len) {
  } else {
    return typed;
  }
  const double size = den > 0.0 ? whole + num / den : 0.0;
  if (!(size > 0.0) || !std::isfinite(size))
    return typed;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.6gin", size);
  return buf;
}

// `@distance<bearing`, the `@` optional, from the last vertex: the text the dynamic polar boxes put on the
// command line, so the bearing is in degrees clockwise from north (of the active UCS), as theirs is.
static bool ParsePipeRunPolar(const AppCommandState& st, const std::string& line, const ray3d::Vec3& from,
                              ray3d::Vec3* out) {
  const std::string body = !line.empty() && line[0] == '@' ? line.substr(1) : line;
  const size_t lt = body.find('<');
  if (lt == std::string::npos)
    return false;
  const auto number = [](const std::string& raw, double* v) {
    const std::string s = StringUtil::trimCopy(raw);
    char* end = nullptr;
    *v = std::strtod(s.c_str(), &end);
    return !s.empty() && end && *end == '\0' && std::isfinite(*v);
  };
  double dist = 0.0, bearing = 0.0;
  if (!CadParseLinear(st, body.substr(0, lt), &dist) || !number(body.substr(lt + 1), &bearing))
    return false;
  const double rad = bearing * 3.14159265358979323846 / 180.0;
  *out = ray3d::Add(from, ucs::UcsVectorToWorld(st.activeUcs, {dist * std::sin(rad), dist * std::cos(rad), 0.0}));
  return true;
}

void CancelPipeRunCommand(AppCommandState& st) {
  RemoveLivePipeRun(st);
  if (auto* ps = st.sessionAs<stepengine::PipeRunSession>()) {
    ps->draftVerts.clear();
    ps->phase = stepengine::PipeRunPhase::WaitNominalSize;
  }
}

std::string CadPipeRunPromptText(const AppCommandState& st) {
  using PRP = stepengine::PipeRunPhase;
  const auto* ps = st.sessionAs<stepengine::PipeRunSession>();
  const PRP phase = ps ? ps->phase : PRP::WaitNominalSize;
  const std::string classSuffix =
      st.pipeRunPressureClassTag.empty() ? std::string() : (" " + st.pipeRunPressureClassTag);
  char buf[256];
  if (phase == PRP::WaitNominalSize) {
    if (st.pipeRunNominalSize.empty())
      return "PIPERUN - nominal size (e.g. 4in), optional pressure class (CS150/CS300):";
    std::snprintf(buf, sizeof(buf), "PIPERUN - nominal size [%s%s], Enter to keep:",
                  st.pipeRunNominalSize.c_str(), classSuffix.c_str());
    return buf;
  }
  if (phase == PRP::WaitWallThickness) {
    double sch40 = 0.0;
    if (CadPipeStandardWallThicknessInches(st.pipeRunNominalSize, &sch40))
      PrintRounded(buf, sizeof(buf),
                    "PIPERUN [%s%s] - wall thickness in inches <%.3f, schedule 40>, Enter to accept:",
                    st.pipeRunNominalSize.c_str(), classSuffix.c_str(), sch40);
    else
      std::snprintf(buf, sizeof(buf), "PIPERUN [%s%s] - wall thickness in inches:",
                    st.pipeRunNominalSize.c_str(), classSuffix.c_str());
    return buf;
  }
  if (phase == PRP::WaitFirstPoint) {
    PrintRounded(buf, sizeof(buf), "PIPERUN: Start point of the %s%s pipe, wall %.3f in | ESC cancel",
                  st.pipeRunNominalSize.c_str(), classSuffix.c_str(), st.pipeRunWallThicknessIn);
    return buf;
  }
  return "PIPERUN: Next point of the " + st.pipeRunNominalSize + classSuffix + " pipe | [U] undo | [COMPASS] " +
         (st.pipeRunCompassOn ? "off" : "on") + " | [FITTINGS] " + (st.pipeRunAutoFittings ? "off" : "on") +
         " | [END] finish | ESC cancel";
}

EntityAttributes MakeNewPipeRunAttrs(AppCommandState& st, std::string_view nominalSize) {
  EntityAttributes a = MakeNewObjectAttrs(st, ObjectLayerKind::PipeRun, {});  // REQ-361
  std::string hex;
  if (CadPipeNominalSizeColor(nominalSize, &hex))
    a.color = hex;
  return a;
}

namespace {

// --- Auto-fitting elbow insertion at bends (issue #486 increment B5 / REQ-345) -------------------

/// Only 90/45-degree elbows exist in `CadPipePartType`'s own vocabulary — `kCadPipeFilletStandardAnglesDeg`
/// also has 60/30/22.5/11.25, which have no elbow PART TYPE to search the catalog for at all. Those
/// angles keep today's smooth fillet not because no catalog match was found for them, but because
/// nothing is looked up in the first place.
CadPipePartType ElbowPartTypeForSnappedAngleDeg(double snappedDeg) {
  if (std::fabs(snappedDeg - 90.0) < 1e-6)
    return CadPipePartType::Elbow90;
  if (std::fabs(snappedDeg - 45.0) < 1e-6)
    return CadPipePartType::Elbow45;
  return CadPipePartType::None;
}

/// Which of \p def's two connections mates with the PIPE ("near") vs the far side ("far"): the
/// port explicitly configured for a pipe end wins; failing that a role-tagged Inlet/Outlet pair is
/// used when present (the natural authoring convention for a through-run fitting), and failing that
/// definition order. Both left null unless \p def has EXACTLY two connections — a part tagged
/// elbow-90/-45 with any other port count cannot be auto-oriented.
///
/// The pipe-end rule is what stops a flange going in backwards (user report 2026-09-24, TASK-276). A
/// weld-neck flange carries two ports that are NOT interchangeable — a weld neck that is welded to
/// the pipe, tagged `CadConnectionModeTarget::PipeEnd`, and a gasket face that mates with another
/// flange, tagged `FlangeFace` — and the bundled 2in part gives BOTH the `Inlet` role, so both
/// tests above fell through to definition order and picked the gasket face. The caller then welds
/// whichever port this returns as `near` onto the pipe, so the fitting came out end-for-end.
///
/// `CadBlockConnectionHasExactMode` (never the `isDefault` fallback) is the same discrimination
/// `SubmitInsertBlockConnectorPick` already makes for INSERT's connector snap, for the same reason
/// and after the same report (TASK-269): a port whose only mode is flagged default looks compatible
/// with every target, so only an EXACT tag may outrank role and definition order. The rule fires
/// only when exactly one of the two ports carries it — an elbow or a tee has a pipe end on both
/// sides, and those keep the Inlet/Outlet resolution they have always had.
void PickElbowPorts(const CadBlockDefinition& def, const CadBlockConnection** near,
                    const CadBlockConnection** far) {
  *near = nullptr;
  *far = nullptr;
  if (def.connections.size() != 2)
    return;
  const CadBlockConnection& c0 = def.connections[0];
  const CadBlockConnection& c1 = def.connections[1];
  const bool pipeEnd0 = CadBlockConnectionHasExactMode(c0, CadConnectionModeTarget::PipeEnd);
  const bool pipeEnd1 = CadBlockConnectionHasExactMode(c1, CadConnectionModeTarget::PipeEnd);
  if (pipeEnd0 != pipeEnd1) {
    *near = pipeEnd0 ? &c0 : &c1;
    *far = pipeEnd0 ? &c1 : &c0;
    return;
  }
  const CadBlockConnection* inlet = nullptr;
  const CadBlockConnection* outlet = nullptr;
  for (const CadBlockConnection& c : def.connections) {
    if (c.role == CadBlockConnectionRole::Inlet && !inlet)
      inlet = &c;
    else if (c.role == CadBlockConnectionRole::Outlet && !outlet)
      outlet = &c;
  }
  if (inlet && outlet) {
    *near = inlet;
    *far = outlet;
  } else {
    *near = &c0;
    *far = &c1;
  }
}

/// How far along a leg, from where the run lines cross, a fitting's port stands and its pipe stops. The two
/// differ where the pipe runs into the port, as it does in a socket.
struct PortTakeout {
  double port = 0.0;
  double pipe = 0.0;
  bool stated = false;  ///< the part gives its own centre-to-end distance

  /// Whether a leg of \p available length has room for it.
  [[nodiscard]] bool Fits(double available) const {
    constexpr double kShortestPipe = 0.01;  // feet
    return pipe >= 0.0 && pipe <= (stated ? available - kShortestPipe : 0.9 * available);
  }
};

PortTakeout TakeoutOf(const CadBlockConnection& c, double scale) {
  const CadBlockConnectionMode* mode = CadBlockResolveMode(c, CadConnectionModeTarget::PipeEnd);
  const double engagement = mode ? mode->engagementLength : c.engagementLength;
  if (c.centreToEnd > 0.0)
    return {c.centreToEnd * scale, (c.centreToEnd - engagement) * scale, true};
  return {engagement, engagement, false};
}

ray3d::Vec3 PortPoint(const CadBlockXform& xf, const CadBlockConnection& c) {
  ray3d::Vec3 p;
  CadBlockXformPoint(xf, c.x, c.y, c.z, &p.x, &p.y, &p.z);
  return p;
}

/// Moves \p xf, already turned, so that port \p c lands on \p at.
void PinPort(const CadBlockConnection& c, const ray3d::Vec3& at, CadBlockXform* xf) {
  xf->x = xf->y = xf->z = 0.0;
  const ray3d::Vec3 now = PortPoint(*xf, c);
  xf->x = at.x - now.x;
  xf->y = at.y - now.y;
  xf->z = at.z - now.z;
}

/// Where the pipe on the leg heading \p dir stops, for a port \p xf has already placed. Read from the part
/// itself, so its real geometry decides the gap.
ray3d::Vec3 PipeStop(const CadBlockXform& xf, const CadBlockConnection& c, const PortTakeout& t,
                     const ray3d::Vec3& dir) {
  return ray3d::Sub(PortPoint(xf, c), ray3d::Scale(dir, t.port - t.pipe));
}

/// The block definitions that planning takes from the library. They leave the drawing again unless the plan is
/// carried out, and undoing it takes them out too.
class TrialBlockDefs {
 public:
  explicit TrialBlockDefs(AppCommandState& st) : st_(st), kept_(st.drawing.blockDefs.size()) {}
  TrialBlockDefs(const TrialBlockDefs&) = delete;
  TrialBlockDefs& operator=(const TrialBlockDefs&) = delete;
  ~TrialBlockDefs() { (void)TakeOut(); }

  /// Takes the undo snapshot from before the parts came in, then puts back those in \p placed.
  void PushUndoAndKeep(const std::string& undoName, const std::vector<std::string>& placed) {
    std::vector<CadBlockDefinition> tried = TakeOut();
    PushUndoSnapshot(st_, undoName);
    // A user's part may be made of other blocks that came in with it.
    const bool usersPart = std::any_of(placed.begin(), placed.end(),
                                       [](const std::string& name) { return !FindStandardPipePart(name); });
    for (CadBlockDefinition& def : tried)
      if (FindStandardPipePart(def.name) ? std::find(placed.begin(), placed.end(), def.name) != placed.end()
                                         : usersPart)
        st_.drawing.blockDefs.push_back(std::move(def));
    kept_ = st_.drawing.blockDefs.size();
  }

 private:
  std::vector<CadBlockDefinition> TakeOut() {
    std::vector<CadBlockDefinition>& defs = st_.drawing.blockDefs;
    if (defs.size() <= kept_)
      return {};
    const auto first = defs.begin() + static_cast<std::ptrdiff_t>(kept_);
    std::vector<CadBlockDefinition> out(std::make_move_iterator(first), std::make_move_iterator(defs.end()));
    defs.erase(first, defs.end());
    return out;
  }

  AppCommandState& st_;
  std::size_t kept_;
};

/// One planned elbow insertion, computed during a PLANNING pass over a PIPERUN draft before
/// anything is committed — so a validation failure anywhere in the run can still refuse the whole
/// thing without having partially inserted fittings.
struct PlannedElbow {
  std::string blockName;
  CadBlockXform xf;
  ray3d::Vec3 nearPoint;  ///< where the incoming pipe segment now ends (cut back from the corner)
  ray3d::Vec3 farPoint;   ///< where the outgoing pipe segment now starts — read from the PLANNED
                          ///< fitting's own far-port position, not independently re-derived, so the
                          ///< elbow's real geometry (not an idealized guess) decides the far-side gap
};

/// Attempts to plan ONE bend's auto-fit: catalog lookup (\ref CadPipeCatalogFind may import a library entry
/// into \p st.drawing.blockDefs; see \ref TrialBlockDefs), port/engagement resolution, a cutback-fits-the-leg
/// budget check, and two-port orientation. Returns false — falling back to a smooth bend, with the
/// reason logged — for any reason; never creates a `CadBlockRef`, only plans one.
bool TryPlanAutoFitBend(AppCommandState& st, CadPipePartType elbowType, const std::string& nominalSize,
                        CadPipePressureClass pressureClass, const ray3d::Vec3& corner,
                        const ray3d::Vec3& incomingDir, const ray3d::Vec3& outgoingDir, double offAngleDeg,
                        double availableIn, double availableOut, PlannedElbow* out,
                        std::vector<std::string>& log) {
  // A manufactured elbow turns its own angle and no other. A part the user made goes in at any bend that rounds
  // to its angle.
  constexpr double kElbowAngleToleranceDeg = 0.5;
  CadPipeCatalogQuery query{elbowType, nominalSize, pressureClass};
  query.standardParts = offAngleDeg <= kElbowAngleToleranceDeg;
  query.reportMissing = false;  // a smooth bend is an ordinary result
  std::string blockName;
  if (!CadPipeCatalogFind(st, query, &blockName, log))
    return false;
  const int di = CadBlockFindDef(st.drawing.blockDefs, blockName);
  if (di < 0)
    return false;
  const CadBlockDefinition& def = st.drawing.blockDefs[static_cast<size_t>(di)];
  const CadBlockConnection* nearC = nullptr;
  const CadBlockConnection* farC = nullptr;
  PickElbowPorts(def, &nearC, &farC);
  if (!nearC || !farC) {
    log.push_back("PIPERUN - \"" + blockName +
                  "\" needs exactly two connection ports to auto-insert; keeping a smooth bend here.");
    return false;
  }
  CadBlockXform xf;
  xf.sx = xf.sy = xf.sz = CadBlockInsertUnitsScale(st, def);
  const PortTakeout takeIn = TakeoutOf(*nearC, xf.sx);
  const PortTakeout takeOut = TakeoutOf(*farC, xf.sx);
  if (!takeIn.Fits(availableIn) || (takeOut.stated && !takeOut.Fits(availableOut))) {
    log.push_back("PIPERUN - \"" + blockName +
                  "\" does not fit this leg; keeping a smooth bend here.");
    return false;
  }

  const ray3d::Vec3 aNear{nearC->nx, nearC->ny, nearC->nz};
  const ray3d::Vec3 aFar{farC->nx, farC->ny, farC->nz};
  if (!CadBlockOrientTwoPortFitting(aNear, aFar, incomingDir, outgoingDir, &xf)) {
    log.push_back("PIPERUN - \"" + blockName +
                  "\"'s two connection ports are collinear; keeping a smooth bend here.");
    return false;
  }
  PinPort(*nearC, ray3d::Sub(corner, ray3d::Scale(incomingDir, takeIn.port)), &xf);

  out->blockName = blockName;
  out->xf = xf;
  out->nearPoint = ray3d::Sub(corner, ray3d::Scale(incomingDir, takeIn.pipe));
  out->farPoint = PipeStop(xf, *farC, takeOut, outgoingDir);
  return true;
}

/// Splits \p draftVerts into straight/smooth-filleted pieces plus planned elbow insertions at every
/// qualifying bend. A bend with no catalog match, or that fails any check in `TryPlanAutoFitBend`,
/// simply stays part of its piece's own path — `CadBuildPipeRunSweepPath` fillets it smoothly
/// exactly as it always has. If nothing qualifies, `*pieces` ends up holding the ENTIRE original
/// path as its one and only piece with `*elbows` empty — bit-identical to the pre-B5 single-run
/// commit, so a drawing with no matching library parts is completely unaffected by this function
/// existing.
void PlanPipeRunAutoFittings(AppCommandState& st, const std::vector<double>& draftVerts,
                             const std::string& nominalSize, CadPipePressureClass pressureClass,
                             std::vector<std::vector<ray3d::Vec3>>* pieces,
                             std::vector<PlannedElbow>* elbows, std::vector<std::string>& log) {
  const size_t nVerts = draftVerts.size() / 3;
  std::vector<ray3d::Vec3> v(nVerts);
  for (size_t i = 0; i < nVerts; ++i)
    v[i] = ray3d::Vec3{draftVerts[i * 3 + 0], draftVerts[i * 3 + 1], draftVerts[i * 3 + 2]};

  pieces->clear();
  elbows->clear();
  if (!st.pipeRunAutoFittings) {
    pieces->push_back(std::move(v));
    return;
  }
  pieces->push_back({v[0]});

  for (size_t i = 1; i < nVerts; ++i) {
    bool handled = false;
    if (i + 1 < nVerts) {
      std::vector<ray3d::Vec3>& cur = pieces->back();
      const ray3d::Vec3 prevPt = cur.back();
      const ray3d::Vec3 legIn = ray3d::Sub(v[i], prevPt);
      const double availableIn = ray3d::Length(legIn);
      const ray3d::Vec3 legOutRaw = ray3d::Sub(v[i + 1], v[i]);
      if (availableIn > 1e-9 && ray3d::Length(legOutRaw) > 1e-9) {
        const ray3d::Vec3 incomingDir = ray3d::Scale(legIn, 1.0 / availableIn);
        const ray3d::Vec3 outgoingDir = ray3d::Normalize(legOutRaw);
        const double cosA = std::clamp(ray3d::Dot(incomingDir, outgoingDir), -1.0, 1.0);
        const double turnRad = std::acos(cosA);
        if (turnRad >= cadpiperun_detail::kMinFilletTurnRad) {
          const double snappedDeg = CadPipeSnapFilletAngleRad(turnRad) / cadpiperun_detail::kDegToRad;
          const CadPipePartType elbowType = ElbowPartTypeForSnappedAngleDeg(snappedDeg);
          if (elbowType != CadPipePartType::None) {
            PlannedElbow planned;
            const double offAngleDeg = std::fabs(turnRad / cadpiperun_detail::kDegToRad - snappedDeg);
            if (TryPlanAutoFitBend(st, elbowType, nominalSize, pressureClass, v[i], incomingDir, outgoingDir,
                                   offAngleDeg, availableIn, ray3d::Length(legOutRaw), &planned, log)) {
              cur.push_back(planned.nearPoint);
              elbows->push_back(planned);
              pieces->push_back({planned.farPoint});
              handled = true;
            }
          }
        }
      }
    }
    if (!handled)
      pieces->back().push_back(v[i]);
  }
}

// --- Auto-fitting tee insertion at branch nodes (issue #486 increment B6 / REQ-345) -------------

/// One leg meeting at a shared point: either the NEW draft's own endpoint (`runIndex < 0`) or an
/// EXISTING `CadPipeRun`'s endpoint (`runIndex` into `st.drawing.cadPipeRuns`, `atStart` which end).
/// `dir` points AWAY from the shared point, into that run's own body — the same "away from the
/// joint" convention on both sides so the through-pair test below needs no special-casing.
struct BranchLeg {
  int runIndex = -1;
  bool atStart = false;
  ray3d::Vec3 dir;
  double availableLen = 0.0;
};

/// Every EXISTING run (not the draft being committed) whose start or end vertex sits exactly at \p pt.
/// A run whose SIDE is met there is \ref FindRunUnderEnd's.
void FindExistingRunLegsAt(const AppCommandState& st, const ray3d::Vec3& pt,
                           std::vector<BranchLeg>* legs) {
  constexpr double kCoincidentEps = 1e-6;
  for (size_t ri = 0; ri < st.drawing.cadPipeRuns.size(); ++ri) {
    const CadPipeRun& run = st.drawing.cadPipeRuns[ri];
    const size_t n = run.vertsXyz.size() / 3;
    if (n < 2)
      continue;
    const ray3d::Vec3 first{run.vertsXyz[0], run.vertsXyz[1], run.vertsXyz[2]};
    const ray3d::Vec3 second{run.vertsXyz[3], run.vertsXyz[4], run.vertsXyz[5]};
    if (ray3d::Length(ray3d::Sub(first, pt)) < kCoincidentEps) {
      const ray3d::Vec3 d = ray3d::Sub(second, first);
      const double len = ray3d::Length(d);
      if (len > 1e-9)
        legs->push_back(BranchLeg{static_cast<int>(ri), true, ray3d::Scale(d, 1.0 / len), len});
    }
    const ray3d::Vec3 last{run.vertsXyz[(n - 1) * 3 + 0], run.vertsXyz[(n - 1) * 3 + 1],
                           run.vertsXyz[(n - 1) * 3 + 2]};
    const ray3d::Vec3 secondLast{run.vertsXyz[(n - 2) * 3 + 0], run.vertsXyz[(n - 2) * 3 + 1],
                                 run.vertsXyz[(n - 2) * 3 + 2]};
    if (ray3d::Length(ray3d::Sub(last, pt)) < kCoincidentEps) {
      const ray3d::Vec3 d = ray3d::Sub(secondLast, last);
      const double len = ray3d::Length(d);
      if (len > 1e-9)
        legs->push_back(BranchLeg{static_cast<int>(ri), false, ray3d::Scale(d, 1.0 / len), len});
    }
  }
}

/// Which of \p def's three connections plays which role in a tee: EXACTLY one each of Inlet,
/// Outlet, Branch (`CadBlockConnectionRole`) — a part tagged `tee` with any other port makeup or
/// count cannot be auto-oriented. All three left null otherwise.
void PickTeePorts(const CadBlockDefinition& def, const CadBlockConnection** inlet,
                  const CadBlockConnection** outlet, const CadBlockConnection** branch) {
  *inlet = *outlet = *branch = nullptr;
  if (def.connections.size() != 3)
    return;
  const CadBlockConnection* in = nullptr;
  const CadBlockConnection* out = nullptr;
  const CadBlockConnection* br = nullptr;
  for (const CadBlockConnection& c : def.connections) {
    if (c.role == CadBlockConnectionRole::Inlet && !in) in = &c;
    else if (c.role == CadBlockConnectionRole::Outlet && !out) out = &c;
    else if (c.role == CadBlockConnectionRole::Branch && !br) br = &c;
  }
  if (in && out && br) {
    *inlet = in;
    *outlet = out;
    *branch = br;
  }
}

/// One planned tee insertion at a node where exactly three legs meet: two roughly opposite
/// (the through run) plus one branch. `legs`/`cutPoint` share an index — `legs[k]` is the leg
/// whose pipe now ends at `cutPoint[k]`.
struct PlannedTee {
  CadBlockXform xf;
  BranchLeg legs[3];
  ray3d::Vec3 cutPoint[3];
};

/// Turns and places tee \p def for three legs meeting at \p node, and works out where each pipe stops.
/// \p legs run through, through, branch.
///
/// The rotation is solved from the inlet and the BRANCH, never the outlet: a tee's inlet and outlet point
/// opposite ways, which leaves its roll undetermined. The outlet's position is then read off the part.
bool PlaceTee(const CadBlockDefinition& def, double scale, const BranchLeg (&legs)[3], const ray3d::Vec3& node,
              PlannedTee* out, std::string* why) {
  const CadBlockConnection* ports[3] = {nullptr, nullptr, nullptr};
  PickTeePorts(def, &ports[0], &ports[1], &ports[2]);
  if (!ports[0] || !ports[1] || !ports[2]) {
    *why = "\"" + def.name + "\" needs inlet+outlet+branch ports to join as a tee";
    return false;
  }
  CadBlockXform xf;
  xf.sx = xf.sy = xf.sz = scale;
  const ray3d::Vec3 aIn{ports[0]->nx, ports[0]->ny, ports[0]->nz};
  const ray3d::Vec3 aBranch{ports[2]->nx, ports[2]->ny, ports[2]->nz};
  if (!CadBlockOrientTwoPortFitting(aIn, aBranch, ray3d::Scale(legs[0].dir, -1.0), legs[2].dir, &xf)) {
    *why = "\"" + def.name + "\"'s inlet/branch ports are collinear";
    return false;
  }
  PortTakeout takeout[3];
  for (int k = 0; k < 3; ++k) {
    takeout[k] = TakeoutOf(*ports[k], scale);
    if (!takeout[k].Fits(legs[k].availableLen)) {
      *why = "\"" + def.name + "\" does not fit one of the three legs";
      return false;
    }
  }
  PinPort(*ports[0], ray3d::Add(node, ray3d::Scale(legs[0].dir, takeout[0].port)), &xf);
  out->xf = xf;
  for (int k = 0; k < 3; ++k) {
    out->legs[k] = legs[k];
    out->cutPoint[k] = PipeStop(xf, *ports[k], takeout[k], legs[k].dir);
  }
  return true;
}

/// The size of the pipe on \p leg; \p newSize is the draft's.
const std::string& LegSize(const AppCommandState& st, const BranchLeg& leg, const std::string& newSize) {
  return leg.runIndex < 0 ? newSize : st.drawing.cadPipeRuns[static_cast<size_t>(leg.runIndex)].nominalSize;
}

/// The catalogue's tee for a branch of \p branchSize off a pipe of \p runSize, or -1.
int FindTeeDef(AppCommandState& st, const std::string& runSize, const std::string& branchSize,
               CadPipePressureClass pressureClass, std::vector<std::string>& log) {
  std::string blockName;
  return CadPipeCatalogFind(st, {CadPipePartType::Tee, runSize, pressureClass, branchSize}, &blockName, log) ? CadBlockFindDef(st.drawing.blockDefs, blockName) : -1;
}

/// Plans a tee for exactly three legs meeting at \p node, of which two must run roughly straight through.
/// Returns false with the reason logged.
bool TryPlanBranchTee(AppCommandState& st, const std::vector<BranchLeg>& legs,
                      const ray3d::Vec3& node, const std::string& nominalSize,
                      CadPipePressureClass pressureClass, PlannedTee* out, std::string* outBlockName,
                      std::vector<std::string>& log) {
  if (legs.size() != 3)
    return false;

  int bestI = -1, bestJ = -1;
  double bestDot = 1.0;
  for (int i = 0; i < 3; ++i) {
    for (int j = i + 1; j < 3; ++j) {
      const double d = ray3d::Dot(legs[static_cast<size_t>(i)].dir, legs[static_cast<size_t>(j)].dir);
      if (d < bestDot) {
        bestDot = d;
        bestI = i;
        bestJ = j;
      }
    }
  }
  if (bestDot > -0.85) {
    log.push_back("PIPERUN - the three runs meeting here aren't roughly straight-through plus a "
                  "branch; no tee inserted here.");
    return false;
  }
  const BranchLeg ordered[3] = {legs[static_cast<size_t>(bestI)], legs[static_cast<size_t>(bestJ)],
                                legs[static_cast<size_t>(3 - bestI - bestJ)]};
  const std::string& runSize = LegSize(st, ordered[0], nominalSize);
  if (LegSize(st, ordered[1], nominalSize) != runSize) {
    log.push_back("PIPERUN - the two runs in line here are different sizes; no tee inserted here.");
    return false;
  }
  const int di = FindTeeDef(st, runSize, LegSize(st, ordered[2], nominalSize), pressureClass, log);
  if (di < 0)
    return false;
  const CadBlockDefinition& def = st.drawing.blockDefs[static_cast<size_t>(di)];
  std::string why;
  if (!PlaceTee(def, CadBlockInsertUnitsScale(st, def), ordered, node, out, &why)) {
    log.push_back("PIPERUN - " + why + "; no tee inserted here.");
    return false;
  }
  *outBlockName = def.name;
  return true;
}

/// Where a run is cut in two: what is left up to \ref before, and what starts again at \ref after.
struct RunCut {
  int run = -1;
  size_t segment = 0;
  ray3d::Vec3 before;
  ray3d::Vec3 after;
  std::string afterSize;  ///< the second piece's size when a reducer changes it, else empty
};

/// A resolved branch fitting, ready to apply: the new run's own cutback endpoint plus the EXISTING runs it
/// ties into. Two runs that end at a node each keep a new endpoint; one run met on its side is \ref cut, or
/// left whole under an olet.
struct BranchFitPlan {
  std::string blockName;
  CadBlockXform xf;
  bool isOlet = false;
  RunCut cut;
  int existingRunIdx[2] = {-1, -1};
  bool existingAtStart[2] = {false, false};
  ray3d::Vec3 existingCut[2];
  bool newRunAtStart = false;
  ray3d::Vec3 newRunCut;
};

/// Only a plain 3-way joint — this draft's endpoint plus EXACTLY two other existing runs' own
/// endpoints, already coincident at \p node — is in scope; a node with any other leg count (a
/// simple 2-run abutment, or 4+ legs which would want a cross) is left as-is and logged, deferred
/// to a later increment. Never mutates `st` or its entities.
bool TryPlanBranchAtNode(AppCommandState& st, const ray3d::Vec3& node, bool newRunAtStart,
                         const ray3d::Vec3& newRunDir, double newRunAvailable,
                         const std::string& nominalSize, CadPipePressureClass pressureClass,
                         BranchFitPlan* out, std::vector<std::string>& log) {
  std::vector<BranchLeg> existing;
  FindExistingRunLegsAt(st, node, &existing);
  if (existing.size() != 2)
    return false;
  std::vector<BranchLeg> legs = existing;
  legs.push_back(BranchLeg{-1, newRunAtStart, newRunDir, newRunAvailable});

  PlannedTee planned;
  if (!TryPlanBranchTee(st, legs, node, nominalSize, pressureClass, &planned, &out->blockName, log))
    return false;

  out->xf = planned.xf;
  int nExisting = 0;
  for (int k = 0; k < 3; ++k) {
    const BranchLeg& lg = planned.legs[static_cast<size_t>(k)];
    if (lg.runIndex < 0) {
      out->newRunAtStart = lg.atStart;
      out->newRunCut = planned.cutPoint[static_cast<size_t>(k)];
    } else {
      if (nExisting >= 2)
        return false;  // planned.legs didn't carry exactly one new (runIndex < 0) leg; refuse rather than overrun.
      out->existingRunIdx[nExisting] = lg.runIndex;
      out->existingAtStart[nExisting] = lg.atStart;
      out->existingCut[nExisting] = planned.cutPoint[static_cast<size_t>(k)];
      ++nExisting;
    }
  }
  return true;
}

/// Nearest point to \p pick on the polyline \p run, clamped to each segment (never extrapolated
/// past an endpoint). \return the owning segment index (`verts[i]`..`verts[i+1]`) and the point
/// itself; false if \p run has fewer than 2 vertices.
bool NearestPointOnPipeRun(const CadPipeRun& run, const ray3d::Vec3& pick, size_t* segIndex, ray3d::Vec3* out);

ray3d::Vec3 RunVertex(const CadPipeRun& run, size_t i) {
  return {run.vertsXyz[i * 3 + 0], run.vertsXyz[i * 3 + 1], run.vertsXyz[i * 3 + 2]};
}

/// A place along a run: the point on its centreline, the way the pipe heads there, and the room each side.
struct RunStation {
  size_t segment = 0;
  ray3d::Vec3 at;
  ray3d::Vec3 dir;
  double before = 0.0;
  double after = 0.0;
};

bool StationOnRun(const CadPipeRun& run, const ray3d::Vec3& pick, RunStation* out) {
  if (!NearestPointOnPipeRun(run, pick, &out->segment, &out->at))
    return false;
  const ray3d::Vec3 a = RunVertex(run, out->segment);
  const ray3d::Vec3 b = RunVertex(run, out->segment + 1);
  const double length = ray3d::Length(ray3d::Sub(b, a));
  if (!(length > 1e-9))
    return false;
  out->dir = ray3d::Scale(ray3d::Sub(b, a), 1.0 / length);
  out->before = ray3d::Length(ray3d::Sub(out->at, a));
  out->after = ray3d::Length(ray3d::Sub(b, out->at));
  return true;
}

/// What is left of \p run on each side of \p cut, or false when a side cannot be built as a pipe.
bool CutRun(const CadPipeRun& run, const RunCut& cut, CadPipeRun* first, CadPipeRun* second) {
  *first = run;
  *second = run;
  const auto split = static_cast<std::ptrdiff_t>((cut.segment + 1) * 3);
  first->vertsXyz.assign(run.vertsXyz.begin(), run.vertsXyz.begin() + split);
  first->vertsXyz.insert(first->vertsXyz.end(), {cut.before.x, cut.before.y, cut.before.z});
  second->vertsXyz = {cut.after.x, cut.after.y, cut.after.z};
  second->vertsXyz.insert(second->vertsXyz.end(), run.vertsXyz.begin() + split, run.vertsXyz.end());
  if (!cut.afterSize.empty()) {
    second->nominalSize = cut.afterSize;
    second->measuredOdIn = 0.0;  // they were the first size's
    second->bendRadiusFt = 0.0;
    if (!CadPipeStandardWallThicknessInches(cut.afterSize, &second->wallThicknessIn))
      return false;
  }
  std::vector<CadSolidPtr> preview;
  return CadBuildPipeRunSolids(*first, &preview) && CadBuildPipeRunSolids(*second, &preview);
}

/// Stores a cut run: the first piece keeps the run's index, and the second is the same line as it, on the same
/// layer, in the same colour (an override included, REQ-353) and in the same network.
void StoreCutRun(AppCommandState& st, int runIdx, CadPipeRun first, CadPipeRun second,
                 const EntityAttributes& secondAttrs) {
  st.drawing.cadPipeRuns[static_cast<size_t>(runIdx)] = std::move(first);
  st.drawing.cadPipeRuns.push_back(std::move(second));
  st.drawing.cadPipeRunAttrs.push_back(secondAttrs);
  const int secondIdx = static_cast<int>(st.drawing.cadPipeRuns.size()) - 1;
  for (CadPipingSystem& sys : st.drawing.cadPipingSystems) {
    if (std::find(sys.pipeRunIndices.begin(), sys.pipeRunIndices.end(), runIdx) != sys.pipeRunIndices.end()) {
      sys.pipeRunIndices.push_back(secondIdx);
      std::sort(sys.pipeRunIndices.begin(), sys.pipeRunIndices.end());
    }
  }
}

/// Sits olet \p def on the side of a run at \p on, facing \p branchDir. An olet's origin is on the pipe's
/// centreline, with the pipe along its X. False with \p why.
bool PlaceOlet(const CadBlockDefinition& def, double scale, const RunStation& on, const ray3d::Vec3& branchDir,
               CadBlockXform* xf, std::string* why) {
  if (def.connections.size() != 1) {
    *why = "\"" + def.name + "\" needs exactly one connection port, for its branch";
    return false;
  }
  const CadBlockConnection& c = def.connections.front();
  // How far the olet covers the pipe from its middle. An olet is round about its branch, so its corners
  // tell it; ComputeBounds would count more pipe than that, and drawing its edges is too slow for a preview.
  double reach = 0.0;
  for (const CadSolidPtr& solid : def.content.cadSolids) {
    if (!solid)
      continue;
    for (const brep::Vertex& v : solid->vertices) {
      const ray3d::Vec3 off = ray3d::Sub(v.p, {c.x, c.y, c.z});
      const ray3d::Vec3 fromBranch = ray3d::Cross(off, ray3d::Normalize({c.nx, c.ny, c.nz}));
      reach = std::max(reach, scale * std::max(std::fabs(v.p.x), ray3d::Length(fromBranch)));
    }
  }
  if (reach > std::min(on.before, on.after) + 1e-6) {
    *why = "\"" + def.name + "\" would hang past the end of the straight pipe here";
    return false;
  }
  xf->sx = xf->sy = xf->sz = scale;
  if (!CadBlockOrientTwoPortFitting({-1.0, 0.0, 0.0}, {c.nx, c.ny, c.nz}, on.dir, branchDir, xf)) {
    *why = "\"" + def.name + "\"'s port points along the pipe";
    return false;
  }
  xf->x = on.at.x;
  xf->y = on.at.y;
  xf->z = on.at.z;
  return true;
}

/// The existing run whose side the draft's end \p node lands on, square to its leg \p dir, or -1. The end may
/// be anywhere from the pipe's centreline out to its surface.
int FindRunUnderEnd(const AppCommandState& st, const ray3d::Vec3& node, const ray3d::Vec3& dir, RunStation* out) {
  constexpr double kSquareTolerance = 0.0175;  // the sine of one degree
  int found = -1;
  double best = std::numeric_limits<double>::infinity();
  for (size_t i = 0; i < st.drawing.cadPipeRuns.size(); ++i) {
    const CadPipeRun& run = st.drawing.cadPipeRuns[i];
    RunStation on;
    double od = 0.0;
    if (!CadPipeRunOdFeet(run, &od) || !StationOnRun(run, node, &on))
      continue;
    const ray3d::Vec3 off = ray3d::Sub(node, on.at);
    const double dist = ray3d::Length(off);
    const double beside = ray3d::Length(ray3d::Sub(off, ray3d::Scale(dir, ray3d::Dot(off, dir))));
    if (dist > 0.5 * od + 1e-6 || dist >= best || beside > 0.05 * od ||
        std::fabs(ray3d::Dot(dir, on.dir)) > kSquareTolerance)
      continue;
    best = dist;
    found = static_cast<int>(i);
    *out = on;
  }
  return found;
}

/// Plans the fitting for a draft that starts or ends on the side of an existing run: a tee, or an olet where no
/// tee is made for the two sizes or there is no room for one. Returns false when it lands on no run, or, with
/// the reason logged, when nothing fits.
bool TryPlanBranchOnSide(AppCommandState& st, const ray3d::Vec3& node, bool newRunAtStart, const ray3d::Vec3& dir,
                         double available, const std::string& nominalSize, CadPipePressureClass pressureClass,
                         BranchFitPlan* out, std::vector<std::string>& log) {
  RunStation on;
  const int met = FindRunUnderEnd(st, node, dir, &on);
  if (met < 0)
    return false;
  const std::string runSize = st.drawing.cadPipeRuns[static_cast<size_t>(met)].nominalSize;
  double runNps = 0.0, branchNps = 0.0;
  if (!CadParsePipeNominalSizeInches(runSize, &runNps) || !CadParsePipeNominalSizeInches(nominalSize, &branchNps))
    return false;
  if (branchNps > runNps) {
    log.push_back("PIPERUN - a " + nominalSize + " branch does not fit on " + runSize + " pipe; no fitting inserted here.");
    return false;
  }
  out->newRunAtStart = newRunAtStart;

  std::vector<std::string> quiet;  // what the catalogue lacks is only news when nothing fits at all
  std::string why = "the library has no tee or olet for " + nominalSize + " off " + runSize;
  const int tee = FindTeeDef(st, runSize, nominalSize, pressureClass, quiet);
  if (tee >= 0) {
    const CadBlockDefinition& def = st.drawing.blockDefs[static_cast<size_t>(tee)];
    const BranchLeg legs[3] = {{met, false, ray3d::Scale(on.dir, -1.0), on.before},
                               {met, true, on.dir, on.after},
                               {-1, newRunAtStart, dir, available}};
    PlannedTee planned;
    if (PlaceTee(def, CadBlockInsertUnitsScale(st, def), legs, on.at, &planned, &why)) {
      out->blockName = def.name;
      out->xf = planned.xf;
      out->cut = {met, on.segment, planned.cutPoint[0], planned.cutPoint[1], {}};
      out->newRunCut = planned.cutPoint[2];
      return true;
    }
  }
  std::string blockName;
  if (CadPipeCatalogFind(st, {CadPipePartType::Olet, runSize, pressureClass, nominalSize}, &blockName, quiet)) {
    const CadBlockDefinition& def =
        st.drawing.blockDefs[static_cast<size_t>(CadBlockFindDef(st.drawing.blockDefs, blockName))];
    const double scale = CadBlockInsertUnitsScale(st, def);
    if (PlaceOlet(def, scale, on, dir, &out->xf, &why)) {
      const PortTakeout takeout = TakeoutOf(def.connections.front(), scale);
      if (takeout.Fits(available)) {
        out->blockName = blockName;
        out->isOlet = true;
        out->newRunCut = PipeStop(out->xf, def.connections.front(), takeout, dir);
        return true;
      }
      why = "\"" + blockName + "\" is longer than this leg";
    }
  }
  log.push_back("PIPERUN - " + why + "; no fitting inserted here.");
  return false;
}

/// True when \p a and \p b would both change the run one of them meets on its side.
bool PlansShareRun(const BranchFitPlan& a, const BranchFitPlan& b) {
  const auto uses = [](const BranchFitPlan& p, int run) {
    return run >= 0 && (p.cut.run == run || p.existingRunIdx[0] == run || p.existingRunIdx[1] == run);
  };
  return uses(a, b.cut.run) || uses(b, a.cut.run);
}

/// Attempts a branch fitting at one endpoint of the draft (\p piece's front if \p atStart, else its
/// back). Validates the TWO EXISTING runs a match would cut back — using scratch copies, so a
/// refusal here leaves both `st` and \p piece untouched — before applying anything, the same
/// all-or-nothing reasoning `CommitPipeRunDraft`'s own piece-solid validation already uses. On
/// success, mutates \p piece's endpoint in place and appends the resolved plan to \p branchFits.
void TryApplyBranchAtEndpoint(AppCommandState& st, std::vector<ray3d::Vec3>& piece, bool atStart,
                              const std::string& nominalSize, CadPipePressureClass pressureClass,
                              std::vector<BranchFitPlan>& branchFits, std::vector<std::string>& log) {
  if (piece.size() < 2)
    return;
  const ray3d::Vec3 node = atStart ? piece.front() : piece.back();
  const ray3d::Vec3 neighbor = atStart ? piece[1] : piece[piece.size() - 2];
  const ray3d::Vec3 legVec = ray3d::Sub(neighbor, node);
  const double avail = ray3d::Length(legVec);
  if (avail < 1e-9 || !st.pipeRunAutoFittings)
    return;
  const ray3d::Vec3 dir = ray3d::Scale(legVec, 1.0 / avail);

  BranchFitPlan plan;
  std::vector<BranchLeg> ending;
  FindExistingRunLegsAt(st, node, &ending);
  const bool planned =
      ending.empty() ? TryPlanBranchOnSide(st, node, atStart, dir, avail, nominalSize, pressureClass, &plan, log)
                     : TryPlanBranchAtNode(st, node, atStart, dir, avail, nominalSize, pressureClass, &plan, log);
  if (!planned)
    return;
  for (const BranchFitPlan& other : branchFits) {
    if (PlansShareRun(plan, other)) {
      log.push_back("PIPERUN - both ends of this run meet the same pipe; no fitting inserted at the second.");
      return;
    }
  }

  if (plan.cut.run >= 0) {
    CadPipeRun first, second;
    if (!CutRun(st.drawing.cadPipeRuns[static_cast<size_t>(plan.cut.run)], plan.cut, &first, &second)) {
      log.push_back("PIPERUN - inserting \"" + plan.blockName +
                    "\" here would leave an existing run without a valid pipe solid; no tee inserted here.");
      return;
    }
  }
  for (int k = 0; k < 2 && plan.existingRunIdx[k] >= 0; ++k) {
    CadPipeRun scratch = st.drawing.cadPipeRuns[static_cast<size_t>(plan.existingRunIdx[k])];
    const size_t n = scratch.vertsXyz.size() / 3;
    const size_t vi = plan.existingAtStart[k] ? 0 : (n - 1);
    scratch.vertsXyz[vi * 3 + 0] = plan.existingCut[k].x;
    scratch.vertsXyz[vi * 3 + 1] = plan.existingCut[k].y;
    scratch.vertsXyz[vi * 3 + 2] = plan.existingCut[k].z;
    std::vector<CadSolidPtr> preview;
    if (!CadBuildPipeRunSolids(scratch, &preview)) {
      log.push_back("PIPERUN - inserting \"" + plan.blockName +
                    "\" here would leave an existing run without a valid pipe solid; no tee "
                    "inserted here.");
      return;
    }
  }

  if (atStart)
    piece.front() = plan.newRunCut;
  else
    piece.back() = plan.newRunCut;
  branchFits.push_back(std::move(plan));
}

/// Attributes for a new part of run \p runIdx: its layer and colour, not the current ones.
EntityAttributes LineAttrsOf(AppCommandState& st, int runIdx) {
  const auto i = static_cast<size_t>(runIdx);
  return DuplicatedEntityAttrs(i < st.drawing.cadPipeRunAttrs.size()
                                   ? st.drawing.cadPipeRunAttrs[i]
                                   : MakeNewPipeRunAttrs(st, st.drawing.cadPipeRuns[i].nominalSize));
}

/// Store the run built from the path so far and end the command. Auto-inserts an elbow fitting
/// (issue #486 increment B5) at every bend where a catalog match exists — see
/// `PlanPipeRunAutoFittings` — splitting the single path into multiple straight/smooth-filleted
/// `CadPipeRun` pieces around each inserted elbow; a run with no qualifying bend collapses back to
/// exactly the pre-B5 single-run behavior. Also auto-inserts a tee (issue #486 increment B6) at
/// either endpoint of the draft when it lands exactly on two OTHER existing runs' own endpoints —
/// see `TryApplyBranchAtEndpoint` — or a tee or olet where it lands on the SIDE of one. Deliberately
/// out of scope, by name: a cross (4+ legs at one node), and vertical-riser/offset-transition fittings — those are already
/// ordinary 90/45 BENDS on one run's own path and were delivered by B5, since its bend detection
/// is fully 3D and not limited to a horizontal plane.
/// Drop the provisional in-progress pipe run, if one is standing (see \ref SyncLivePipeRun).
///
/// Only ever the LAST element, which is what it always is: it is appended when the second point
/// lands and nothing else appends a run while PIPERUN owns the command. Erasing from the middle
/// would renumber every later run, and architecture invariant §11.9 is explicit that an index is not
/// a name — so this refuses rather than renumbering, leaving a stray provisional run the user can
/// delete instead of silently corrupting references to other runs.
void RemoveLivePipeRun(AppCommandState& st) {
  auto* ps = st.sessionAs<stepengine::PipeRunSession>();
  if (!ps)
    return;
  const int idx = ps->liveIndex;
  ps->liveIndex = -1;
  if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.cadPipeRuns.size())
    return;
  if (static_cast<size_t>(idx) + 1 != st.drawing.cadPipeRuns.size())
    return;
  st.drawing.cadPipeRuns.pop_back();
  if (!st.drawing.cadPipeRunAttrs.empty())
    st.drawing.cadPipeRunAttrs.pop_back();
  BumpCadGpuCache(st);
}

void SyncLivePipeRun(AppCommandState& st) {
  auto* ps = st.sessionAs<stepengine::PipeRunSession>();
  if (!ps)
    return;
  const bool haveSegment = ps->draftVerts.size() >= 6;
  if (!haveSegment) {
    RemoveLivePipeRun(st);
    return;
  }
  CadPipeRun run;
  run.vertsXyz = ps->draftVerts;
  run.nominalSize = st.pipeRunNominalSize;
  run.wallThicknessIn = st.pipeRunWallThicknessIn;
  run.pressureClassTag = st.pipeRunPressureClassTag;

  if (ps->liveIndex >= 0 && static_cast<size_t>(ps->liveIndex) < st.drawing.cadPipeRuns.size()) {
    st.drawing.cadPipeRuns[static_cast<size_t>(ps->liveIndex)] = std::move(run);
  } else {
    st.drawing.cadPipeRuns.push_back(std::move(run));
    st.drawing.cadPipeRunAttrs.push_back(MakeNewEntityAttrs(st));
    ps->liveIndex = static_cast<int>(st.drawing.cadPipeRuns.size()) - 1;
  }
  BumpCadGpuCache(st);
}

void CommitPipeRunDraft(AppCommandState& st, std::vector<std::string>& log) {
  auto* ps = st.sessionAs<stepengine::PipeRunSession>();
  if (!ps || ps->draftVerts.size() < 6) {
    log.push_back("PIPERUN - a run needs at least two points; Esc cancels.");
    return;
  }

  RemoveLivePipeRun(st);

  TrialBlockDefs trial(st);
  const CadPipePressureClass pressureClass = ParseCadPipePressureClass(st.pipeRunPressureClassTag);
  std::vector<std::vector<ray3d::Vec3>> pieces;
  std::vector<PlannedElbow> elbows;
  PlanPipeRunAutoFittings(st, ps->draftVerts, st.pipeRunNominalSize, pressureClass, &pieces,
                          &elbows, log);

  std::vector<BranchFitPlan> branchFits;
  TryApplyBranchAtEndpoint(st, pieces.front(), /*atStart=*/true, st.pipeRunNominalSize,
                           pressureClass, branchFits, log);
  TryApplyBranchAtEndpoint(st, pieces.back(), /*atStart=*/false, st.pipeRunNominalSize,
                           pressureClass, branchFits, log);

  std::vector<CadPipeRun> pieceRuns(pieces.size());
  for (size_t p = 0; p < pieces.size(); ++p) {
    CadPipeRun& run = pieceRuns[p];
    run.vertsXyz.reserve(pieces[p].size() * 3);
    for (const ray3d::Vec3& pt : pieces[p]) {
      run.vertsXyz.push_back(pt.x);
      run.vertsXyz.push_back(pt.y);
      run.vertsXyz.push_back(pt.z);
    }
    run.nominalSize = st.pipeRunNominalSize;
    run.wallThicknessIn = st.pipeRunWallThicknessIn;
    run.pressureClassTag = st.pipeRunPressureClassTag;
    std::vector<CadSolidPtr> preview;
    if (!CadBuildPipeRunSolids(run, &preview)) {
      log.push_back("PIPERUN - could not build a pipe solid — a corner may be too tight for this "
                    "size's fillet radius. U to remove the last point, or Esc to cancel.");
      return;
    }
  }

  std::vector<std::string> placed;
  for (const PlannedElbow& e : elbows)
    placed.push_back(e.blockName);
  for (const BranchFitPlan& bf : branchFits)
    placed.push_back(bf.blockName);
  trial.PushUndoAndKeep("Create Pipe Run", placed);
  for (const BranchFitPlan& bf : branchFits) {
    if (bf.cut.run >= 0) {
      CadPipeRun first, second;
      (void)CutRun(st.drawing.cadPipeRuns[static_cast<size_t>(bf.cut.run)], bf.cut, &first, &second);  // checked above
      StoreCutRun(st, bf.cut.run, std::move(first), std::move(second), LineAttrsOf(st, bf.cut.run));
    }
    for (int k = 0; k < 2 && bf.existingRunIdx[k] >= 0; ++k) {
      CadPipeRun& run = st.drawing.cadPipeRuns[static_cast<size_t>(bf.existingRunIdx[k])];
      const size_t n = run.vertsXyz.size() / 3;
      const size_t vi = bf.existingAtStart[k] ? 0 : (n - 1);
      run.vertsXyz[vi * 3 + 0] = bf.existingCut[k].x;
      run.vertsXyz[vi * 3 + 1] = bf.existingCut[k].y;
      run.vertsXyz[vi * 3 + 2] = bf.existingCut[k].z;
    }
  }
  const EntityAttributes lineAttrs = MakeNewPipeRunAttrs(st, st.pipeRunNominalSize);
  size_t elbowIx = 0;
  size_t totalVerts = 0;
  for (size_t p = 0; p < pieceRuns.size(); ++p) {
    totalVerts += pieceRuns[p].vertsXyz.size() / 3;
    st.drawing.cadPipeRuns.push_back(std::move(pieceRuns[p]));
    st.drawing.cadPipeRunAttrs.push_back(lineAttrs);
    if (elbowIx < elbows.size()) {
      const PlannedElbow& e = elbows[elbowIx++];
      CadBlockPlaceInsertNoUndo(st, e.blockName, e.xf, log, &lineAttrs);
    }
  }
  for (const BranchFitPlan& bf : branchFits)
    CadBlockPlaceInsertNoUndo(st, bf.blockName, bf.xf, log, &lineAttrs);
  BumpCadGpuCache(st);
  if (elbows.empty() && branchFits.empty()) {
    log.push_back("PIPERUN - run created: " + std::to_string(totalVerts) + " point(s).");
  } else {
    std::string msg = "PIPERUN - run created: " + std::to_string(pieceRuns.size()) + " segment(s)";
    if (!elbows.empty())
      msg += ", " + std::to_string(elbows.size()) + " elbow fitting(s)";
    const auto olets = std::count_if(branchFits.begin(), branchFits.end(),
                                     [](const BranchFitPlan& bf) { return bf.isOlet; });
    if (const auto tees = static_cast<std::ptrdiff_t>(branchFits.size()) - olets; tees > 0)
      msg += ", " + std::to_string(tees) + " tee fitting(s)";
    if (olets > 0)
      msg += ", " + std::to_string(olets) + " olet(s)";
    log.push_back(msg + " inserted.");
  }
  CancelPipeRunCommand(st);
  stepengine::EndSession(st);
}

void AddPipeRunPoint(AppCommandState& st, const ray3d::Vec3& pt, std::vector<std::string>& log) {
  auto* ps = st.sessionAs<stepengine::PipeRunSession>();
  if (!ps)
    return;
  using PRP = stepengine::PipeRunPhase;
  if (ps->phase == PRP::WaitFirstPoint) {
    ps->draftVerts = {pt.x, pt.y, pt.z};
    ps->phase = PRP::WaitNextPoint;
    log.push_back(CadPipeRunPromptText(st));
    return;
  }
  const size_t n = ps->draftVerts.size();
  if (n >= 3) {
    const double lx = ps->draftVerts[n - 3];
    const double ly = ps->draftVerts[n - 2];
    const double lz = ps->draftVerts[n - 1];
    if (std::fabs(pt.x - lx) < 1e-9 && std::fabs(pt.y - ly) < 1e-9 && std::fabs(pt.z - lz) < 1e-9) {
      log.push_back("PIPERUN - that is the same point as the last one.");
      return;
    }
  }
  CadPipeRun next;
  next.vertsXyz = ps->draftVerts;
  next.vertsXyz.insert(next.vertsXyz.end(), {pt.x, pt.y, pt.z});
  next.nominalSize = st.pipeRunNominalSize;
  next.wallThicknessIn = st.pipeRunWallThicknessIn;
  std::vector<CadSolidPtr> preview;
  if (n >= 6 && !CadBuildPipeRunSolids(next, &preview)) {
    log.push_back("PIPERUN - the pipe cannot turn there: the corner is too sharp or the leg too short for " +
                  st.pipeRunNominalSize + ". Pick another point.");
    return;
  }
  ps->draftVerts = std::move(next.vertsXyz);
  ++st.pipeRunPerf.clicks;
  SyncLivePipeRun(st);
  log.push_back(CadPipeRunPromptText(st));
}

} // namespace

bool CadPipeRunFinishForHandoff(AppCommandState& st, std::vector<std::string>& log) {
  auto* ps = st.sessionAs<stepengine::PipeRunSession>();
  if (!ps)
    return false;
  if (ps->draftVerts.size() >= 6) {
    CommitPipeRunDraft(st, log);
    return true;
  }
  CancelPipeRunCommand(st);
  stepengine::EndSession(st);
  log.push_back("PIPERUN - ended (a run needs at least two points).");
  return true;
}

void StartPipeRunCommand(AppCommandState& st, std::vector<std::string>& log) {
  stepengine::BeginSession(st, std::make_unique<stepengine::PipeRunSession>(), false);
  st.pipeRunWallThicknessIn = 0.0;
  st.pipeRunPerf.Reset();
  CadPipePaletteSetOpen(st, true, log);
  log.push_back(CadPipeRunPromptText(st));
}

void ChoosePipeRunNominalSize(AppCommandState& st, const std::string& size) {
  st.pipeRunNominalSize = size;
  st.pipeRunPressureClassTag.clear();
}

void StartPipeRunAtCurrentSize(AppCommandState& st, std::vector<std::string>& log) {
  auto sess = std::make_unique<stepengine::PipeRunSession>();
  auto* ps = sess.get();
  stepengine::BeginSession(st, std::move(sess), false);
  st.pipeRunWallThicknessIn = 0.0;
  st.pipeRunPerf.Reset();
  CadPipePaletteSetOpen(st, true, log);
  double wallIn = 0.0;
  if (CadPipeStandardWallThicknessInches(st.pipeRunNominalSize, &wallIn)) {
    st.pipeRunWallThicknessIn = wallIn;
    ps->phase = stepengine::PipeRunPhase::WaitFirstPoint;
  }
  log.push_back(CadPipeRunPromptText(st));
}

bool HandlePipeRunTextInput(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log) {
  auto* ps = st.sessionAs<stepengine::PipeRunSession>();
  if (!ps)
    return false;
  using PRP = stepengine::PipeRunPhase;
  const std::string line = StringUtil::trimCopy(lineIn);

  if (ps->phase == PRP::WaitNominalSize) {
    if (line.empty()) {
      if (st.pipeRunNominalSize.empty()) {
        log.push_back("PIPERUN - a nominal size is required, e.g. 4in.");
        return true;
      }
      ps->phase = PRP::WaitWallThickness;
      log.push_back(CadPipeRunPromptText(st));
      return true;
    }
    std::istringstream iss(line);
    std::string sizeTok;
    std::string classTok;
    std::string wallTok;  // optional: `4in CS150 0.237`, `4in SCH40`
    iss >> sizeTok >> classTok;
    if (StringUtil::toLowerAsciiCopy(classTok) == "in") {  // `4 in CS150`
      classTok.clear();
      iss >> classTok;
    }
    for (char& c : classTok)
      c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (classTok == "SCH40" || (classTok.find('.') != std::string::npos)) {  // a wall with no class
      wallTok = classTok;
      classTok.clear();
    } else {
      iss >> wallTok;
    }
    sizeTok = NormalizeTypedPipeSize(sizeTok);
    double odFeet = 0.0;
    if (!CadPipeNominalOdFeet(sizeTok, &odFeet)) {
      log.push_back("PIPERUN - unknown nominal size \"" + sizeTok +
                    "\". Known NPS sizes: " + CadPipeKnownNominalSizesText() + ".");
      return true;
    }
    std::string classTag;
    if (!classTok.empty()) {
      const CadPipePressureClass pc = ParseCadPipePressureClass(classTok);
      if (pc == CadPipePressureClass::None) {
        log.push_back("PIPERUN - unknown pressure class \"" + classTok + "\". Use CS150 or CS300.");
        return true;
      }
      classTag = std::string(CadPipePressureClassTag(pc));
    }
    st.pipeRunNominalSize = sizeTok;
    st.pipeRunPressureClassTag = classTag;
    ps->phase = PRP::WaitWallThickness;
    if (!wallTok.empty())
      return HandlePipeRunTextInput(wallTok, st, log);
    log.push_back(CadPipeRunPromptText(st));
    return true;
  }

  if (ps->phase == PRP::WaitWallThickness) {
    double odFeet = 0.0;
    if (!CadPipeNominalOdFeet(st.pipeRunNominalSize, &odFeet)) {
      ps->phase = PRP::WaitNominalSize;
      log.push_back("PIPERUN - nominal size is not set; type one first, e.g. 4in.");
      return true;
    }
    const double odIn = odFeet * 12.0;
    double wallIn = 0.0;
    if (line.empty() || StringUtil::toLowerAsciiCopy(line) == "sch40") {
      if (!CadPipeStandardWallThicknessInches(st.pipeRunNominalSize, &wallIn)) {
        log.push_back("PIPERUN - no standard wall is known for " + st.pipeRunNominalSize +
                      "; type a wall thickness in inches.");
        return true;
      }
    } else {
      char* end = nullptr;
      wallIn = std::strtod(line.c_str(), &end);
      if (!end || *end != '\0' || !std::isfinite(wallIn) || !(wallIn > 0.0)) {
        log.push_back("PIPERUN - wall thickness must be a positive number of inches, e.g. 0.237.");
        return true;
      }
    }
    if (!(wallIn < odIn * 0.5)) {
      char msg[192];
      PrintRounded(msg, sizeof(msg),
                    "PIPERUN - a %.3fin wall leaves no bore in %s pipe (OD %.3fin); it must be under "
                    "%.3fin.",
                    wallIn, st.pipeRunNominalSize.c_str(), odIn, odIn * 0.5);
      log.push_back(msg);
      return true;
    }
    st.pipeRunWallThicknessIn = wallIn;
    ps->phase = PRP::WaitFirstPoint;
    log.push_back(CadPipeRunPromptText(st));
    return true;
  }

  if (line.empty()) {
    if (ps->phase == PRP::WaitFirstPoint) {
      log.push_back("PIPERUN canceled — no points picked.");
      CancelPipeRunCommand(st);
      stepengine::EndSession(st);
      return true;
    }
    CommitPipeRunDraft(st, log);
    return true;
  }

  const std::string low = StringUtil::toLowerAsciiCopy(line);
  if (low == "end") {
    if (ps->phase != PRP::WaitNextPoint)
      log.push_back("PIPERUN END - need at least one segment after the start point.");
    else
      CommitPipeRunDraft(st, log);
    return true;
  }
  if (low == "u" || low == "undo") {
    if (ps->phase != PRP::WaitNextPoint || ps->draftVerts.size() < 6) {
      log.push_back("PIPERUN - nothing to undo yet.");
      return true;
    }
    ps->draftVerts.resize(ps->draftVerts.size() - 3);
    SyncLivePipeRun(st);
    log.push_back(CadPipeRunPromptText(st));
    return true;
  }
  if (low == "f" || low == "fittings") {
    st.pipeRunAutoFittings = !st.pipeRunAutoFittings;
    log.push_back(st.pipeRunAutoFittings ? "PIPERUN - automatic elbows, tees and olets ON."
                                         : "PIPERUN - automatic elbows, tees and olets OFF.");
    log.push_back(CadPipeRunPromptText(st));
    return true;
  }
  if (low == "compass") {
    st.pipeRunCompassOn = !st.pipeRunCompassOn;
    log.push_back(st.pipeRunCompassOn ? "PIPERUN - compass ON." : "PIPERUN - compass OFF.");
    log.push_back(CadPipeRunPromptText(st));
    return true;
  }

  if (ps->phase == PRP::WaitNextPoint && ps->draftVerts.size() >= 3) {
    const size_t last = ps->draftVerts.size() - 3;
    const ray3d::Vec3 from{ps->draftVerts[last], ps->draftVerts[last + 1], ps->draftVerts[last + 2]};
    if (line.find('<') != std::string::npos) {
      ray3d::Vec3 polar{};
      if (ParsePipeRunPolar(st, line, from, &polar))
        AddPipeRunPoint(st, polar, log);
      else
        log.push_back("PIPERUN — could not read the point. Use distance<bearing, with the bearing in degrees.");
      return true;
    }
    double dist = 0.0;
    if (CadParseLinear(st, line, &dist) && dist > 0.0) {
      const size_t n = ps->draftVerts.size();
      const double lastX = ps->draftVerts[n - 3];
      const double lastY = ps->draftVerts[n - 2];
      const double lastZ = ps->draftVerts[n - 1];
      // Prefer a live object-snap point over the raw cursor (document-local, like the draft verts).
      double wx = st.viewportSnapPickValid ? static_cast<double>(st.viewportSnapPickLocalX) : static_cast<double>(st.uiCursorWorldX - st.drawing.worldDocumentOriginX);
      double wy = st.viewportSnapPickValid ? static_cast<double>(st.viewportSnapPickLocalY) : static_cast<double>(st.uiCursorWorldY - st.drawing.worldDocumentOriginY);
      double wz = lastZ;
      const double targetZ = CadCommitElevation(st);
      // A live object snap sets the direction exactly, as it does for a click; only a free cursor
      // is locked to the compass.
      if (st.viewportSnapPickValid || !st.pipeRunCompassOn)
        wz = targetZ;
      else
        ApplyPipeRunCompassFromAnchor(st, lastX, lastY, &wx, &wy, /*compass=*/true, lastZ, targetZ, &wz);
      const double dx = static_cast<double>(wx) - lastX;
      const double dy = static_cast<double>(wy) - lastY;
      const double dz = static_cast<double>(wz) - lastZ;
      const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
      if (len > 1e-9) {
        const double ux = dx / len;
        const double uy = dy / len;
        const double uz = dz / len;
        const ray3d::Vec3 pt{lastX + ux * dist, lastY + uy * dist, lastZ + uz * dist};
        AddPipeRunPoint(st, pt, log);
        return true;
      }
    }
  }

  ray3d::Vec3 pt{};
  ray3d::Vec3 lastVertex{};
  const bool haveLast = ps->phase == PRP::WaitNextPoint && ps->draftVerts.size() >= 3;
  if (haveLast) {
    const size_t n = ps->draftVerts.size();
    lastVertex = {ps->draftVerts[n - 3], ps->draftVerts[n - 2], ps->draftVerts[n - 1]};
  }
  if (!ParseSolidBasePoint(st, line, &pt, log, "PIPERUN", haveLast ? &lastVertex : nullptr, /*zInUcs=*/true))
    return true;
  AddPipeRunPoint(st, pt, log);
  return true;
}

std::optional<ray3d::Plane> CadPipeRunCompassPlane(const AppCommandState& st) {
  const auto* run = st.sessionAs<stepengine::PipeRunSession>();
  if (!run || !st.pipeRunCompassOn || run->phase != stepengine::PipeRunPhase::WaitNextPoint ||
      run->draftVerts.size() < 3)
    return std::nullopt;
  const double* last = run->draftVerts.data() + run->draftVerts.size() - 3;
  ray3d::Plane plane = CadActiveWorkPlane(st);
  plane.point = {last[0], last[1], last[2]};
  return plane;
}

void SubmitPipeRunViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log) {
  auto* ps = st.sessionAs<stepengine::PipeRunSession>();
  if (!ps)
    return;
  using PRP = stepengine::PipeRunPhase;
  if (ps->phase == PRP::WaitNominalSize) {
    log.push_back("PIPERUN - type a nominal size first (e.g. 4in), optionally followed by a "
                  "pressure class.");
    return;
  }
  if (ps->phase == PRP::WaitWallThickness) {
    log.push_back("PIPERUN - answer the wall thickness first (Enter takes the standard schedule-40 "
                  "wall for this size).");
    return;
  }
  const size_t n = ps->draftVerts.size();
  double wz = CadCommitElevation(st);
  if (ps->phase == PRP::WaitNextPoint && n >= 3 && !st.viewportSnapPickValid) {
    const double lastX = ps->draftVerts[n - 3];
    const double lastY = ps->draftVerts[n - 2];
    const double lastZ = ps->draftVerts[n - 1];
    const double targetZ = wz;
    ApplyPipeRunCompassFromAnchor(st, lastX, lastY, &wx, &wy, /*compass=*/true, lastZ, targetZ, &wz);
  }
  const ray3d::Vec3 pt{static_cast<double>(wx), static_cast<double>(wy), static_cast<double>(wz)};
  AddPipeRunPoint(st, pt, log);
}

// ---------------------------------------------------------------------------------------------
// PIPESYS (issue #486 increment B3 / REQ-345) — named piping networks. Purely text-driven, no
// viewport interaction and no `AppCommandState::Kind` of its own: a network is metadata grouping
// existing `cadPipeRuns` (already routed by PIPERUN), not a thing you route, so every operation
// takes exactly the same "bare verb reports, verb + args sets" one-shot shape `SOLIDLIST`/`ISOLINES`
// already use, rather than a multi-turn prompt state machine.
// ---------------------------------------------------------------------------------------------

namespace {

/// Finds a network by name (case-sensitive — names are user-chosen labels, not identifiers with a
/// canonical case). Returns -1 if none matches.
int FindPipingSystemByName(const AppCommandState& st, const std::string& name) {
  for (size_t i = 0; i < st.drawing.cadPipingSystems.size(); ++i) {
    if (st.drawing.cadPipingSystems[i].name == name)
      return static_cast<int>(i);
  }
  return -1;
}

/// Every selected pipe run's index, sorted ascending and de-duplicated — the order `PIPESYS ADD`/
/// `REMOVE` report and store in, matching `CadPipingSystem::pipeRunIndices`'s own stated invariant.
std::vector<int> SelectedPipeRunIndices(const AppCommandState& st) {
  std::set<int> ix;
  const size_t n = st.drawing.cadPipeRuns.size();
  for (const SelectedEntity& e : st.selection) {
    if (e.type == SelectedEntity::Type::PipeRun && e.index >= 0 && static_cast<size_t>(e.index) < n)
      ix.insert(e.index);
  }
  return std::vector<int>(ix.begin(), ix.end());
}

} // namespace

void HandlePipingSystemCommand(const std::string& args, AppCommandState& st, std::vector<std::string>& log) {
  std::istringstream iss(args);
  std::string verb;
  iss >> verb;
  for (char& c : verb) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

  const auto listAll = [&]() {
    if (st.drawing.cadPipingSystems.empty()) {
      log.push_back("PIPESYS - no piping networks defined. Usage: PIPESYS NEW <name>.");
      return;
    }
    for (const CadPipingSystem& sys : st.drawing.cadPipingSystems) {
      log.push_back("PIPESYS - \"" + sys.name + "\": " + std::to_string(sys.pipeRunIndices.size()) +
                    " run(s).");
    }
  };

  if (verb.empty() || verb == "list") {
    listAll();
    return;
  }

  if (verb == "new") {
    std::string name;
    std::getline(iss, name);
    name = StringUtil::trimCopy(name);
    if (name.empty()) {
      log.push_back("PIPESYS NEW - a network needs a name.");
      return;
    }
    if (FindPipingSystemByName(st, name) >= 0) {
      log.push_back("PIPESYS NEW - a network named \"" + name + "\" already exists.");
      return;
    }
    PushUndoSnapshot(st, "Create Piping Network");
    CadPipingSystem sys;
    sys.name = name;
    st.drawing.cadPipingSystems.push_back(std::move(sys));
    log.push_back("PIPESYS - network \"" + name + "\" created.");
    return;
  }

  if (verb == "add" || verb == "remove") {
    std::string name;
    std::getline(iss, name);
    name = StringUtil::trimCopy(name);
    if (name.empty()) {
      log.push_back("PIPESYS " + verb + " - name the network to " + verb + " to, e.g. PIPESYS " + verb +
                    " Cooling Loop 1.");
      return;
    }
    const int sysIx = FindPipingSystemByName(st, name);
    if (sysIx < 0) {
      log.push_back("PIPESYS " + verb + " - no network named \"" + name + "\". PIPESYS NEW " + name +
                    " first, or PIPESYS LIST to see what exists.");
      return;
    }
    const std::vector<int> picked = SelectedPipeRunIndices(st);
    if (picked.empty()) {
      log.push_back("PIPESYS " + verb + " - select one or more pipe runs first.");
      return;
    }
    PushUndoSnapshot(st, verb == "add" ? "Add To Piping Network" : "Remove From Piping Network");
    CadPipingSystem& target = st.drawing.cadPipingSystems[static_cast<size_t>(sysIx)];
    if (verb == "add") {
      // A run belongs to at most one network (CadPipingSystem's own doc comment) — drop it from
      // whichever network already holds it before it joins this one, rather than refusing or
      // silently duplicating the reference.
      for (CadPipingSystem& other : st.drawing.cadPipingSystems) {
        for (int idx : picked) {
          auto& runs = other.pipeRunIndices;
          runs.erase(std::remove(runs.begin(), runs.end(), idx), runs.end());
        }
      }
      for (int idx : picked)
        target.pipeRunIndices.push_back(idx);
      std::sort(target.pipeRunIndices.begin(), target.pipeRunIndices.end());
      target.pipeRunIndices.erase(std::unique(target.pipeRunIndices.begin(), target.pipeRunIndices.end()),
                                  target.pipeRunIndices.end());
    } else {
      for (int idx : picked) {
        auto& runs = target.pipeRunIndices;
        runs.erase(std::remove(runs.begin(), runs.end(), idx), runs.end());
      }
    }
    log.push_back("PIPESYS - " + std::to_string(picked.size()) + " run(s) " +
                  (verb == "add" ? "added to " : "removed from ") + "\"" + name + "\".");
    return;
  }

  if (verb == "rename") {
    // Names may contain spaces on both sides of the split, so a single-token old-name read
    // (`iss >> oldName`) would truncate "Loop A" to just "Loop". Instead, match the REST of the
    // line against every existing network's name as a prefix, and take the LONGEST match — the
    // same greedy-longest-prefix trick avoids ambiguity between "Loop A" and "Loop A Extra" both
    // being valid prefixes of the typed line.
    std::string rest;
    std::getline(iss, rest);
    rest = StringUtil::trimCopy(rest);
    int sysIx = -1;
    size_t oldNameLen = 0;
    for (size_t i = 0; i < st.drawing.cadPipingSystems.size(); ++i) {
      const std::string& candidate = st.drawing.cadPipingSystems[i].name;
      if (rest.size() > candidate.size() && rest.compare(0, candidate.size(), candidate) == 0 &&
          rest[candidate.size()] == ' ' && candidate.size() > oldNameLen) {
        sysIx = static_cast<int>(i);
        oldNameLen = candidate.size();
      }
    }
    if (sysIx < 0) {
      log.push_back("PIPESYS RENAME - usage: PIPESYS RENAME <old name> <new name>; "
                    "<old name> must exactly match an existing network.");
      return;
    }
    const std::string oldName = st.drawing.cadPipingSystems[static_cast<size_t>(sysIx)].name;
    std::string newName = StringUtil::trimCopy(rest.substr(oldNameLen));
    if (newName.empty()) {
      log.push_back("PIPESYS RENAME - a new name is required.");
      return;
    }
    if (FindPipingSystemByName(st, newName) >= 0) {
      log.push_back("PIPESYS RENAME - a network named \"" + newName + "\" already exists.");
      return;
    }
    PushUndoSnapshot(st, "Rename Piping Network");
    st.drawing.cadPipingSystems[static_cast<size_t>(sysIx)].name = newName;
    log.push_back("PIPESYS - \"" + oldName + "\" renamed to \"" + newName + "\".");
    return;
  }

  if (verb == "delete") {
    std::string name;
    std::getline(iss, name);
    name = StringUtil::trimCopy(name);
    const int sysIx = FindPipingSystemByName(st, name);
    if (sysIx < 0) {
      log.push_back("PIPESYS DELETE - no network named \"" + name + "\".");
      return;
    }
    PushUndoSnapshot(st, "Delete Piping Network");
    // Deleting a NETWORK never deletes its pipe runs — they simply become unassigned, the same
    // "container owns no geometry" split CadPipingSystem's own doc comment states.
    st.drawing.cadPipingSystems.erase(st.drawing.cadPipingSystems.begin() + sysIx);
    log.push_back("PIPESYS - network \"" + name + "\" deleted (its pipe runs are unaffected).");
    return;
  }

  log.push_back("PIPESYS - unknown option \"" + verb +
                "\". Use NEW, ADD, REMOVE, RENAME, DELETE or LIST.");
}

// ---------------------------------------------------------------------------------------------
// PIPEFIT (issue #486 increment B7 / REQ-345) — manual fitting placement on an already-routed run.
// Unlike B5/B6 (automatic, triggered at PIPERUN commit time), this is a user-directed splice into
// an EXISTING CadPipeRun: pick the run (via ordinary selection, like PIPESYS ADD), name a part
// type, then pick a station point anywhere along the run's own path.
// ---------------------------------------------------------------------------------------------

namespace {

bool NearestPointOnPipeRun(const CadPipeRun& run, const ray3d::Vec3& pick, size_t* segIndex,
                           ray3d::Vec3* out) {
  const size_t n = run.vertsXyz.size() / 3;
  if (n < 2)
    return false;
  double bestDist = std::numeric_limits<double>::infinity();
  for (size_t i = 0; i + 1 < n; ++i) {
    const ray3d::Vec3 a{run.vertsXyz[i * 3 + 0], run.vertsXyz[i * 3 + 1], run.vertsXyz[i * 3 + 2]};
    const ray3d::Vec3 b{run.vertsXyz[(i + 1) * 3 + 0], run.vertsXyz[(i + 1) * 3 + 1],
                        run.vertsXyz[(i + 1) * 3 + 2]};
    const ray3d::Vec3 ab = ray3d::Sub(b, a);
    const double abLen2 = ray3d::Dot(ab, ab);
    double t = abLen2 > 1e-18 ? ray3d::Dot(ray3d::Sub(pick, a), ab) / abLen2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    const ray3d::Vec3 cand = ray3d::Add(a, ray3d::Scale(ab, t));
    const double dist = ray3d::Length(ray3d::Sub(pick, cand));
    if (dist < bestDist) {
      bestDist = dist;
      *segIndex = i;
      *out = cand;
    }
  }
  return true;
}

/// Which way a branch placed by hand faces: from the pipe's centreline towards \p pick, in steps of 45 degrees
/// round the pipe from straight up. A pick near the centreline means up.
ray3d::Vec3 BranchDirTowards(const RunStation& on, const ray3d::Vec3& pick, double pipeRadius) {
  const auto across = [&](const ray3d::Vec3& v) {
    return ray3d::Sub(v, ray3d::Scale(on.dir, ray3d::Dot(v, on.dir)));
  };
  const bool upright = std::fabs(on.dir.z) > 0.999;  // up is along the pipe, so start from east instead
  const ray3d::Vec3 up = ray3d::Normalize(across(upright ? ray3d::Vec3{1.0, 0.0, 0.0} : ray3d::Vec3{0.0, 0.0, 1.0}));
  const ray3d::Vec3 off = across(ray3d::Sub(pick, on.at));
  if (ray3d::Length(off) < 0.25 * pipeRadius)
    return up;
  const ray3d::Vec3 side = ray3d::Cross(on.dir, up);
  constexpr double kStep = 45.0 * cadpiperun_detail::kDegToRad;
  const double angle = kStep * std::round(std::atan2(ray3d::Dot(off, side), ray3d::Dot(off, up)) / kStep);
  return ray3d::Add(ray3d::Scale(up, std::cos(angle)), ray3d::Scale(side, std::sin(angle)));
}

/// A part placed on a run by hand: where it goes, and the cut it makes unless it sits on the pipe's side.
struct PlannedPipeFit {
  CadBlockXform xf;
  RunCut cut;
};

/// Plans block \p blockName on run \p runIdx at the point nearest \p pick. An olet sits on the pipe's side; a
/// tee and any part with two ports in line go into it. A round pipe looks the same however it is turned, so only
/// the branch of a tee or olet needs a direction. False with \p why.
bool PlanPipeFit(const AppCommandState& st, int runIdx, const std::string& blockName, const ray3d::Vec3& pick,
                 PlannedPipeFit* out, std::string* why) {
  if (runIdx < 0 || static_cast<size_t>(runIdx) >= st.drawing.cadPipeRuns.size())
    return false;
  const CadPipeRun& run = st.drawing.cadPipeRuns[static_cast<size_t>(runIdx)];
  RunStation on;
  double od = 0.0;
  if (!StationOnRun(run, pick, &on) || !CadPipeRunOdFeet(run, &od)) {
    *why = "the selected run no longer has a valid path there";
    return false;
  }
  const int di = CadBlockFindDef(st.drawing.blockDefs, blockName);
  if (di < 0) {
    *why = "\"" + blockName + "\" is not in the drawing";
    return false;
  }
  const CadBlockDefinition& def = st.drawing.blockDefs[static_cast<size_t>(di)];
  const double scale = CadBlockInsertUnitsScale(st, def);
  const auto wrongSize = [&](const std::string& size) {
    *why = "\"" + blockName + "\" is for " + size + " pipe and this run is " + run.nominalSize;
    return false;
  };

  if (def.partType == CadPipePartType::Olet) {
    if (!CadPipeSizeSuits(def.nominalSize, run.nominalSize))
      return wrongSize(def.nominalSize);
    return PlaceOlet(def, scale, on, BranchDirTowards(on, pick, 0.5 * od), &out->xf, why);
  }

  const CadBlockConnection* inlet = nullptr;
  const CadBlockConnection* outlet = nullptr;
  const CadBlockConnection* branch = nullptr;
  PickTeePorts(def, &inlet, &outlet, &branch);
  if (branch) {
    if (!CadPipeSizeSuits(def.nominalSize, run.nominalSize))
      return wrongSize(def.nominalSize);
    const double anyLength = std::numeric_limits<double>::max();  // no pipe on the branch yet
    const BranchLeg legs[3] = {{runIdx, false, ray3d::Scale(on.dir, -1.0), on.before},
                               {runIdx, true, on.dir, on.after},
                               {-1, true, BranchDirTowards(on, pick, 0.5 * od), anyLength}};
    PlannedTee planned;
    if (!PlaceTee(def, scale, legs, on.at, &planned, why))
      return false;
    out->xf = planned.xf;
    out->cut = {runIdx, on.segment, planned.cutPoint[0], planned.cutPoint[1], {}};
    return true;
  }

  PickElbowPorts(def, &inlet, &outlet);
  if (!inlet || !outlet) {
    *why = "\"" + blockName + "\" needs exactly two connection ports to splice inline";
    return false;
  }
  if (!inlet->nominalSize.empty() && !CadPipeSizeSuits(inlet->nominalSize, run.nominalSize)) {
    std::swap(inlet, outlet);  // a reducer whose small end is on this run
    if (!CadPipeSizeSuits(inlet->nominalSize, run.nominalSize))
      return wrongSize(def.nominalSize);
  }
  const PortTakeout takeIn = TakeoutOf(*inlet, scale);
  const PortTakeout takeOut = TakeoutOf(*outlet, scale);
  if (!takeIn.Fits(on.before) || !takeOut.Fits(on.after)) {
    *why = "\"" + blockName + "\"'s engagement length does not fit here";
    return false;
  }
  CadBlockXform xf;
  xf.sx = xf.sy = xf.sz = scale;
  const ray3d::Vec3 port = ray3d::Sub(on.at, ray3d::Scale(on.dir, takeIn.port));
  CadBlockSnapInsertToConnection(*inlet, port.x, port.y, port.z, on.dir.x, on.dir.y, on.dir.z, &xf);
  const ray3d::Vec3 far = PortPoint(xf, *outlet);
  if (takeIn.stated) {
    constexpr double kInLine = 1e-4;  // feet
    const ray3d::Vec3 across = ray3d::Cross(ray3d::Sub(far, on.at), on.dir);
    double nx = 0.0, ny = 0.0, nz = 0.0;
    CadBlockXformDirection(xf, outlet->nx, outlet->ny, outlet->nz, &nx, &ny, &nz);
    const ray3d::Vec3 facing = ray3d::Normalize({nx, ny, nz});
    if (ray3d::Length(across) > kInLine || ray3d::Dot(facing, on.dir) < 1.0 - 1e-6) {
      *why = "the ends of \"" + blockName + "\" are not in line; place it on the end of a pipe";
      return false;
    }
  }
  out->xf = xf;
  out->cut = {runIdx, on.segment, ray3d::Sub(on.at, ray3d::Scale(on.dir, takeIn.pipe)),
              PipeStop(xf, *outlet, takeOut, on.dir), {}};
  if (!outlet->nominalSize.empty() && !CadPipeSizeSuits(outlet->nominalSize, run.nominalSize))
    out->cut.afterSize = outlet->nominalSize;
  return true;
}

bool TrySplicePipeFitNamed(AppCommandState& st, int runIdx, const std::string& blockName, const ray3d::Vec3& pick,
                           TrialBlockDefs& trial, std::vector<std::string>& log) {
  PlannedPipeFit plan;
  std::string why;
  if (!PlanPipeFit(st, runIdx, blockName, pick, &plan, &why)) {
    if (!why.empty())
      log.push_back("PIPEFIT - " + why + ".");
    return false;
  }
  const bool cuts = plan.cut.run >= 0;
  CadPipeRun first, second;
  if (cuts && !CutRun(st.drawing.cadPipeRuns[static_cast<size_t>(runIdx)], plan.cut, &first, &second)) {
    log.push_back("PIPEFIT - could not build a pipe solid for one of the resulting pieces here.");
    return false;
  }

  // The fitting and the far piece are the same line as the run they split. A reducer therefore reads as
  // the run it was spliced into (issue #564 Q4).
  const EntityAttributes lineAttrs = LineAttrsOf(st, runIdx);
  trial.PushUndoAndKeep("Insert Pipe Fitting", {blockName});
  if (cuts)
    StoreCutRun(st, runIdx, std::move(first), std::move(second), lineAttrs);
  CadBlockPlaceInsertNoUndo(st, blockName, plan.xf, log, &lineAttrs);
  BumpCadGpuCache(st);
  log.push_back("PIPEFIT - \"" + blockName + "\" " +
                (cuts ? "inserted, run split into 2 pieces." : "attached to the side of the run."));
  return true;
}

/// PIPEFIT's original entry point, now a thin wrapper: resolve `(part type, the run's own size and
/// class)` to ONE library part through the catalog, then splice that part by name.
///
/// Split out for REQ-350 (f), which needs the second half on its own: the Pipe Fittings palette has
/// already picked a SPECIFIC part, and `CadPipeCatalogFind` deliberately refuses when more than one
/// part matches — which is exactly the case the bundled library presents (two 2in flanges). Behaviour
/// here is unchanged, including that refusal, so `PIPEFIT <part type>` works precisely as before.
bool TrySplicePipeFit(AppCommandState& st, int runIdx, CadPipePartType partType, const std::string& secondSize,
                      const ray3d::Vec3& pick, std::vector<std::string>& log) {
  if (runIdx < 0 || static_cast<size_t>(runIdx) >= st.drawing.cadPipeRuns.size())
    return false;
  const CadPipeRun& run = st.drawing.cadPipeRuns[static_cast<size_t>(runIdx)];
  TrialBlockDefs trial(st);
  const CadPipeCatalogQuery query{partType, run.nominalSize, ParseCadPipePressureClass(run.pressureClassTag), secondSize};
  std::string blockName;
  if (!CadPipeCatalogFind(st, query, &blockName, log))
    return false;
  return TrySplicePipeFitNamed(st, runIdx, blockName, pick, trial, log);
}

/// How far off a run's centreline a click still counts as "on the pipe" (REQ-350 (f)), as a multiple
/// of the pipe's own outer radius. Slightly generous, because the alternative failure — a click aimed
/// at the pipe that falls through to a free INSERT beside it — is the more annoying of the two, and
/// both are one undo away.
constexpr double kCadPipeRunPickRadiusSlack = 1.5;

} // namespace

bool CadPipeRunUnderPick(const AppCommandState& st, const ray3d::Vec3& pick, int* outRunIdx) {
  if (outRunIdx == nullptr)
    return false;
  *outRunIdx = -1;
  double best = std::numeric_limits<double>::infinity();
  for (size_t i = 0; i < st.drawing.cadPipeRuns.size(); ++i) {
    const CadPipeRun& run = st.drawing.cadPipeRuns[i];
    size_t seg = 0;
    ray3d::Vec3 station{};
    if (!NearestPointOnPipeRun(run, pick, &seg, &station))
      continue;
    double odFeet = 0.0;
    if (!CadPipeRunOdFeet(run, &odFeet))
      continue;  // a run whose size does not resolve draws no pipe to click on
    const double dist = ray3d::Length(ray3d::Sub(pick, station));
    if (dist > odFeet * 0.5 * kCadPipeRunPickRadiusSlack)
      continue;
    if (dist < best) {
      best = dist;
      *outRunIdx = static_cast<int>(i);
    }
  }
  return *outRunIdx >= 0;
}

bool CadPipeRunEndUnderPick(const AppCommandState& st, int runIdx, const ray3d::Vec3& pick) {
  if (runIdx < 0 || static_cast<size_t>(runIdx) >= st.drawing.cadPipeRuns.size())
    return false;
  const CadPipeRun& run = st.drawing.cadPipeRuns[static_cast<size_t>(runIdx)];
  CadPipeRunEndPort start, end;
  double odFeet = 0.0;
  if (!CadPipeRunOdFeet(run, &odFeet) || !CadPipeRunEndPorts(run, &start, &end))
    return false;
  // The centre of the end, or a point on its rim.
  const double reach = odFeet * 0.5 * kCadPipeRunPickRadiusSlack;
  return ray3d::Length(ray3d::Sub(pick, start.point)) <= reach || ray3d::Length(ray3d::Sub(pick, end.point)) <= reach;
}

bool CadPipeFitNamedAtPick(AppCommandState& st, int runIdx, const std::string& blockName,
                           const ray3d::Vec3& pick, std::vector<std::string>& log) {
  TrialBlockDefs trial(st);
  return TrySplicePipeFitNamed(st, runIdx, blockName, pick, trial, log);
}

bool CadPipeFitPreviewXform(const AppCommandState& st, int runIdx, const std::string& blockName,
                            const ray3d::Vec3& pick, CadBlockXform* out) {
  PlannedPipeFit plan;
  std::string why;
  if (!PlanPipeFit(st, runIdx, blockName, pick, &plan, &why))
    return false;
  *out = plan.xf;
  return true;
}

void StartPipeFitCommand(AppCommandState& st, const std::string& partTypeTok, const std::string& secondSizeTok,
                         std::vector<std::string>& log) {
  const std::vector<int> picked = SelectedPipeRunIndices(st);
  if (picked.size() != 1) {
    log.push_back("PIPEFIT - select exactly one pipe run first.");
    return;
  }
  if (partTypeTok.empty()) {
    log.push_back("PIPEFIT - usage: PIPEFIT <part type> [branch or small-end size]. Part types: elbow-90, elbow-45, "
                  "tee, olet, cross, reducer, flange, valve, coupling, cap, nozzle, other.");
    return;
  }
  const CadPipePartType partType = ParseCadPipePartType(StringUtil::toLowerAsciiCopy(partTypeTok));
  if (partType == CadPipePartType::None) {
    log.push_back("PIPEFIT - unknown part type \"" + partTypeTok + "\".");
    return;
  }
  const std::string secondSize = NormalizeTypedPipeSize(secondSizeTok);
  if (double od = 0.0; !secondSize.empty() && !CadPipeNominalOdFeet(secondSize, &od)) {
    log.push_back("PIPEFIT - unknown size \"" + secondSizeTok + "\". Known NPS sizes: " + CadPipeKnownNominalSizesText() +
                  ".");
    return;
  }
  auto sess = std::make_unique<stepengine::PipeFitSession>();
  sess->runIndex = picked[0];
  sess->partType = partType;
  sess->secondSize = secondSize;
  stepengine::BeginSession(st, std::move(sess), false);
  log.push_back("PIPEFIT - pick a point on the selected run, or ESC to cancel.");
}

void SubmitPipeFitViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log) {
  auto* pf = st.sessionAs<stepengine::PipeFitSession>();
  if (!pf)
    return;
  const int runIdx = pf->runIndex;
  const CadPipePartType partType = pf->partType;
  const std::string secondSize = pf->secondSize;
  const ray3d::Vec3 pt{static_cast<double>(wx), static_cast<double>(wy), CadCommitElevation(st)};
  TrySplicePipeFit(st, runIdx, partType, secondSize, pt, log);
  stepengine::EndSession(st);
}

bool HandlePipeFitTextInput(const std::string& line, AppCommandState& st, std::vector<std::string>& log) {
  auto* pf = st.sessionAs<stepengine::PipeFitSession>();
  if (!pf)
    return false;
  ray3d::Vec3 pt{};
  if (!ParseSolidBasePoint(st, line, &pt, log, "PIPEFIT", nullptr, /*zInUcs=*/true))
    return true;
  const int runIdx = pf->runIndex;
  const CadPipePartType partType = pf->partType;
  const std::string secondSize = pf->secondSize;
  TrySplicePipeFit(st, runIdx, partType, secondSize, pt, log);
  stepengine::EndSession(st);
  return true;
}

// ---------------------------------------------------------------------------------------------
// PIPESPLIT / PIPEJOIN / PIPEPROP (issue #486 increment B8 / REQ-345) — the rest of Track B's
// named edit operations: a plain split (no fitting — PIPEFIT's own splice covers the WITH-a-part
// case), merging two runs back into one, and changing size/class on already-routed runs.
//
// **Deliberately out of scope, by name, recorded here rather than re-litigated at each site**:
// grip-editing a single vertex in the viewport (the existing "CAD ENTITY GRIPS" system —
// `AppCommandState::entityGripType` and friends — is 2D-only, local-X/Y storage with no Z field
// anywhere in its drag state; giving a `CadPipeRun` vertex a live 3D drag, including what happens
// to any fitting already spliced onto that vertex's segment, is its own substantial increment, not
// a corner of this one) and "replace fitting" (which existing `CadBlockRef` counts as "the"
// fitting on a run is not well-defined without picking it explicitly, and DELETE + PIPEFIT +
// PIPEJOIN already cover the same end result: remove the old block, PIPEJOIN the two pipe pieces
// it used to sit between back into one run, PIPEFIT the replacement part back in).
// ---------------------------------------------------------------------------------------------

void StartPipeSplitCommand(AppCommandState& st, std::vector<std::string>& log) {
  const std::vector<int> picked = SelectedPipeRunIndices(st);
  if (picked.size() != 1) {
    log.push_back("PIPESPLIT - select exactly one pipe run first.");
    return;
  }
  auto sess = std::make_unique<stepengine::PipeSplitSession>();
  sess->runIndex = picked[0];
  stepengine::BeginSession(st, std::move(sess), false);
  log.push_back("PIPESPLIT - pick a point on the selected run, or ESC to cancel.");
}

namespace {

/// Splits `st.drawing.cadPipeRuns[runIdx]` at the point of the run nearest \p pick — no fitting, no
/// engagement cutback, the pieces meet exactly at the projected station. Shares `NearestPointOn
/// PipeRun` with `TrySplicePipeFit`; unlike that function there is no catalog part, so orientation
/// and port resolution simply do not apply here.
bool TrySplitPipeRun(AppCommandState& st, int runIdx, const ray3d::Vec3& pick, std::vector<std::string>& log) {
  if (runIdx < 0 || static_cast<size_t>(runIdx) >= st.drawing.cadPipeRuns.size())
    return false;
  const CadPipeRun& run = st.drawing.cadPipeRuns[static_cast<size_t>(runIdx)];
  size_t segIx = 0;
  ray3d::Vec3 station;
  if (!NearestPointOnPipeRun(run, pick, &segIx, &station)) {
    log.push_back("PIPESPLIT - the selected run no longer has a valid path.");
    return false;
  }

  CadPipeRun first, second;
  if (!CutRun(run, {runIdx, segIx, station, station, {}}, &first, &second)) {
    log.push_back("PIPESPLIT - could not build a pipe solid for one of the resulting pieces here.");
    return false;
  }

  const EntityAttributes lineAttrs = LineAttrsOf(st, runIdx);
  PushUndoSnapshot(st, "Split Pipe Run");
  StoreCutRun(st, runIdx, std::move(first), std::move(second), lineAttrs);
  BumpCadGpuCache(st);
  log.push_back("PIPESPLIT - run split into 2 pieces.");
  return true;
}

} // namespace

void SubmitPipeSplitViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log) {
  auto* ps = st.sessionAs<stepengine::PipeSplitSession>();
  if (!ps)
    return;
  const int runIdx = ps->runIndex;
  const ray3d::Vec3 pt{static_cast<double>(wx), static_cast<double>(wy), CadCommitElevation(st)};
  TrySplitPipeRun(st, runIdx, pt, log);
  stepengine::EndSession(st);
}

bool HandlePipeSplitTextInput(const std::string& line, AppCommandState& st, std::vector<std::string>& log) {
  auto* ps = st.sessionAs<stepengine::PipeSplitSession>();
  if (!ps)
    return false;
  ray3d::Vec3 pt{};
  if (!ParseSolidBasePoint(st, line, &pt, log, "PIPESPLIT", nullptr, /*zInUcs=*/true))
    return true;
  const int runIdx = ps->runIndex;
  TrySplitPipeRun(st, runIdx, pt, log);
  stepengine::EndSession(st);
  return true;
}

namespace {

/// Erases `cadPipeRuns[idx]` and reindexes every `CadPipingSystem` reference above it — the exact
/// same shape `ExecuteDeleteSelection` already uses for a pipe-run erase, pulled out here so
/// `HandlePipeJoinCommand` does not have to duplicate it for the one run a merge consumes.
void EraseOnePipeRunReindexed(AppCommandState& st, int idx) {
  st.drawing.cadPipeRuns.erase(st.drawing.cadPipeRuns.begin() + static_cast<std::ptrdiff_t>(idx));
  if (static_cast<size_t>(idx) < st.drawing.cadPipeRunAttrs.size())
    st.drawing.cadPipeRunAttrs.erase(st.drawing.cadPipeRunAttrs.begin() + static_cast<std::ptrdiff_t>(idx));
  for (CadPipingSystem& sys : st.drawing.cadPipingSystems) {
    auto& runs = sys.pipeRunIndices;
    runs.erase(std::remove(runs.begin(), runs.end(), idx), runs.end());
    for (int& ri : runs) {
      if (ri > idx)
        --ri;
    }
  }
}

} // namespace

void HandlePipeJoinCommand(AppCommandState& st, std::vector<std::string>& log) {
  const std::vector<int> picked = SelectedPipeRunIndices(st);
  if (picked.size() != 2) {
    log.push_back("PIPEJOIN - select exactly two pipe runs first.");
    return;
  }
  const CadPipeRun& ra = st.drawing.cadPipeRuns[static_cast<size_t>(picked[0])];
  const CadPipeRun& rb = st.drawing.cadPipeRuns[static_cast<size_t>(picked[1])];
  if (ra.nominalSize != rb.nominalSize || ra.pressureClassTag != rb.pressureClassTag) {
    log.push_back("PIPEJOIN - the two runs must share the same nominal size and pressure class.");
    return;
  }
  const size_t na = ra.vertsXyz.size() / 3;
  const size_t nb = rb.vertsXyz.size() / 3;
  if (na < 2 || nb < 2) {
    log.push_back("PIPEJOIN - one of the selected runs has no valid path.");
    return;
  }
  const ray3d::Vec3 aStart{ra.vertsXyz[0], ra.vertsXyz[1], ra.vertsXyz[2]};
  const ray3d::Vec3 aEnd{ra.vertsXyz[(na - 1) * 3 + 0], ra.vertsXyz[(na - 1) * 3 + 1],
                         ra.vertsXyz[(na - 1) * 3 + 2]};
  const ray3d::Vec3 bStart{rb.vertsXyz[0], rb.vertsXyz[1], rb.vertsXyz[2]};
  const ray3d::Vec3 bEnd{rb.vertsXyz[(nb - 1) * 3 + 0], rb.vertsXyz[(nb - 1) * 3 + 1],
                         rb.vertsXyz[(nb - 1) * 3 + 2]};
  constexpr double kEps = 1e-6;
  const bool endStart = ray3d::Length(ray3d::Sub(aEnd, bStart)) < kEps;   // A end -> B start
  const bool endEnd = ray3d::Length(ray3d::Sub(aEnd, bEnd)) < kEps;       // A end -> B end
  const bool startStart = ray3d::Length(ray3d::Sub(aStart, bStart)) < kEps;  // A start -> B start
  const bool startEnd = ray3d::Length(ray3d::Sub(aStart, bEnd)) < kEps;   // A start -> B end
  const int matchCount = (endStart ? 1 : 0) + (endEnd ? 1 : 0) + (startStart ? 1 : 0) + (startEnd ? 1 : 0);
  if (matchCount != 1) {
    log.push_back("PIPEJOIN - the two runs must share EXACTLY one coincident endpoint.");
    return;
  }

  std::vector<double> merged;
  merged.reserve(ra.vertsXyz.size() + rb.vertsXyz.size());
  const auto appendVerts = [&merged](const std::vector<double>& v, bool reversed, bool skipFirst) {
    const size_t n = v.size() / 3;
    for (size_t k = 0; k < n; ++k) {
      const size_t i = reversed ? (n - 1 - k) : k;
      if (skipFirst && k == 0)
        continue;
      merged.push_back(v[i * 3 + 0]);
      merged.push_back(v[i * 3 + 1]);
      merged.push_back(v[i * 3 + 2]);
    }
  };
  if (endStart) {
    appendVerts(ra.vertsXyz, /*reversed=*/false, /*skipFirst=*/false);
    appendVerts(rb.vertsXyz, /*reversed=*/false, /*skipFirst=*/true);
  } else if (endEnd) {
    appendVerts(ra.vertsXyz, /*reversed=*/false, /*skipFirst=*/false);
    appendVerts(rb.vertsXyz, /*reversed=*/true, /*skipFirst=*/true);
  } else if (startStart) {
    appendVerts(ra.vertsXyz, /*reversed=*/true, /*skipFirst=*/false);
    appendVerts(rb.vertsXyz, /*reversed=*/false, /*skipFirst=*/true);
  } else {  // startEnd
    appendVerts(rb.vertsXyz, /*reversed=*/false, /*skipFirst=*/false);
    appendVerts(ra.vertsXyz, /*reversed=*/false, /*skipFirst=*/true);
  }

  CadPipeRun mergedRun;
  mergedRun.vertsXyz = merged;
  mergedRun.nominalSize = ra.nominalSize;
  mergedRun.wallThicknessIn = ra.wallThicknessIn;
  mergedRun.pressureClassTag = ra.pressureClassTag;
  mergedRun.exactBends = ra.exactBends || rb.exactBends;
  mergedRun.measuredOdIn = ra.measuredOdIn > 0.0 ? ra.measuredOdIn : rb.measuredOdIn;
  mergedRun.bendRadiusFt = ra.bendRadiusFt > 0.0 ? ra.bendRadiusFt : rb.bendRadiusFt;
  std::vector<CadSolidPtr> preview;
  if (!CadBuildPipeRunSolids(mergedRun, &preview)) {
    log.push_back("PIPEJOIN - could not build a pipe solid for the merged run — the new joint may "
                  "be too tight for this size's fillet radius.");
    return;
  }

  // The lower index survives (keeps whatever network membership/selection it already had); the
  // higher index is erased and reindexed — the same "near piece stays put" precedent PIPEFIT and
  // PIPESPLIT both established for their own surviving index.
  const int keepIdx = std::min(picked[0], picked[1]);
  const int dropIdx = std::max(picked[0], picked[1]);
  PushUndoSnapshot(st, "Join Pipe Runs");
  st.drawing.cadPipeRuns[static_cast<size_t>(keepIdx)] = std::move(mergedRun);
  EraseOnePipeRunReindexed(st, dropIdx);
  st.selection.clear();
  BumpCadGpuCache(st);
  double mergedOd = 0.0;
  (void)CadPipeRunOdFeet(mergedRun, &mergedOd);
  if (ra.exactBends != rb.exactBends || std::fabs(ra.measuredOdIn - rb.measuredOdIn) > 0.005)
    log.push_back("PIPEJOIN - runs merged into one. They were measured differently on a scan, or one was not: all of it is now drawn " +
                  FormatLinear(12.0 * mergedOd, 2) + " in across, with the bends as scanned.");
  else
    log.push_back("PIPEJOIN - runs merged into one.");
}

void HandlePipePropCommand(const std::string& args, AppCommandState& st, std::vector<std::string>& log) {
  const std::vector<int> picked = SelectedPipeRunIndices(st);
  if (picked.empty()) {
    log.push_back("PIPEPROP - select one or more pipe runs first.");
    return;
  }
  std::istringstream iss(args);
  std::string sizeTok, classTok;
  iss >> sizeTok;
  // After the size, a bare number is a WALL THICKNESS in inches (D-2026-09-23-a) and anything else
  // is a pressure class — the two cannot be confused, and this keeps `PIPEPROP 4in CS150` working
  // exactly as it did while `PIPEPROP 4in 0.5` and `PIPEPROP 4in CS150 0.5` both reach the wall.
  bool wallGiven = false;
  double wallIn = 0.0;
  for (std::string tok; iss >> tok;) {
    char* end = nullptr;
    const double asNumber = std::strtod(tok.c_str(), &end);
    if (end && *end == '\0' && !tok.empty()) {
      wallGiven = true;
      wallIn = asNumber;
    } else {
      classTok = tok;
    }
  }
  double odFeet = 0.0;
  if (!CadPipeNominalOdFeet(sizeTok, &odFeet)) {
    log.push_back("PIPEPROP - unknown nominal size \"" + sizeTok +
                  "\". Known NPS sizes: 0.5in, 0.75in, 1in, 1.25in, 1.5in, 2in, 2.5in, 3in, 4in, "
                  "6in, 8in, 10in, 12in.");
    return;
  }
  if (wallGiven && (!std::isfinite(wallIn) || !(wallIn > 0.0) || !(wallIn < odFeet * 6.0))) {
    char msg[192];
    PrintRounded(msg, sizeof(msg),
                  "PIPEPROP - a %.3fin wall leaves no bore in %s pipe (OD %.3fin); it must be over 0 "
                  "and under %.3fin.",
                  wallIn, sizeTok.c_str(), odFeet * 12.0, odFeet * 6.0);
    log.push_back(msg);
    return;
  }
  std::string classTag;
  if (!classTok.empty()) {
    const CadPipePressureClass pc = ParseCadPipePressureClass(classTok);
    if (pc == CadPipePressureClass::None) {
      log.push_back("PIPEPROP - unknown pressure class \"" + classTok + "\". Use CS150 or CS300.");
      return;
    }
    classTag = std::string(CadPipePressureClassTag(pc));
  }

  // Refit-or-refuse (REQ-201) applies PER RUN, not to the whole selection: these are independent
  // existing entities, not pieces of one atomic commit the way a single PIPERUN/PIPEFIT/PIPESPLIT
  // is, so one run whose new size no longer fits an existing tight corner should not block the
  // others in the same selection from resizing.
  int changed = 0, refused = 0, refusedWall = 0;
  PushUndoSnapshot(st, "Change Pipe Properties");
  for (int idx : picked) {
    CadPipeRun candidate = st.drawing.cadPipeRuns[static_cast<size_t>(idx)];
    // A schedule 40 wall stays schedule 40 at the new size; only a wall the user chose is kept as a number.
    const CadPipeNpsEntry* was = CadPipeNpsFind(candidate.nominalSize);
    if (was && std::fabs(candidate.wallThicknessIn - was->sch40WallIn) < 1e-6) candidate.wallThicknessIn = 0.0;
    if (was != CadPipeNpsFind(sizeTok)) {  // what was measured was the old size
      candidate.measuredOdIn = 0.0;
      candidate.bendRadiusFt = 0.0;
    }
    candidate.nominalSize = sizeTok;
    candidate.pressureClassTag = classTag;
    if (wallGiven)
      candidate.wallThicknessIn = wallIn;
    // A run keeping its OWN wall through a size change can end up with a wall too thick for the new,
    // smaller pipe. That is a different refusal from a corner that no longer fits, and saying so is
    // the difference between an answer the user can act on (state a thinner wall) and a misleading
    // one about fillet radii.
    double wallFeet = 0.0;
    if (!CadPipeRunWallThicknessFeet(candidate, &wallFeet)) {
      ++refusedWall;
      continue;
    }
    std::vector<CadSolidPtr> preview;
    if (!CadBuildPipeRunSolids(candidate, &preview)) {
      ++refused;
      continue;
    }
    // A run still in its old size's colour takes the new size's; one the user coloured keeps its own.
    if (static_cast<size_t>(idx) < st.drawing.cadPipeRunAttrs.size()) {
      std::string& color = st.drawing.cadPipeRunAttrs[static_cast<size_t>(idx)].color;
      if (was && color == was->colorHex) CadPipeNominalSizeColor(candidate.nominalSize, &color);
    }
    st.drawing.cadPipeRuns[static_cast<size_t>(idx)] = std::move(candidate);
    ++changed;
  }
  BumpCadGpuCache(st);
  const std::string wallNote =
      refusedWall > 0 ? (", " + std::to_string(refusedWall) +
                         " refused (their wall leaves no bore at this size — give a thinner wall)")
                      : std::string();
  if (changed == 0 && refused == 0 && refusedWall > 0) {
    log.push_back("PIPEPROP - no run could be resized to " + sizeTok +
                  ": their wall leaves no bore at this size. Give a thinner wall, e.g. PIPEPROP " +
                  sizeTok + " 0.1.");
  } else if (changed == 0) {
    log.push_back("PIPEPROP - no run could be resized to " + sizeTok + (classTag.empty() ? "" : " " + classTag) +
                  " — the new size does not fit an existing corner's fillet radius.");
  } else if (refused == 0 && refusedWall == 0) {
    log.push_back("PIPEPROP - " + std::to_string(changed) + " run(s) updated.");
  } else if (refused == 0) {
    log.push_back("PIPEPROP - " + std::to_string(changed) + " run(s) updated" + wallNote + ".");
  } else {
    log.push_back("PIPEPROP - " + std::to_string(changed) + " run(s) updated, " + std::to_string(refused) +
                  " refused (new size does not fit an existing corner's fillet radius)" + wallNote + ".");
  }
}
