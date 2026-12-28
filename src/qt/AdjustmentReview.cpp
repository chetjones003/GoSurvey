// The LSA Editor's review side: the shots grouped by setup, the setup and review lists, the dashboard, the edits that
// act on selected shots, and undo.
#include "AdjustmentWindow.hpp"
#include <GoSurvey/Core/Units.hpp>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QInputDialog>
#include <QItemSelection>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QTimer>
#include <QVariantAnimation>
#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>
#include <unordered_map>

namespace {
constexpr int kObsLeg = 0;
constexpr int kObsBacksight = 1;
constexpr int kObsSide = 2;
constexpr int kObsHeading = -1;
constexpr int kAllSetups = -1;
constexpr std::size_t kUndoLimit = 200;

// What the first cell of a shot row knows about its shot.
constexpr int kSetRole = Qt::UserRole + 2;
constexpr int kFaceRole = Qt::UserRole + 3;
constexpr int kLineRole = Qt::UserRole + 4;
constexpr int kSourceFileRole = Qt::UserRole + 8;
constexpr int kFromRole = Qt::UserRole + 5;
constexpr int kToRole = Qt::UserRole + 6;
constexpr int kOwnToRole = Qt::UserRole + 7;  // a tie shot's own station, where kToRole is the tie's common one

using Kind = TraverseFinding::Kind;

int OccupiedStation(const TraverseData& data, std::size_t leg) {
  return leg == 0 ? data.startStationId : data.legs[leg - 1].stationId;
}

/// Stations shot from two or more setups under one name, and the station each name is adjusted as.
struct TieNames {
  explicit TieNames(const TraverseData& data) {
    for (const TraverseSideShot& shot : data.sideShots) {
      const QString base = NameOf(data, shot);
      if (base.isEmpty()) continue;
      setups[base].insert(shot.atStationId);
      station.emplace(base, shot.stationId);
    }
  }
  static QString NameOf(const TraverseData& data, const TraverseSideShot& shot) {
    return CanonicalTraverseBaseName(data, shot.stationId, QString::fromUtf8(shot.description.c_str()));
  }
  bool IsTie(const QString& name) const {
    const auto it = setups.find(name);
    return it != setups.end() && it->second.size() >= 2;
  }
  std::map<QString, std::set<int>> setups;
  std::map<QString, int> station;
};

int ShotCount(const std::vector<TraverseMeasSet>& round) {
  int count = 0;
  for (const TraverseMeasSet& set : round) count += (set.hasF1 ? 1 : 0) + (set.hasF2 ? 1 : 0);
  return count;
}

int InUseCount(const std::vector<TraverseMeasSet>& round) {
  int count = 0;
  for (const TraverseMeasSet& set : round) count += (set.hasF1 && set.f1Enabled ? 1 : 0) + (set.hasF2 && set.f2Enabled ? 1 : 0);
  return count;
}

/// Each shot's offset from its round's mean, and which of them its limits point at.
struct RoundCheck {
  struct Value { bool has = false; double ratio = 0.0; LsaLevel level = LsaLevel::Fine; };
  struct Shot { Value hz, va, dist; };
  struct Spread { int count = 0; double width = 0.0; };

  RoundCheck(const std::vector<TraverseMeasSet>& round, const TraverseReviewLimits& limits) {
    const std::vector<TraverseShotOffset> offsets = TraverseRoundOffsets(round);
    const auto judge = [&](double TraverseShotOffset::*value, bool TraverseShotOffset::*has, double limit,
                           Value Shot::*into, Spread& spread) {
      double low = 0.0, high = 0.0, farthest = 0.0;
      const auto inUse = [&](const TraverseShotOffset& o) { return o.isF2 ? round[o.setIndex].f2Enabled : round[o.setIndex].f1Enabled; };
      for (const TraverseShotOffset& o : offsets) {
        if (!inUse(o) || (has && !(o.*has))) continue;
        low = spread.count == 0 ? o.*value : std::min(low, o.*value);
        high = spread.count == 0 ? o.*value : std::max(high, o.*value);
        ++spread.count;
        farthest = std::max(farthest, std::abs(o.*value));
      }
      if (spread.count < 2) return;
      spread.width = high - low;
      for (const TraverseShotOffset& o : offsets) {
        if (has && !(o.*has)) continue;
        const double off = std::abs(o.*value);
        Value& v = shots[{o.setIndex, o.isF2}].*into;
        v.has = true;
        v.ratio = o.*value / limit;
        v.level = !inUse(o)                                             ? LsaLevel::Off
                  : high - low > limit && off >= farthest * (1 - 1e-6) ? LsaLevel::Over
                  : off > limit / 2                                    ? LsaLevel::Watch
                                                                       : LsaLevel::Fine;
      }
      if (limit > 0.0) worst = std::max(worst, (high - low) / limit);
    };
    judge(&TraverseShotOffset::hzSec, nullptr, limits.hzSec, &Shot::hz, hz);
    judge(&TraverseShotOffset::vaSec, &TraverseShotOffset::hasVa, limits.vaSec, &Shot::va, va);
    judge(&TraverseShotOffset::dist, &TraverseShotOffset::hasDist, limits.dist, &Shot::dist, dist);
  }
  std::map<std::pair<std::size_t, bool>, Shot> shots;
  Spread hz, va, dist;
  double worst = 0.0;  ///< the widest spread against its limit
};

LsaLevel LevelOfRatio(double ratio) {
  return ratio > 1.0 ? LsaLevel::Over : ratio > 0.75 ? LsaLevel::Watch : LsaLevel::Fine;
}

LsaLevel LevelOf(const TraverseFinding& finding) {
  return finding.kind == Kind::RodHeightChanged || finding.kind == Kind::PrismChanged ? LsaLevel::Watch : LsaLevel::Over;
}

QString Counted(std::size_t count, const char* one, const char* many) {
  return QString("%1 %2").arg(count).arg(QLatin1String(count == 1 ? one : many));
}

bool IsShot(const QTableWidgetItem* key) { return key && key->data(Qt::UserRole).toInt() != kObsHeading; }
}  // namespace

// ---------------------------------------------------------------- shots by setup

std::vector<TraverseMeasSet>* AdjustmentWindow::RoundOf(const ShotKey& shot) {
  if (shot.role == kObsLeg && shot.parent < m_Data.legs.size()) return &m_Data.legs[shot.parent].rawSets;
  if (shot.role == kObsBacksight && shot.parent < m_Data.legs.size()) return &m_Data.legs[shot.parent].backsightRawSets;
  if (shot.role == kObsSide && shot.parent < m_Data.sideShots.size()) return &m_Data.sideShots[shot.parent].rawSets;
  return nullptr;
}

AdjustmentWindow::ShotKey AdjustmentWindow::ShotAt(int row) const {
  ShotKey shot;
  const auto* key = m_RawObservations->item(row, 0);
  if (!key) return shot;
  shot.role = key->data(Qt::UserRole).toInt();
  shot.parent = static_cast<std::size_t>(key->data(Qt::UserRole + 1).toULongLong());
  shot.set = static_cast<std::size_t>(key->data(kSetRole).toULongLong());
  shot.isF2 = key->data(kFaceRole).toBool();
  return shot;
}

std::vector<AdjustmentWindow::ShotKey> AdjustmentWindow::SelectedShots() const {
  std::vector<ShotKey> shots;
  if (!m_RawObservations->selectionModel()) return shots;
  for (const QModelIndex& index : m_RawObservations->selectionModel()->selectedRows())
    if (IsShot(m_RawObservations->item(index.row(), 0))) shots.push_back(ShotAt(index.row()));
  return shots;
}

void AdjustmentWindow::SelectRows(const std::vector<int>& rows) {
  QItemSelection selection;
  const auto* model = m_RawObservations->model();
  for (int row : rows) selection.select(model->index(row, 0), model->index(row, model->columnCount() - 1));
  auto* selector = m_RawObservations->selectionModel();
  if (!rows.empty()) selector->setCurrentIndex(model->index(rows.front(), 3), QItemSelectionModel::NoUpdate);
  selector->select(selection, QItemSelectionModel::ClearAndSelect);
}

void AdjustmentWindow::RefreshRawObservations() {
  if (!m_RawObservations) return;
  const std::vector<ShotKey> chosen = SelectedShots();
  const std::set<ShotKey> keep(chosen.begin(), chosen.end());
  const int scrolled = m_RawObservations->verticalScrollBar()->value();
  m_SyncingRawTable = true;
  m_RawObservations->setUpdatesEnabled(false);
  m_RawObservations->clearSpans();
  m_RawObservations->setRowCount(0);

  const TraverseData& data = m_PreviewData;
  const int filter = m_RawObsFilter->currentIndex();
  const bool useDms = m_AngleFormat->currentIndex() == 0;
  const LsaInk ink = LsaInk::Current();
  const auto palette = AdjustmentPalette(ink.dark);
  QFont mono(QStringLiteral("Cascadia Mono"));
  mono.setStyleHint(QFont::Monospace);
  mono.setPointSizeF(8.8);
  if (!mono.exactMatch()) mono.setFamily(QStringLiteral("Consolas"));
  const double metersPerUnit = data.metersPerUnit > 0.0 ? data.metersPerUnit : 0.3048;
  const TraverseReviewLimits limits = TraverseReviewLimitsFor(data.metersPerUnit);
  const TieNames ties(data);
  const auto name = [&](int id) { return FormatStationLabel(data, id); };

  // The largest standardized residual of each sight in the latest adjustment.
  std::map<std::pair<int, int>, const LsaMeasResidual*> residuals;
  if (m_State.traverseLsaComputed && m_State.traverseLsaResult.ok)
    for (const LsaMeasResidual& r : m_State.traverseLsaResult.measResiduals) {
      const LsaMeasResidual*& worst = residuals[{LsaSightFrom(r), r.toStationId}];
      if (!worst || std::abs(r.stdResidual) > std::abs(worst->stdResidual)) worst = &r;
    }
  std::set<std::pair<int, int>> suspect;
  std::set<std::tuple<int, int, std::size_t, bool>> suspectShots;
  for (const TraverseFinding& f : m_Findings) {
    const bool wholeSight = f.kind == Kind::Residual || f.kind == Kind::BothEndsDistance || f.kind == Kind::BothEndsHeight;
    if (wholeSight) suspect.insert({f.fromId, f.toId});
    else suspectShots.insert({f.fromId, f.toId, f.setIndex, f.isF2});
  }

  struct Counts { int all = 0, leg = 0, backsight = 0, tie = 0, side = 0, omitted = 0, zOff = 0, suspect = 0; } counts;
  const ShotKey* previous = nullptr;
  ShotKey previousKey;
  std::vector<int> reselect;

  struct Sight {
    int role = kObsLeg;
    std::size_t parent = 0;
    bool tie = false;
    int from = 0, to = 0, ownTo = 0;
    QString roleText, route;
    const std::vector<TraverseMeasSet>* round = nullptr;
    bool hasBs = false;
    double bs = 0.0;
    bool hasHi = false;
    double hi = 0.0;
  };
  struct Heading { int row = -1; int key = 0; bool open = true; int shots = 0; };

  const auto appendShot = [&](const Sight& sight, const RoundCheck& check, std::size_t setIndex, bool isF2, Heading& heading) {
    const TraverseMeasSet& ms = (*sight.round)[setIndex];
    const bool enabled = isF2 ? ms.f2Enabled : ms.f1Enabled;
    const bool useZ = isF2 ? ms.f2UseZ : ms.f1UseZ;
    const bool isSuspect = suspect.count({sight.from, sight.to}) || suspectShots.count({sight.from, sight.to, setIndex, isF2});
    ++counts.all;
    ++(sight.role == kObsLeg ? counts.leg : sight.role == kObsBacksight ? counts.backsight : sight.tie ? counts.tie : counts.side);
    counts.omitted += enabled ? 0 : 1;
    counts.zOff += useZ ? 0 : 1;
    counts.suspect += isSuspect ? 1 : 0;
    const bool passes[] = {true, sight.role == kObsLeg, sight.role == kObsBacksight, sight.tie,
                           sight.role == kObsSide && !sight.tie, !enabled, !useZ, isSuspect};
    if (!passes[filter]) return;
    ++heading.shots;
    if (!heading.open) return;

    const int row = m_RawObservations->rowCount();
    m_RawObservations->insertRow(row);
    const ShotKey key{sight.role, sight.parent, setIndex, isF2};
    if (keep.count(key)) reselect.push_back(row);
    const int line = isF2 ? ms.f2SourceLine : ms.f1SourceLine;
    const bool hasZenith = isF2 ? ms.f2HasZenith : ms.f1HasZenith;
    const double slope = isF2 ? ms.f2Sd : ms.f1Sd;
    const bool hasShotHi = isF2 ? ms.hasF2InstrumentHeight : ms.hasF1InstrumentHeight;
    const double shotHi = isF2 ? ms.f2InstrumentHeight : ms.f1InstrumentHeight;
    const bool hasHt = isF2 ? ms.hasF2TargetHeight : ms.hasF1TargetHeight;
    const double ht = isF2 ? ms.f2TargetHeight : ms.f1TargetHeight;
    const bool hasPc = isF2 ? ms.hasF2PrismConstant : ms.hasF1PrismConstant;
    const double pc = isF2 ? ms.f2PrismConstant : ms.f1PrismConstant;
    const auto found = residuals.find({sight.from, sight.to});
    const LsaMeasResidual* residual = found == residuals.end() ? nullptr : found->second;
    const QString cells[] = {
        {}, {}, sight.roleText, sight.route, QString::number(ms.setNo > 0 ? ms.setNo : static_cast<int>(setIndex) + 1),
        isF2 ? "F2" : "F1",
        FormatAngleDisplay(isF2 ? ms.f2HzDec : ms.f1HzDec, useDms),
        slope > 0.0 ? FormatTableNumber(slope, 4) : QString(),
        hasZenith ? FormatAngleDisplay(isF2 ? ms.f2VaDec : ms.f1VaDec, useDms) : QString(),
        (hasShotHi || sight.hasHi) ? FormatTableNumber(hasShotHi ? shotHi : sight.hi, 4) : QString(),
        hasHt ? FormatTableNumber(ht, 4) : QString(),
        hasPc ? FormatTableNumber(pc, 4) : QString(),
        sight.hasBs ? FormatAngleDisplay(sight.bs, useDms) : QString(),
        residual ? QString("%1σ %2").arg(FormatTableNumber(residual->stdResidual, 2), QString::fromUtf8(LsaMeasKindName(residual->kind)))
        : line > 0 ? QString("line %1").arg(line) : QString()};
    // Heights and prism repeat down a round, so only the ones that change speak up.
    const bool follows = previous && previousKey.role == key.role && previousKey.parent == key.parent;
    for (int col = 0; col < static_cast<int>(std::size(cells)); ++col) {
      auto* item = new QTableWidgetItem(cells[col]);
      if (col <= 1) {
        item->setFlags((item->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
        item->setCheckState((col == 0 ? enabled : useZ) ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(col == 0 ? "Uncheck to leave this shot out of the reduction and the adjustment. It is not deleted."
                                  : "Uncheck to ignore this shot's zenith in a 3D adjustment. Direction and distance stay in use.");
      } else if (col == 2 || col == 3 || col == 13 || (col == 12 && sight.role == kObsBacksight)) {
        item->setFlags(item->flags() & ~Qt::ItemIsEditable);
      }
      if (col == 4 || col == 5) item->setTextAlignment(Qt::AlignCenter);
      if (col >= 6 && col <= 12) {
        item->setFont(mono);
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
      }
      if (col == 2 && enabled) {
        QFont bold = item->font();
        bold.setWeight(QFont::DemiBold);
        item->setFont(bold);
        item->setForeground(sight.role == kObsLeg         ? palette.planLeg
                            : sight.role == kObsBacksight ? palette.keyword
                            : sight.tie || sight.roleText == "Chk" ? palette.planCheck
                                                                   : palette.planSide);
      }
      if (col >= 9 && col <= 11 && enabled && follows) {
        const QString above = m_RawObservations->item(row - 1, col)->text();
        item->setData(above == cells[col] ? LsaDittoRole : LsaChangedRole, true);
        if (above != cells[col]) item->setToolTip(QString("Changed from %1").arg(above.isEmpty() ? QString("none") : above));
      }
      if (col == 11 && hasPc)
        item->setToolTip(QString("%1%2 mm").arg(item->toolTip().isEmpty() ? QString() : item->toolTip() + "\n",
                                               FormatTableNumber(pc * metersPerUnit * 1000.0, 1)));
      if (col >= 6 && col <= 8) {
        if (const auto it = check.shots.find({setIndex, isF2}); it != check.shots.end()) {
          const RoundCheck::Value& value = col == 6 ? it->second.hz : col == 7 ? it->second.dist : it->second.va;
          const double limit = col == 6 ? limits.hzSec : col == 7 ? limits.dist : limits.vaSec;
          if (value.has) {
            item->setData(LsaOffsetRole, value.ratio);
            item->setData(LsaLevelRole, static_cast<int>(value.level));
            const QString unit = col == 7 ? " " + UnitSuffix() : QString("″");
            item->setToolTip(QString("%1%2 from the round mean. The review limit of %3%2 applies to the full spread between readings.")
                                 .arg(FormatTableNumber(value.ratio * limit, col == 7 ? 4 : 1), unit, FormatTableNumber(limit, col == 7 ? 3 : 0)));
          }
        }
      }
      if (col == 13) {
        if (residual) {
          const double size = std::abs(residual->stdResidual);
          item->setData(LsaResidualRole, residual->stdResidual);
          item->setData(LsaLevelRole, static_cast<int>(residual->flagged ? LsaLevel::Over : size > 2.0 ? LsaLevel::Watch : LsaLevel::Fine));
        } else {
          item->setData(LsaDittoRole, true);
        }
        QString tip = residual ? "The largest standardized residual of this sight in the latest adjustment." : QString("Run the adjustment to see residuals.");
        if (line > 0) tip += QString("\nLine %1 of the raw file. Double-click to see it.").arg(line);
        item->setToolTip(tip);
      }
      if ((!enabled && col >= 2) || (!useZ && col == 8)) {
        item->setForeground(ink.faint);
        QFont struck = item->font();
        struck.setStrikeOut(col >= 4 && col <= 12);
        item->setFont(struck);
      }
      m_RawObservations->setItem(row, col, item);
    }
    auto* first = m_RawObservations->item(row, 0);
    first->setData(Qt::UserRole, sight.role);
    first->setData(Qt::UserRole + 1, static_cast<qulonglong>(sight.parent));
    first->setData(kSetRole, static_cast<qulonglong>(setIndex));
    first->setData(kFaceRole, isF2);
    first->setData(kLineRole, line);
    first->setData(kSourceFileRole, ms.sourceFileIndex);
    first->setData(kFromRole, sight.from);
    first->setData(kToRole, sight.to);
    first->setData(kOwnToRole, sight.ownTo);
    previousKey = key;
    previous = &previousKey;
  };

  const auto appendSight = [&](const Sight& sight, Heading& heading, double& worst) {
    if (!sight.round || sight.round->empty()) return;
    const RoundCheck check(*sight.round, limits);
    worst = std::max(worst, check.worst);
    for (std::size_t i = 0; i < sight.round->size(); ++i) {
      if ((*sight.round)[i].hasF1) appendShot(sight, check, i, false, heading);
      if ((*sight.round)[i].hasF2) appendShot(sight, check, i, true, heading);
    }
  };

  const auto openHeading = [&](int key) {
    Heading heading;
    heading.key = key;
    heading.open = !m_CollapsedSetups.count(key);
    heading.row = m_RawObservations->rowCount();
    m_RawObservations->insertRow(heading.row);
    previous = nullptr;
    return heading;
  };
  const auto closeHeading = [&](const Heading& heading, int station, const QString& note, LsaLevel level) {
    if (heading.shots == 0) {
      m_RawObservations->removeRow(heading.row);
      return;
    }
    auto* item = new QTableWidgetItem;
    item->setFlags(Qt::ItemIsEnabled);
    item->setData(Qt::UserRole, kObsHeading);
    item->setData(Qt::UserRole + 1, heading.key);
    item->setData(LsaGroupRole, name(station));
    item->setData(LsaNoteRole, note);
    item->setData(LsaLevelRole, static_cast<int>(level));
    item->setData(LsaCollapsedRole, !heading.open);
    item->setData(LsaShotCountRole, heading.shots);
    item->setToolTip(QString("Setup at %1. Click to %2 the shots. See Review for readings that exceed a limit.")
                         .arg(name(station), heading.open ? "collapse" : "expand"));
    m_RawObservations->setItem(heading.row, 0, item);
    m_RawObservations->setSpan(heading.row, 0, 1, m_RawObservations->columnCount());
  };

  std::set<std::size_t> placed;
  const auto appendSides = [&](int station, Heading& heading, double& worst) {
    for (std::size_t i = 0; i < data.sideShots.size(); ++i) {
      const TraverseSideShot& shot = data.sideShots[i];
      if (shot.atStationId != station || !placed.insert(i).second) continue;
      const QString base = TieNames::NameOf(data, shot);
      Sight sight;
      sight.role = kObsSide;
      sight.parent = i;
      sight.tie = ties.IsTie(base);
      sight.from = shot.atStationId;
      sight.ownTo = shot.stationId;
      sight.to = sight.tie ? ties.station.at(base) : shot.stationId;
      sight.roleText = sight.tie ? "Tie" : shot.isCheckShot ? "Chk" : "Side";
      sight.route = name(sight.from) + " → " + (sight.tie ? base : name(shot.stationId));
      sight.round = &shot.rawSets;
      sight.hasBs = shot.hasBacksightCircle;
      sight.bs = shot.backsightCircleDeg;
      sight.hasHi = shot.hasInstrumentHeight || shot.instrumentHeight != 0.0;
      sight.hi = shot.instrumentHeight;
      appendSight(sight, heading, worst);
    }
  };
  const auto headingLevel = [](double worst) { return LevelOfRatio(worst); };

  for (std::size_t li = 0; li < data.legs.size(); ++li) {
    if (m_SelectedSetup != kAllSetups && static_cast<int>(li) != m_SelectedSetup) continue;
    const TraverseLeg& leg = data.legs[li];
    const int at = OccupiedStation(data, li);
    const int backsight = TraverseBacksightStation(data, li);
    const QString backsightName = backsight != 0 ? name(backsight) : !leg.backsightName.empty() ? QString::fromUtf8(leg.backsightName.c_str()) : QString("BS");
    Heading heading = openHeading(static_cast<int>(li));
    double worst = 0.0;
    Sight sight;
    sight.parent = li;
    sight.from = at;
    sight.hasHi = leg.hasInstrumentHeight || leg.instrumentHeight != 0.0;
    sight.hi = leg.instrumentHeight;
    sight.role = kObsBacksight;
    sight.to = sight.ownTo = backsight;
    sight.roleText = "BS";
    sight.route = name(at) + " → " + backsightName;
    sight.round = &leg.backsightRawSets;
    appendSight(sight, heading, worst);
    sight.role = kObsLeg;
    sight.to = sight.ownTo = leg.stationId;
    sight.roleText = "Leg";
    sight.route = name(at) + " → " + name(leg.stationId);
    sight.round = &leg.rawSets;
    sight.hasBs = leg.hasBacksightCircle;
    sight.bs = leg.backsightCircleDeg;
    appendSight(sight, heading, worst);
    appendSides(at, heading, worst);

    QStringList note;
    if (backsight != 0 || !leg.backsightName.empty()) note << "backsight " + backsightName;
    note << "foresight " + name(leg.stationId);
    if (sight.hasHi) note << "HI " + FormatTableNumber(leg.instrumentHeight, 3);
    closeHeading(heading, at, note.join("  ·  "), headingLevel(worst));
  }
  // Side shots from a station no leg starts at, such as the closing setup.
  if (m_SelectedSetup == kAllSetups)
    for (const TraverseSideShot& shot : data.sideShots) {
      const std::size_t index = static_cast<std::size_t>(&shot - data.sideShots.data());
      if (placed.count(index) || shot.rawSets.empty()) continue;
      Heading heading = openHeading(-10 - shot.atStationId);
      double worst = 0.0;
      appendSides(shot.atStationId, heading, worst);
      closeHeading(heading, shot.atStationId, "no foresight", headingLevel(worst));
    }

  if (!reselect.empty()) SelectRows(reselect);
  m_RawObservations->setUpdatesEnabled(true);
  m_RawObservations->verticalScrollBar()->setValue(scrolled);
  m_RawObsFilter->SetCounts({counts.all, counts.leg, counts.backsight, counts.tie, counts.side, counts.omitted, counts.zOff, counts.suspect});
  m_ObservationPages->setCurrentIndex(HasShots(data) || !data.legs.empty() ? 1 : 0);
  // A network has no setups to list here, so say where its measurements are instead of asking for a file.
  const bool network = HasNetwork(data);
  m_EmptyTitle->setText(network ? "This network has no setups to list" : "Drop raw files here");
  m_EmptyHint->setText(network ? "Its measurements are on the Commands tab. Run the adjustment to see their residuals."
                               : "Or type traverse commands in the Commands tab.");
  m_EnableAllObsButton->setVisible(counts.omitted > 0 || counts.zOff > 0);
  RefreshLegReductions();
  m_SyncingRawTable = false;
  UpdateShotActions();
}

bool AdjustmentWindow::HasNetwork(const TraverseData& data) {
  return !data.networkAngles.empty() || !data.networkDists.empty() || !data.networkAzimuths.empty() ||
         !data.networkElevDiffs.empty() || !data.networkZeniths.empty() || !data.networkDirections.empty();
}

bool AdjustmentWindow::HasShots(const TraverseData& data) {
  for (const TraverseLeg& leg : data.legs) if (ShotCount(leg.rawSets) + ShotCount(leg.backsightRawSets) > 0) return true;
  for (const TraverseSideShot& shot : data.sideShots) if (ShotCount(shot.rawSets) > 0) return true;
  return false;
}

void AdjustmentWindow::OnShotClicked(int row) {
  const auto* key = m_RawObservations->item(row, 0);
  if (!key || IsShot(key)) return;
  const int setup = key->data(Qt::UserRole + 1).toInt();
  const QRect heading = m_RawObservations->visualRect(m_RawObservations->model()->index(row, 0));
  const QPoint at = m_RawObservations->viewport()->mapFromGlobal(QCursor::pos());
  const bool selects = LsaShotDelegate::SelectButton(heading, m_RawObservations->viewport()->width()).contains(at);
  if (!selects && m_CollapsedSetups.insert(setup).second) {
    RefreshRawObservations();
    return;
  }
  const bool wasOpen = m_CollapsedSetups.erase(setup) == 0;
  if (!wasOpen) RefreshRawObservations();
  if (!selects) return;
  std::vector<int> rows;
  for (int r = row + 1; r < m_RawObservations->rowCount() && IsShot(m_RawObservations->item(r, 0)); ++r) rows.push_back(r);
  SelectRows(rows);
  m_RawObservations->setFocus();
}

void AdjustmentWindow::ShowSight(int fromId, int toId, int setIndex, bool isF2) {
  if (IsBusy()) return;
  m_SelectedSetup = kAllSetups;
  m_CollapsedSetups.clear();
  m_RawObsFilter->setCurrentIndex(0);
  RefreshSetups();
  RefreshRawObservations();
  m_WorkspaceTabs->setCurrentWidget(m_RawObsPage);
  // From its own end first; a line only measured from the other end is found from there.
  for (const bool reversed : {false, true}) {
    const int from = reversed ? toId : fromId, to = reversed ? fromId : toId;
    std::vector<int> rows;
    for (int row = 0; row < m_RawObservations->rowCount(); ++row) {
      const auto* key = m_RawObservations->item(row, 0);
      if (!IsShot(key) || key->data(kFromRole).toInt() != from) continue;
      if (key->data(kToRole).toInt() != to && key->data(kOwnToRole).toInt() != to) continue;
      const ShotKey shot = ShotAt(row);
      if (setIndex >= 0 && (static_cast<int>(shot.set) != setIndex || shot.isF2 != isF2)) continue;
      rows.push_back(row);
    }
    if (rows.empty()) continue;
    SelectRows(rows);
    m_RawObservations->scrollTo(m_RawObservations->model()->index(rows.front(), 3), QAbstractItemView::PositionAtCenter);
    m_RawObservations->setFocus();
    m_ResultPlan->SetHighlightedLeg(fromId, toId);
    return;
  }
  if (ShowNetworkLine(fromId, toId)) return;
  statusBar()->showMessage(QString("%1 → %2 has no raw shots.").arg(FormatStationLabel(m_PreviewData, fromId), FormatStationLabel(m_PreviewData, toId)));
}

bool AdjustmentWindow::ShowNetworkLine(int fromId, int toId, const QString& measurement) {
  // The residual table's name for a measurement, and the commands that can hold it.
  static const std::map<QString, QStringList> kCommands = {
      {"Angle", {"ANGLE"}}, {"Distance", {"DIST"}}, {"Zenith", {"ZENITH"}},
      {"Vertical", {"EDIF", "LEVEL"}}, {"Direction", {"DIR", "AZIMUTH"}}};
  const auto named = kCommands.find(measurement);
  const QStringList commands = named != kCommands.end()
      ? named->second : QStringList{"DIST", "ANGLE", "ZENITH", "EDIF", "LEVEL", "DIR", "AZIMUTH"};
  for (const bool reversed : {false, true}) {
    const int from = reversed ? toId : fromId, to = reversed ? fromId : toId;
    for (QTextBlock block = m_Editor->document()->firstBlock(); block.isValid(); block = block.next()) {
      const QStringList words = block.text().toUpper().split(' ', Qt::SkipEmptyParts);
      if (words.size() < 3 || !commands.contains(words[0])) continue;
      // ANGLE lists the backsight before the point it was turned to; DIR starts with its set number.
      const qsizetype fromWord = words[0] == "DIR" ? 2 : 1, toWord = words[0] == "ANGLE" || words[0] == "DIR" ? 3 : 2;
      if (words.size() <= toWord || words[fromWord].toInt() != from || words[toWord].toInt() != to) continue;
      m_WorkspaceTabs->setCurrentWidget(m_CommandsPage);
      m_Editor->setTextCursor(QTextCursor(block));
      m_Editor->centerCursor();
      m_Editor->setFocus();
      m_ResultPlan->SetHighlightedLeg(fromId, toId);
      return true;
    }
  }
  return false;
}

void AdjustmentWindow::ShowStation(int stationId) {
  m_ResultPlan->SetHighlightedStation(stationId);
  for (std::size_t li = 0; li < m_PreviewData.legs.size(); ++li)
    if (OccupiedStation(m_PreviewData, li) == stationId) { ShowSetup(static_cast<int>(li)); return; }
  m_WorkspaceTabs->setCurrentWidget(m_StationsPage);
  for (int row = 0; row < m_StationsTable->rowCount(); ++row)
    if (m_StationsTable->item(row, 0)->data(Qt::UserRole).toInt() == stationId) m_StationsTable->selectRow(row);
}

void AdjustmentWindow::ShowSetup(int setup) {
  m_SelectedSetup = setup;
  RefreshSetups();
  m_Dashboard->SetSelectedLeg(setup);
  RefreshRawObservations();
  if (setup < 0) { m_ResultPlan->SetHighlightedLeg(0, 0); return; }
  const std::size_t leg = static_cast<std::size_t>(setup);
  if (leg >= m_PreviewData.legs.size()) return;
  const int from = OccupiedStation(m_PreviewData, leg), to = m_PreviewData.legs[leg].stationId;
  m_ResultPlan->SetHighlightedLeg(from, to);
  if (m_LegReductionTable->rowCount() > setup) {
    m_SyncingRawTable = true;
    m_LegReductionTable->selectRow(setup);
    m_SyncingRawTable = false;
  }
  if (m_WorkspaceTabs->currentWidget() != m_CommandsPage) {
    m_WorkspaceTabs->setCurrentWidget(m_RawObsPage);
    return;
  }
  for (QTextBlock block = m_Editor->document()->firstBlock(); block.isValid(); block = block.next()) {
    const QStringList words = block.text().split(' ', Qt::SkipEmptyParts);
    if (words.size() < 3 || words[0] != "STN" || words[1].toInt() != from || words[2].toInt() != to) continue;
    m_Editor->setTextCursor(QTextCursor(block));
    m_Editor->centerCursor();
    return;
  }
}

// ---------------------------------------------------------------- setups, review and dashboard

void AdjustmentWindow::RefreshReview() {
  const bool solved = m_State.traverseLsaComputed && m_State.traverseLsaResult.ok;
  m_Findings = ReviewTraverse(m_PreviewData, solved ? &m_State.traverseLsaResult : nullptr);
  std::map<std::pair<int, int>, LsaLevel> levels;
  for (const TraverseFinding& f : m_Findings) {
    LsaLevel& level = levels[{f.fromId, f.toId}];
    level = std::max(level, LevelOf(f));
  }
  // A tie is adjusted as one station but drawn as one sight from each setup.
  const TieNames ties(m_PreviewData);
  for (const TraverseSideShot& shot : m_PreviewData.sideShots) {
    const auto station = ties.station.find(TieNames::NameOf(m_PreviewData, shot));
    if (station == ties.station.end()) continue;
    const auto level = levels.find({shot.atStationId, station->second});
    if (level != levels.end()) levels[{shot.atStationId, shot.stationId}] = level->second;
  }
  m_ResultPlan->SetSightLevels(levels);

  m_FindingList->clear();
  for (std::size_t i = 0; i < m_Findings.size(); ++i) {
    const auto [title, note] = FindingText(m_Findings[i]);
    auto* item = new QListWidgetItem(title, m_FindingList);
    item->setData(LsaNoteRole, note);
    item->setData(LsaLevelRole, static_cast<int>(LevelOf(m_Findings[i])));
    item->setData(Qt::UserRole, static_cast<int>(i));
    item->setToolTip(title + "\n" + note);
  }
  if (m_Findings.empty() && HasShots(m_PreviewData)) {
    auto* item = new QListWidgetItem("Nothing stands out", m_FindingList);
    item->setData(LsaNoteRole, solved ? "Rounds repeat and no residual is flagged" : "Every round repeats within its limits");
    item->setData(LsaLevelRole, static_cast<int>(LsaLevel::Fine));
    item->setData(Qt::UserRole, -1);
  }
  m_ReviewTitle->setText(m_Findings.empty() ? QString("Review") : QString("Review  ·  %1").arg(m_Findings.size()));
}

std::pair<QString, QString> AdjustmentWindow::FindingText(const TraverseFinding& f) const {
  const QString sight = FormatStationLabel(m_PreviewData, f.fromId) + " → " + FormatStationLabel(m_PreviewData, f.toId);
  const auto shot = [&] {
    const std::vector<TraverseMeasSet>* round = nullptr;
    if (f.sideIndex >= 0 && static_cast<std::size_t>(f.sideIndex) < m_PreviewData.sideShots.size())
      round = &m_PreviewData.sideShots[static_cast<std::size_t>(f.sideIndex)].rawSets;
    else if (f.legIndex >= 0 && static_cast<std::size_t>(f.legIndex) < m_PreviewData.legs.size()) {
      const TraverseLeg& leg = m_PreviewData.legs[static_cast<std::size_t>(f.legIndex)];
      round = f.backsight ? &leg.backsightRawSets : &leg.rawSets;
    }
    if (!round) return QString();
    const int number = f.setIndex < round->size() && (*round)[f.setIndex].setNo > 0 ? (*round)[f.setIndex].setNo : static_cast<int>(f.setIndex) + 1;
    return QString("set %1 %2").arg(number).arg(f.isF2 ? "F2" : "F1");
  };
  const QString seconds = FormatTableNumber(f.value, 1) + "″", length = FormatTableNumber(f.value, 3) + " " + UnitSuffix();
  const QString round = f.backsight ? " (backsight)" : "";
  switch (f.kind) {
    case Kind::HzSpread:
      return {"Hz spread " + seconds + " > " + FormatTableNumber(f.limit, 0) + "″",
              sight + round + "  ·  " + shot() + " farthest from mean"};
    case Kind::ZenithSpread:
      return {"Zenith spread " + seconds + " > " + FormatTableNumber(f.limit, 0) + "″",
              sight + round + "  ·  " + shot() + " farthest from mean"};
    case Kind::DistanceSpread:
      return {"Distance spread " + length + " > " + FormatTableNumber(f.limit, 3) + " " + UnitSuffix(),
              sight + round + "  ·  " + shot() + " farthest from mean"};
    case Kind::RodHeightChanged: return {"Rod height changes to " + length, sight + round + "  ·  at " + shot()};
    case Kind::PrismChanged:
      return {"Prism changes to " + FormatTableNumber(f.value, 4) + " " + UnitSuffix(), sight + round + "  ·  at " + shot()};
    case Kind::BothEndsDistance: return {"Ends disagree by " + length, sight + "  ·  distance there and back"};
    case Kind::BothEndsHeight: return {"Heights disagree by " + length, sight + "  ·  check HI, rod and prism"};
    case Kind::Residual: return {"Residual " + FormatTableNumber(f.value, 1) + "σ", sight + "  ·  does not fit the network"};
  }
  return {};
}

void AdjustmentWindow::OnFindingClicked(int index) {
  if (index < 0 || static_cast<std::size_t>(index) >= m_Findings.size()) return;
  const TraverseFinding f = m_Findings[static_cast<std::size_t>(index)];
  const bool oneShot = f.kind == Kind::HzSpread || f.kind == Kind::ZenithSpread || f.kind == Kind::DistanceSpread;
  ShowSight(f.fromId, f.toId, oneShot ? static_cast<int>(f.setIndex) : -1, f.isF2);
}

QStringList AdjustmentWindow::SightNote(int fromId, int toId) const {
  const TraverseData& data = m_PreviewData;
  QStringList lines{FormatStationLabel(data, fromId) + " → " + FormatStationLabel(data, toId)};
  const auto describe = [&](const std::vector<TraverseMeasSet>& round, bool hasDistance, double distance, bool isSlope) {
    if (ShotCount(round) > 0) lines << QString("%1 of %2 shots in use").arg(InUseCount(round)).arg(ShotCount(round));
    if (hasDistance) lines << QString("%1 %2 %3").arg(FormatTableNumber(distance, 3), UnitSuffix(), isSlope ? "slope" : "horizontal");
  };
  for (std::size_t li = 0; li < data.legs.size(); ++li) {
    const TraverseLeg& leg = data.legs[li];
    if (OccupiedStation(data, li) != fromId || leg.stationId != toId) continue;
    describe(leg.rawSets, leg.hasSlopeDist || leg.hasHorizDist, leg.hasSlopeDist ? leg.slopeDist : leg.horizDist, leg.hasSlopeDist);
    break;
  }
  for (const TraverseSideShot& shot : data.sideShots)
    if (shot.atStationId == fromId && shot.stationId == toId) {
      describe(shot.rawSets, shot.hasSlopeDist, shot.slopeDist, true);
      break;
    }
  for (const TraverseFinding& f : m_Findings)
    if ((f.fromId == fromId && f.toId == toId) || (f.fromId == toId && f.toId == fromId)) lines << FindingText(f).first;
  lines << "Click to see its shots";
  return lines;
}

void AdjustmentWindow::RefreshSetups() {
  const TraverseData& data = m_PreviewData;
  const TraverseReviewLimits limits = TraverseReviewLimitsFor(data.metersPerUnit);
  m_SetupList->clear();
  int shots = 0;
  for (const TraverseLeg& leg : data.legs) shots += ShotCount(leg.rawSets) + ShotCount(leg.backsightRawSets);
  for (const TraverseSideShot& shot : data.sideShots) shots += ShotCount(shot.rawSets);
  auto* all = new QListWidgetItem("All setups", m_SetupList);
  all->setData(Qt::UserRole, kAllSetups);
  all->setData(LsaNoteRole, Counted(static_cast<std::size_t>(shots), "shot", "shots"));
  if (m_SelectedSetup >= static_cast<int>(data.legs.size())) m_SelectedSetup = kAllSetups;
  std::set<int> countedSideSetups;
  for (std::size_t li = 0; li < data.legs.size(); ++li) {
    const TraverseLeg& leg = data.legs[li];
    const int at = OccupiedStation(data, li);
    const double worst = std::max(RoundCheck(leg.rawSets, limits).worst, RoundCheck(leg.backsightRawSets, limits).worst);
    LsaLevel level = LevelOfRatio(worst);
    for (const TraverseFinding& f : m_Findings)
      if (f.legIndex == static_cast<int>(li) || (f.kind == Kind::Residual && f.fromId == at)) level = std::max(level, LevelOf(f));
    int total = ShotCount(leg.rawSets) + ShotCount(leg.backsightRawSets);
    int inUse = InUseCount(leg.rawSets) + InUseCount(leg.backsightRawSets);
    if (countedSideSetups.insert(at).second) {
      for (const TraverseSideShot& shot : data.sideShots) {
        if (shot.atStationId != at) continue;
        total += ShotCount(shot.rawSets);
        inUse += InUseCount(shot.rawSets);
      }
    }
    const int off = total - inUse;
    auto* item = new QListWidgetItem(FormatStationLabel(data, at) + " → " + FormatStationLabel(data, leg.stationId), m_SetupList);
    item->setData(Qt::UserRole, static_cast<int>(li));
    item->setData(LsaNoteRole, Counted(static_cast<std::size_t>(total), "shot", "shots") + (off > 0 ? QString("  ·  %1 omitted").arg(off) : QString()));
    item->setData(LsaLevelRole, static_cast<int>(level));
    item->setData(LsaRatioRole, worst);
    item->setToolTip(QString("Setup at %1. The bar shows the largest leg or backsight spread as a percentage of its review limit.")
                         .arg(FormatStationLabel(data, at)));
    const bool first = li == 0, last = li + 1 == data.legs.size();
    item->setData(LsaRailRole, first && last ? 4 : first ? 1 : last ? 3 : 2);
  }
  for (int row = 0; row < m_SetupList->count(); ++row)
    if (m_SetupList->item(row)->data(Qt::UserRole).toInt() == m_SelectedSetup) m_SetupList->setCurrentRow(row);
}

void AdjustmentWindow::RefreshDashboard() {
  using Fit = LsaDashboardData::Fit;
  const TraverseData& data = m_PreviewData;
  const TraverseBracedInfo braced = AnalyzeBracedTraverse(data);
  LsaDashboardData shown;
  const bool network = HasNetwork(data);
  shown.mode = network ? "Network" : data.isClosedLoop ? "Closed loop" : data.hasEndCoordinates ? "Linked traverse"
               : braced.canAdjustAsNetwork ? "Braced traverse" : "Open traverse";
  int inUse = 0, total = 0;
  const auto count = [&](const std::vector<TraverseMeasSet>& round) { inUse += InUseCount(round); total += ShotCount(round); };
  for (const TraverseLeg& leg : data.legs) { count(leg.rawSets); count(leg.backsightRawSets); }
  for (const TraverseSideShot& shot : data.sideShots) count(shot.rawSets);
  shown.modeDetail = network
      ? Counted(data.networkAngles.size() + data.networkDists.size() + data.networkAzimuths.size() + data.networkElevDiffs.size() +
                    data.networkZeniths.size() + data.networkDirections.size(), "measurement", "measurements")
      : Counted(data.legs.size(), "setup", "setups");
  if (total > 0) shown.modeDetail += inUse == total ? QString("  ·  %1 shots").arg(total) : QString("  ·  %1 of %2 shots in use").arg(inUse).arg(total);
  if (data.closureValid) {
    shown.modeNote = data.closureLinear > 1e-6
        ? QString("Closes %1 %2  ·  1:%3").arg(FormatTableNumber(data.closureLinear, 4), UnitSuffix(), FormatTableNumber(data.closurePrecision, 0))
        : QString("Closes exactly");
  } else if (braced.canAdjustAsNetwork) {
    QStringList checks;
    if (braced.braceStationCount > 0) checks << Counted(static_cast<std::size_t>(braced.braceStationCount), "tie point", "tie points");
    if (braced.reciprocalBacksightCount > 0)
      checks << Counted(static_cast<std::size_t>(braced.reciprocalBacksightCount), "return shot", "return shots");
    shown.modeNote = checks.join("  ·  ");
  } else if (!network) {
    shown.modeNote = data.legs.empty() ? "Import a raw file to begin" : "Nothing to close on";
  }

  const TraverseReviewLimits limits = TraverseReviewLimitsFor(data.metersPerUnit);
  shown.spreads[0] = {"Horizontal spread", "″", 1, limits.hzSec, {}};
  shown.spreads[1] = {"Zenith spread", "″", 1, limits.vaSec, {}};
  shown.spreads[2] = {"Distance spread", " " + UnitSuffix(), 4, limits.dist, {}};
  for (std::size_t li = 0; li < data.legs.size(); ++li) {
    const TraverseLeg& leg = data.legs[li];
    const RoundCheck forward(leg.rawSets, limits), back(leg.backsightRawSets, limits);
    const QString setup = FormatStationLabel(data, OccupiedStation(data, li));
    const auto add = [&](int card, const RoundCheck::Spread& foresight, const RoundCheck::Spread& backsight) {
      if (foresight.count < 2 && backsight.count < 2) return;
      const bool useBack = backsight.count >= 2 && (foresight.count < 2 || backsight.width > foresight.width);
      const double value = useBack ? backsight.width : foresight.width;
      shown.spreads[card].bars.push_back({static_cast<int>(li), setup + (useBack ? " backsight" : " foresight"),
                                         value, LevelOfRatio(value / shown.spreads[card].limit)});
    };
    add(0, forward.hz, back.hz);
    add(1, forward.va, back.va);
    add(2, forward.dist, back.dist);
  }

  const LsaResult& result = m_State.traverseLsaResult;
  if (IsBusy()) {
    shown.fit = Fit::Running;
    shown.fitNote = "Solving the network";
  } else if (m_State.traverseLsaComputed && result.ok) {
    const LsaChiSquare& test = result.chiSquare;
    shown.fit = !test.evaluated ? Fit::Unrated : test.passed ? Fit::Passed : test.exceededUpper ? Fit::Loose : Fit::Tight;
    shown.sigma0 = result.refStdDev;
    shown.lower = test.lowerFactor;
    shown.upper = test.upperFactor;
    shown.flagged = static_cast<int>(std::count_if(result.measResiduals.begin(), result.measResiduals.end(), [](const LsaMeasResidual& r) { return r.flagged; }));
    shown.fitNote = test.evaluated ? QString("expected %1–%2  ·  %3").arg(FormatTableNumber(test.lowerFactor, 2), FormatTableNumber(test.upperFactor, 2),
                                         Counted(static_cast<std::size_t>(std::max(0, result.redundancy)), "spare measurement", "spare measurements"))
                                   : QString("No statistical fit test");
  } else if (m_State.traverseLsaComputed) {
    shown.fit = Fit::Failed;
    shown.fitNote = QString::fromUtf8(result.message.c_str());
  } else if (CanAdjust()) {
    shown.fit = Fit::Ready;
    shown.fitNote = "Click here or press F5";
  } else {
    shown.fitNote = data.legs.empty() ? "No observations yet" : "Close the loop, hold an end point, or shoot ties";
  }
  shown.history = m_FitHistory;
  m_Dashboard->SetData(shown);
}

bool AdjustmentWindow::CanAdjust() const {
  return m_PreviewData.isClosedLoop || m_PreviewData.hasEndCoordinates || !m_PreviewData.networkDists.empty() ||
         !m_PreviewData.networkAngles.empty() || !m_PreviewData.networkDirections.empty() ||
         !m_PreviewData.networkAzimuths.empty() || !m_PreviewData.networkElevDiffs.empty() ||
         !m_PreviewData.networkZeniths.empty() || AnalyzeBracedTraverse(m_PreviewData).canAdjustAsNetwork;
}

// ---------------------------------------------------------------- edits on selected shots

void AdjustmentWindow::UpdateShotActions() {
  const int count = static_cast<int>(SelectedShots().size());
  const bool free = !IsBusy();
  m_ShotBar->setCurrentIndex(count > 0 ? 1 : 0);
  m_SelectedCount->setText(QString("%1 selected").arg(count));
  m_AddRawObsButton->setEnabled(free && !m_PreviewData.legs.empty());
  m_EnableAllObsButton->setEnabled(free);
  m_ViewRawSourceAction->setEnabled(!m_Data.rawSourceFiles.empty());
  m_RemoveRawObsAction->setEnabled(free && count > 0);
  for (QPushButton* button : {m_OmitSelectedBtn, m_IncludeSelectedBtn, m_EditShotsButton})
    button->setEnabled(free && count > 0);
}

/// Reduces a leg or side shot again after its shots changed.
void AdjustmentWindow::ReduceParent(int role, std::size_t parent) {
  if ((role == kObsLeg || role == kObsBacksight) && parent < m_Data.legs.size()) {
    TraverseLeg& leg = m_Data.legs[parent];
    if (!leg.rawSets.empty()) { ReduceLegFromSets(leg); return; }
    leg.hasFace1 = leg.hasFace2 = leg.hasHorizAngle = leg.hasVertAngle = leg.hasSlopeDist = false;
    leg.hasPrismConstant = leg.hasTargetHeight = false;
    leg.prismConstant = leg.targetHeight = 0.0;
  } else if (role == kObsSide && parent < m_Data.sideShots.size()) {
    TraverseSideShot& shot = m_Data.sideShots[parent];
    if (!shot.rawSets.empty()) { ReduceSideShotFromSets(shot); return; }
    shot.hasHorizAngle = shot.hasVertAngle = shot.hasSlopeDist = false;
    shot.hasPrismConstant = shot.hasTargetHeight = false;
    shot.prismConstant = shot.targetHeight = 0.0;
  }
}

/// Runs \p change on every selected shot, then takes the edit as one step.
void AdjustmentWindow::EditSelectedShots(const QString& label, const std::function<void(const ShotKey&, TraverseMeasSet&)>& change) {
  if (IsBusy()) return;
  const std::vector<ShotKey> shots = SelectedShots();
  if (shots.empty()) { statusBar()->showMessage("Select one or more shots first."); return; }
  QString error;
  if (!ParseEditor(error)) { statusBar()->showMessage("Fix the commands first: " + error); return; }
  std::set<std::pair<int, std::size_t>> touched;
  for (const ShotKey& shot : shots) {
    auto* round = RoundOf(shot);
    if (!round || shot.set >= round->size()) continue;
    change(shot, (*round)[shot.set]);
    touched.insert({shot.role, shot.parent});
  }
  for (const auto& [role, parent] : touched) {
    auto& round = *RoundOf({role, parent, 0, false});
    round.erase(std::remove_if(round.begin(), round.end(), [](const TraverseMeasSet& set) {
      return !set.hasF1 && !set.hasF2;
    }), round.end());
    ReduceParent(role, parent);
  }
  CommitEdit(label.arg(Counted(shots.size(), "shot", "shots")));
}

void AdjustmentWindow::BatchSetObservationFlag(bool isUseZ, bool value) {
  EditSelectedShots(isUseZ ? (value ? "Using Z on %1" : "Ignoring Z on %1") : (value ? "Included %1" : "Omitted %1"),
                    [=](const ShotKey& shot, TraverseMeasSet& set) {
    if (isUseZ) (shot.isF2 ? set.f2UseZ : set.f1UseZ) = value;
    else (shot.isF2 ? set.f2Enabled : set.f1Enabled) = value;
  });
}

void AdjustmentWindow::BatchPromptObservationValue(int kind) {
  const auto rows = m_RawObservations->selectionModel()->selectedRows();
  if (IsBusy() || rows.isEmpty()) return;
  constexpr int columns[] = {9, 10, 11};
  const auto* current = m_RawObservations->item(rows.front().row(), columns[kind]);
  const QString titles[] = {"Set instrument height (HI)", "Set rod height (HT)", "Set prism constant (PC)"};
  const QString prompt = QString("%1 in %2 for %3. Leave it empty to clear it.%4")
      .arg(kind == 0 ? "HI" : kind == 1 ? "HT" : "PC", UnitSuffix(), Counted(static_cast<std::size_t>(rows.size()), "shot", "shots"),
           kind == 2 ? "\nMillimetres work too: -17mm" : "");
  bool accepted = false;
  const QString text = QInputDialog::getText(this, titles[kind], prompt, QLineEdit::Normal, current ? current->text() : QString(), &accepted).trimmed();
  if (!accepted) return;
  double value = 0.0;
  const bool has = !text.isEmpty();
  if (has && !ParseLength(text, kind == 2, &value)) { statusBar()->showMessage("That is not a number."); return; }
  const QString label = QString("%1 %2 on %3").arg(kind == 0 ? "HI" : kind == 1 ? "HT" : "PC", has ? FormatTableNumber(value, 4) : QString("cleared"), "%1");
  EditSelectedShots(label, [=](const ShotKey& shot, TraverseMeasSet& set) {
      if (kind == 0) {
        (shot.isF2 ? set.hasF2InstrumentHeight : set.hasF1InstrumentHeight) = has;
        (shot.isF2 ? set.f2InstrumentHeight : set.f1InstrumentHeight) = value;
      } else if (kind == 1) {
        (shot.isF2 ? set.hasF2TargetHeight : set.hasF1TargetHeight) = has;
        (shot.isF2 ? set.f2TargetHeight : set.f1TargetHeight) = value;
      } else {
        (shot.isF2 ? set.hasF2PrismConstant : set.hasF1PrismConstant) = has;
        (shot.isF2 ? set.f2PrismConstant : set.f1PrismConstant) = value;
      }
  });
}

/// A length in the traverse's unit, or with an "mm" suffix where \p allowMillimetres.
bool AdjustmentWindow::ParseLength(QString text, bool allowMillimetres, double* value) const {
  double factor = 1.0;
  if (allowMillimetres && text.endsWith("mm", Qt::CaseInsensitive)) {
    text.chop(2);
    factor = 0.001 / (m_PreviewData.metersPerUnit > 0.0 ? m_PreviewData.metersPerUnit : 0.3048);
  }
  bool ok = false;
  *value = text.trimmed().toDouble(&ok) * factor;
  return ok && std::isfinite(*value);
}

void AdjustmentWindow::RemoveSelectedRawObservation() {
  EditSelectedShots("Removed %1", [](const ShotKey& shot, TraverseMeasSet& set) {
    TraverseMeasSet none;
    if (shot.isF2) {
      set.hasF2 = false; set.f2Enabled = none.f2Enabled; set.f2UseZ = none.f2UseZ; set.f2SourceLine = 0;
      set.f2HzDec = none.f2HzDec; set.f2VaDec = none.f2VaDec; set.f2Sd = 0.0;
      set.hasF2TargetHeight = false; set.f2TargetHeight = 0.0;
      set.hasF2PrismConstant = false; set.f2PrismConstant = 0.0;
    } else {
      set.hasF1 = false; set.f1Enabled = none.f1Enabled; set.f1UseZ = none.f1UseZ; set.f1SourceLine = 0;
      set.f1HzDec = none.f1HzDec; set.f1VaDec = none.f1VaDec; set.f1Sd = 0.0;
      set.hasF1TargetHeight = false; set.f1TargetHeight = 0.0;
      set.hasF1PrismConstant = false; set.f1PrismConstant = 0.0;
    }
  });
}

void AdjustmentWindow::EnableAllObservations() {
  if (IsBusy()) return;
  QString error;
  if (!ParseEditor(error)) { statusBar()->showMessage("Fix the commands first: " + error); return; }
  const auto restore = [](std::vector<TraverseMeasSet>& round) {
    for (TraverseMeasSet& set : round) set.f1Enabled = set.f2Enabled = set.f1UseZ = set.f2UseZ = true;
  };
  for (std::size_t i = 0; i < m_Data.legs.size(); ++i) {
    restore(m_Data.legs[i].rawSets);
    restore(m_Data.legs[i].backsightRawSets);
    if (!m_Data.legs[i].rawSets.empty()) ReduceParent(kObsLeg, i);
  }
  for (std::size_t i = 0; i < m_Data.sideShots.size(); ++i) {
    restore(m_Data.sideShots[i].rawSets);
    if (!m_Data.sideShots[i].rawSets.empty()) ReduceParent(kObsSide, i);
  }
  CommitEdit("Restored every shot");
}

// ---------------------------------------------------------------- one step per edit

void AdjustmentWindow::CommitEdit(const QString& label) {
  ShowData(label, true);
  RecordEdit(label);
}

/// Puts the traverse on screen as the text, tables and plan, and tells the user what happened.
void AdjustmentWindow::ShowData(const QString& toast, bool canUndo) {
  if (m_State.traverseLsaComputed && m_State.traverseLsaResult.ok) m_FitBefore = m_State.traverseLsaResult.refStdDev;
  m_Editor->setPlainText(QString::fromUtf8(SerializeTraverseCommandText(m_Data, m_Weights).c_str()));
  m_SourceText = m_Editor->toPlainText();
  m_Imported = true;
  InvalidateResult();
  SetBusy(false);
  setWindowModified(HasUnsavedChanges());
  ValidateNow();
  m_ToastText = toast;
  m_Toast->Show(toast, canUndo);
  TriggerAutoAdjustIfEnabled();
}

void AdjustmentWindow::RecordEdit(const QString& label) {
  if (!m_Edits.empty()) m_Edits.resize(m_EditAt + 1);
  EditStep step;
  step.label = label;
  step.data = m_Data;
  step.weights = m_Weights;
  // Raw files only ever get added, so the same number of them is the same files.
  const bool same = !m_Edits.empty() && m_Edits.back().sources->size() == step.data.rawSourceFiles.size();
  step.sources = same ? m_Edits.back().sources
                      : std::make_shared<const std::vector<TraverseData::RawSourceFile>>(std::move(step.data.rawSourceFiles));
  step.data.rawSourceFiles.clear();
  m_Edits.push_back(std::move(step));
  if (m_Edits.size() > kUndoLimit) m_Edits.erase(m_Edits.begin());
  m_EditAt = m_Edits.size() - 1;
  UpdateUndoActions();
}

void AdjustmentWindow::ResetEdits() {
  m_Edits.clear();
  m_EditAt = 0;
  RecordEdit({});
}

void AdjustmentWindow::UpdateUndoActions() {
  const bool canUndo = m_EditAt > 0, canRedo = m_EditAt + 1 < m_Edits.size();
  m_UndoAction->setEnabled(!IsBusy() && canUndo);
  m_RedoAction->setEnabled(!IsBusy() && canRedo);
  m_UndoAction->setToolTip(canUndo ? "Undo: " + m_Edits[m_EditAt].label + " (Ctrl+Z)" : QString("Nothing to undo"));
  m_RedoAction->setToolTip(canRedo ? "Redo: " + m_Edits[m_EditAt + 1].label + " (Ctrl+Y)" : QString("Nothing to redo"));
}

void AdjustmentWindow::StepEdits(bool back) {
  if (IsBusy()) return;
  QString error;
  if (!ParseEditor(error)) { statusBar()->showMessage("Fix the commands first: " + error); return; }  // typed text becomes a step of its own
  if (back ? m_EditAt == 0 : m_EditAt + 1 >= m_Edits.size()) return;
  const QString label = m_Edits[back ? m_EditAt : m_EditAt + 1].label;
  m_EditAt = back ? m_EditAt - 1 : m_EditAt + 1;
  const EditStep& step = m_Edits[m_EditAt];
  const LsaWeights was = m_Weights;
  m_Data = step.data;
  m_Data.rawSourceFiles = *step.sources;
  m_Weights = step.weights;
  ApplyOptionsToData();  // curvature and refraction are the window's settings, not steps
  RefreshUneditedSettings(was);
  SyncDimensionChips();
  RefreshImportedFiles();
  RefreshRawSourceView();
  ShowData((back ? "Undid: " : "Redid: ") + label, false);
  if (m_EditAt == 0) m_FitBefore = 0.0;
  UpdateUndoActions();
}
