// Issue #785 — a merge (PR #680) deleted eight command handlers from CadCommands.cpp while leaving
// their rows in the command registry untouched. The registry is what HELP, the fuzzy matcher and
// autocomplete read, so nothing about the drawing looked wrong; the only symptom was that typing
// e.g. PROJECTSETTINGS produced no error and no effect. That shape of bug — a registry row with no
// code behind it any more — is invisible to every other test, which calls commands by name and
// would not notice `log` staying empty.
//
// This test enumerates the live registry (`RegisteredCommandPrimariesForTest`, which reads the same
// `kRegistry` table HELP does) and runs each primary, bare, through the real command-line entry
// point (`ProcessCommandLineSubmit`) on a freshly constructed `AppCommandState` — the same thing a
// user does the first time they type a command's name. A command that is implemented always leaves
// some trace: a prompt, a usage message, or an observable state change. A command whose handler was
// quietly deleted leaves nothing.
//
// Linked into GoSurveySnapTests: needs gosurvey_domain for ProcessCommandLineSubmit / CadCommands.cpp.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "CadCommands.hpp"

namespace {

/// Commands that legitimately produce no log line and no detectable state change from a bare,
/// argument-less invocation on a blank drawing — they only raise a UI flag that a human reads on
/// screen, or they need a selection/typed argument to do anything observable at all. Each entry
/// names the reason so a future reviewer can tell "known no-op" from "regression."
const std::set<std::string>& SilentByDesign() {
  static const std::set<std::string> s = {
      // Opens the PDF viewer's Split dialog on the focused viewer; nothing to report if no PDF
      // viewer is focused on a blank drawing (REQ-389).
      "pdfsplit",
      // Sets `st.pendingZoomExtents`, consumed by the next viewport frame — a real, silent state
      // change this test's `HasAnyEffect` does not look at (it only checks `log` and `st.active`).
      "zoomextents",
  };
  return s;
}

bool HasAnyEffect(AppCommandState& before, AppCommandState& st, const std::vector<std::string>& log) {
  if (!log.empty())
    return true;
  // A handler that changes `st.active` (starts an interactive tool) without logging anything is
  // still a handler, not a no-op.
  return st.active != before.active || st.blockEditPickerOpen != before.blockEditPickerOpen;
}

} // namespace

TEST_CASE("every registered command leaves a trace when typed bare", "[commands][registry][issue785]") {
  const std::vector<std::string> primaries = RegisteredCommandPrimariesForTest();
  REQUIRE(primaries.size() > 100); // sanity: the registry itself did not go missing

  std::vector<std::string> silentRegressions;
  for (const std::string& primary : primaries) {
    if (SilentByDesign().count(primary) != 0)
      continue;

    AppCommandState st;
    AppCommandState before;
    std::vector<std::string> log;
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", primary.c_str());
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);

    if (!HasAnyEffect(before, st, log))
      silentRegressions.push_back(primary);
  }

  std::string joined;
  for (const std::string& s : silentRegressions)
    joined += s + " ";
  INFO("Commands registered but producing no effect when typed bare (merge-dropped handler?): " << joined);
  CHECK(silentRegressions.empty());
}

TEST_CASE("Block commands reject invalid numeric fields before changing the drawing", "[commands][issue1658]") {
  AppCommandState st;
  st.documents.resize(1);
  st.activeDrawingIdx = 0;
  std::vector<std::string> log;
  const auto submit = [&](std::string command) {
    log.clear();
    ProcessCommandLineSubmit(command.data(), static_cast<int>(command.size() + 1), st, log);
  };

  submit("MKLINE +1e0, 2.5, -3, 4");
  REQUIRE(st.drawing.lineCount() == 1);
  submit("SELLINE");
  submit("BLOCK Shape, 1, 2, RETAIN, 3");
  REQUIRE(st.drawing.blockDefs.size() == 1);
  for (const char* command : {"INSERT Shape, 5, 6", "INSERT Shape, 5, 6, 2, 3"}) {
    CAPTURE(command);
    submit(command);
    REQUIRE(st.drawing.cadBlockRefs.size() == 1);
    CHECK(st.drawing.cadBlockRefs.front().xf.rotZ == 0.0);
    CHECK_FALSE(std::signbit(st.drawing.cadBlockRefs.front().xf.rotZ));
    submit("UNDO");
    REQUIRE(st.drawing.cadBlockRefs.empty());
  }
  submit("INSERT Shape, 5, 6, 2, 3, 15, 4, 7");
  REQUIRE(st.drawing.cadBlockRefs.size() == 1);
  submit("MKLINE 0,0,1,1");
  submit("UNDO");
  REQUIRE(st.drawing.lineCount() == 1);
  submit("SELBLOCK");
  submit("COPYCLIP");
  REQUIRE(st.clipboard.content.cadBlockRefs.size() == 1);

  const auto lines = st.drawing.userLinesFlat;
  const auto xf = st.drawing.cadBlockRefs.front().xf;
  const auto undoDepth = st.documents.front().undoStack.size();
  const auto redoDepth = st.documents.front().redoStack.size();
  REQUIRE(undoDepth > 0);
  REQUIRE(redoDepth > 0);

  // Each marker identifies a numeric field to exercise independently.
  for (const std::string format : {
           "MKLINE @,@,@,@", "BLOCK Other,@,@,CONVERT,@", "-BLOCK Other,@,@,CONVERT,@",
           "INSERT Shape,@,@,@,@,@,@,@", "MOVESEL @,@", "COPYSEL @,@", "ROTATESEL @,@,@",
           "SCALESEL @,@,@", "MIRRORSEL @,@,@,@", "PASTEBLOCK @,@"}) {
    for (size_t pos = format.find('@'); pos != std::string::npos; pos = format.find('@', pos + 1)) {
      for (const std::string invalid : {"nan", "+inf", "-inf", "1junk", "1e100"}) {
        std::string command = format;
        for (char& c : command) {
          if (c == '@')
            c = '1';
        }
        command.replace(pos, 1, invalid);
        CAPTURE(command);
        submit(command);
        REQUIRE_FALSE(log.empty());
        CHECK(log.back().find("must be numbers") != std::string::npos);
        CHECK(st.drawing.userLinesFlat == lines);
        CHECK(st.drawing.blockDefs.size() == 1);
        REQUIRE(st.drawing.cadBlockRefs.size() == 1);
        const auto& current = st.drawing.cadBlockRefs.front().xf;
        CHECK(current.x == xf.x);
        CHECK(current.y == xf.y);
        CHECK(current.z == xf.z);
        CHECK(current.sx == xf.sx);
        CHECK(current.sy == xf.sy);
        CHECK(current.sz == xf.sz);
        CHECK(current.rotZ == xf.rotZ);
        CHECK(st.documents.front().undoStack.size() == undoDepth);
        CHECK(st.documents.front().redoStack.size() == redoDepth);
      }
    }
  }

  for (const char* command : {"INSERT Shape, nan", "INSERT Shape, 5, 6, nan", "PASTEBLOCK nan"}) {
    CAPTURE(command);
    submit(command);
    CHECK(st.drawing.cadBlockRefs.size() == 1);
    CHECK(st.documents.front().undoStack.size() == undoDepth);
    CHECK(st.documents.front().redoStack.size() == redoDepth);
  }
}

TEST_CASE("BLOCK treats a blank mode as CONVERT and rejects an unknown one", "[commands][issue1663][block][undo]") {
  AppCommandState st;
  st.documents.resize(1);
  st.activeDrawingIdx = 0;
  std::vector<std::string> log;
  const auto submit = [&](std::string command) {
    log.clear();
    ProcessCommandLineSubmit(command.data(), static_cast<int>(command.size() + 1), st, log);
  };
  const auto checkUnchanged = [&](const auto& lines, size_t undoDepth, size_t redoDepth) {
    CHECK(st.drawing.userLinesFlat == lines);
    CHECK(st.drawing.blockDefs.empty());
    CHECK(st.drawing.cadBlockRefs.empty());
    CHECK(st.drawing.cadBlockRefAttrs.empty());
    REQUIRE(st.selection.size() == 1);
    CHECK(st.selection.front().type == SelectedEntity::Type::LineSeg);
    CHECK(st.documents.front().undoStack.size() == undoDepth);
    CHECK(st.documents.front().redoStack.size() == redoDepth);
  };

  // An extra line that is undone leaves a redo entry, so a stray undo snapshot would also show there.
  submit("MKLINE 1,2, 3,4");
  submit("MKLINE 0,0, 1,1");
  submit("UNDO");
  REQUIRE(st.drawing.lineCount() == 1);
  submit("SELLINE");
  REQUIRE(st.selection.size() == 1);
  const auto lines = st.drawing.userLinesFlat;
  const auto undoDepth = st.documents.front().undoStack.size();
  const auto redoDepth = st.documents.front().redoStack.size();
  REQUIRE(undoDepth > 0);
  REQUIRE(redoDepth > 0);

  SECTION("Omitted, blank and explicit CONVERT all replace the source with one reference") {
    const std::string command = GENERATE(as<std::string>{}, "BLOCK A,0,0", "BLOCK A,0,0,", "BLOCK A,0,0,   ", "BLOCK A,0,0,,0",
                                         "BLOCK A,0,0,  ,5", "-BLOCK A,0,0,,0", "BLOCK A,0,0,Convert");
    CAPTURE(command);
    submit(command);
    REQUIRE(st.drawing.blockDefs.size() == 1);
    CHECK(st.drawing.blockDefs.front().content.lineCount() == 1);
    CHECK(st.drawing.lineCount() == 0);
    CHECK(st.drawing.cadBlockRefs.size() == 1);
    CHECK(st.documents.front().undoStack.size() == undoDepth + 1);
    submit("UNDO");
    CHECK(st.drawing.userLinesFlat == lines);
    CHECK(st.drawing.blockDefs.empty());
    CHECK(st.drawing.cadBlockRefs.empty());
  }

  SECTION("RETAIN keeps the source and inserts nothing") {
    submit("BLOCK A,0,0,retain");
    CHECK(st.drawing.blockDefs.size() == 1);
    CHECK(st.drawing.userLinesFlat == lines);
    CHECK(st.drawing.cadBlockRefs.empty());
  }

  SECTION("DELETE erases the source and inserts nothing") {
    submit("BLOCK A,0,0,Delete,0");
    CHECK(st.drawing.blockDefs.size() == 1);
    CHECK(st.drawing.lineCount() == 0);
    CHECK(st.drawing.cadBlockRefs.empty());
  }

  SECTION("An unrecognized mode changes neither the drawing nor undo history") {
    const std::string command = GENERATE(as<std::string>{}, "BLOCK A,0,0,bogus", "BLOCK A,0,0,bogus,0", "-BLOCK A,0,0,bogus",
                                         "BLOCK A,0,0,conv", "BLOCK A,0,0,converts", "BLOCK A,0,0,0");
    CAPTURE(command);
    submit(command);
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().find("unknown mode") != std::string::npos);
    checkUnchanged(lines, undoDepth, redoDepth);
  }
}

TEST_CASE("BLOCKREDEF rejects circular references before recording an edit", "[issue1655][block][undo]") {
  AppCommandState st;
  st.documents.resize(1);
  st.activeDrawingIdx = 0;
  std::vector<std::string> log;
  const auto submit = [&](std::string command) {
    log.clear();
    ProcessCommandLineSubmit(command.data(), static_cast<int>(command.size() + 1), st, log);
  };

  submit("MKLINE 1,2, 3,4");
  submit("SELLINE");
  submit("BLOCK Host, 1, 2, RETAIN");
  submit("MAKEBLOCK Middle");
  submit("MAKEBLOCK Child");
  REQUIRE(st.drawing.blockDefs.size() == 3);

  bool expectCycle = true;
  SECTION("Direct reference with case-insensitive lookup") {
    submit("INSERT Host, 10, 20");
  }
  SECTION("Indirect reference through two definitions") {
    submit("BLOCKNEST Child, Middle");
    submit("BLOCKNEST Middle, Host");
    submit("INSERT Child, 10, 20");
  }
  SECTION("Acyclic reference is accepted") {
    expectCycle = false;
    submit("INSERT Child, 10, 20");
  }
  REQUIRE(st.drawing.cadBlockRefs.size() == 1);

  submit("MKLINE 8,9, 10,11");
  submit("UNDO");
  st.selection.clear();
  submit("SELBLOCK");
  const auto before = st.drawing.blockDefs;
  const auto undoDepth = st.documents.front().undoStack.size();
  const auto redoDepth = st.documents.front().redoStack.size();
  REQUIRE(undoDepth > 0);
  REQUIRE(redoDepth > 0);

  submit("BLOCKREDEF host, 4, 5");
  const auto& after = st.drawing.blockDefs;
  REQUIRE(after.size() == before.size());
  if (expectCycle) {
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().find("circular reference") != std::string::npos);
    for (size_t i = 0; i < before.size(); ++i) {
      CHECK(after[i].name == before[i].name);
      CHECK(after[i].baseX == before[i].baseX);
      CHECK(after[i].baseY == before[i].baseY);
      CHECK(after[i].baseZ == before[i].baseZ);
      CHECK(after[i].content.userLinesFlat == before[i].content.userLinesFlat);
      REQUIRE(after[i].content.nested.size() == before[i].content.nested.size());
      for (size_t j = 0; j < before[i].content.nested.size(); ++j)
        CHECK(after[i].content.nested[j].defName == before[i].content.nested[j].defName);
    }
    CHECK(st.documents.front().undoStack.size() == undoDepth);
    CHECK(st.documents.front().redoStack.size() == redoDepth);
  } else {
    REQUIRE(after.front().content.nested.size() == 1);
    CHECK(after.front().content.nested.front().defName == "Child");
    CHECK(st.documents.front().undoStack.size() == undoDepth + 1);
    CHECK(st.documents.front().redoStack.empty());
  }
}

TEST_CASE("Block cycle detection follows shared dependencies without exhausting the walk budget", "[issue1655][block]") {
  std::vector<CadBlockDefinition> defs(19);
  for (size_t i = 0; i < defs.size(); ++i)
    defs[i].name = "Block" + std::to_string(i);

  defs[0].content.nested.push_back({defs.back().name});
  for (size_t i = 0; i < defs.size() - 2; ++i) {
    defs[i].content.nested.push_back({defs[i + 1].name});
    defs[i].content.nested.push_back({defs[i + 1].name});
  }
  CHECK(CadBlockWouldCycle(defs, defs.back().name, defs.front().name));
  CHECK_FALSE(CadBlockWouldCycle(defs, "Unrelated", defs.front().name));
}

TEST_CASE("Block authoring commands each undo and redo one edit", "[issue1659][block][undo]") {
  AppCommandState st;
  st.documents.resize(1);
  st.activeDrawingIdx = 0;
  std::vector<std::string> log;
  const auto submit = [&](std::string command) {
    ProcessCommandLineSubmit(command.data(), static_cast<int>(command.size() + 1), st, log);
  };

  CadBlockDefinition host;
  host.name = "Host";
  host.units = "feet";
  st.drawing.blockDefs.push_back(host);
  CadBlockDefinition child;
  child.name = "Child";
  st.drawing.blockDefs.push_back(child);

  const auto checkUndoRedo = [&](const char* edit, const char* rejected, const auto& checkState) {
    const auto before = CadActiveUndoStackSize(st);
    submit(edit);
    REQUIRE(CadActiveUndoStackSize(st) == before + 1);
    checkState(true);
    submit("UNDO");
    REQUIRE(CadActiveUndoStackSize(st) == before);
    checkState(false);
    REQUIRE(CanRedo(st));
    submit(rejected);
    CHECK(CadActiveUndoStackSize(st) == before);
    checkState(false);
    REQUIRE(CanRedo(st));
    submit("REDO");
    REQUIRE(CadActiveUndoStackSize(st) == before + 1);
    checkState(true);
  };

  SECTION("Visibility and parameter edits span all selected references") {
    submit("INSERT Host, 0, 0");
    submit("INSERT Host, 10, 0");
    REQUIRE(st.drawing.cadBlockRefs.size() == 2);
    const auto selectBoth = [&] {
      st.selection = {{SelectedEntity::Type::BlockRef, 0}, {SelectedEntity::Type::BlockRef, 1}};
    };
    selectBoth();
    checkUndoRedo("BSETVIS Open", "BSETVIS Closed", [&](bool edited) {
      REQUIRE(st.drawing.cadBlockRefs.size() == 2);
      for (const auto& ref : st.drawing.cadBlockRefs)
        CHECK(ref.visState == (edited ? "Open" : ""));
    });
    selectBoth();
    checkUndoRedo("BSETPARAM Width, 2", "BSETPARAM Width, invalid", [&](bool edited) {
      REQUIRE(st.drawing.cadBlockRefs.size() == 2);
      for (const auto& ref : st.drawing.cadBlockRefs) {
        CHECK(ref.visState == "Open");
        REQUIRE(ref.paramState.size() == (edited ? 1 : 0));
        if (edited) {
          CHECK(ref.paramState.front().name == "Width");
          CHECK(ref.paramState.front().value == 2.f);
        }
      }
    });
    const auto before = CadActiveUndoStackSize(st);
    submit("BSETPARAM Width, 3");  // Undo/Redo cleared selection.
    selectBoth();
    submit("BSETPARAM width, 2");
    submit("BSETVIS Open");
    CHECK(CadActiveUndoStackSize(st) == before);
  }

  SECTION("Nesting and units edits preserve earlier definition changes") {
    checkUndoRedo("BLOCKNEST Host, Child", "BLOCKNEST Host, Host", [&](bool edited) {
      const auto& nested = st.drawing.blockDefs.front().content.nested;
      REQUIRE(nested.size() == (edited ? 1 : 0));
      if (edited)
        CHECK(nested.front().defName == "Child");
    });
    checkUndoRedo("BLOCKUNITS Host, inches", "BLOCKUNITS Missing, inches", [&](bool edited) {
      const auto& def = st.drawing.blockDefs.front();
      CHECK(def.units == (edited ? "inches" : "feet"));
      REQUIRE(def.content.nested.size() == 1);
      CHECK(def.content.nested.front().defName == "Child");
    });
    const auto before = CadActiveUndoStackSize(st);
    submit("BLOCKUNITS Host, inches");
    CHECK(CadActiveUndoStackSize(st) == before);
  }

  SECTION("Attribute and geometry edits undo independently inside BEDIT") {
    submit("BEDIT Host");
    REQUIRE(st.blockEditActive);
    checkUndoRedo("ATTDEF ID, Number, n", "ATTDEF ID, Number, n, bad, 0", [&](bool edited) {
      const auto& attrs = st.drawing.blockDefs.front().attrDefs;
      REQUIRE(attrs.size() == (edited ? 1 : 0));
      if (edited)
        CHECK(attrs.front().tag == "ID");
    });
    checkUndoRedo("BEDITADD LINE, 0, 1, 2, 3", "BEDITADD LINE, 0, bad, 2, 3", [&](bool edited) {
      CHECK(st.blockEditActive);
      REQUIRE(st.drawing.blockDefs.front().attrDefs.size() == 1);
      CHECK(st.drawing.blockDefs.front().attrDefs.front().tag == "ID");
      CHECK(st.drawing.lineCount() == (edited ? 1 : 0));
    });
  }
}

TEST_CASE("BSAVEAS updates the discard snapshot and preserves distinct definitions",
          "[issue1657][block][bedit][bsaveas]") {
  AppCommandState st;
  st.documents.resize(1);
  st.activeDrawingIdx = 0;
  std::vector<std::string> log;
  const auto submit = [&](std::string command) {
    ProcessCommandLineSubmit(command.data(), static_cast<int>(command.size() + 1), st, log);
  };
  const auto countNamed = [&](const char* name) {
    int count = 0;
    for (const auto& def : st.drawing.blockDefs) {
      if (CadBlockEqCi(def.name, name))
        ++count;
    }
    return count;
  };
  const auto findDef = [&](const char* name) -> const CadBlockDefinition& {
    const int idx = CadBlockFindDef(st.drawing.blockDefs, name);
    REQUIRE(idx >= 0);
    return st.drawing.blockDefs[static_cast<size_t>(idx)];
  };

  CadBlockDefinition defA;
  defA.name = "A";
  defA.id = 42;
  defA.content.pushLine({0, 0, 0, 1, 0, 0});
  st.drawing.blockDefs.push_back(std::move(defA));

  SECTION("BEDIT A, BSAVEAS B, BCLOSE DISCARD keeps A and B distinct and named") {
    submit("BEDIT A");
    REQUIRE(st.blockEditActive);
    REQUIRE(st.blockEditorName == "A");
    const size_t defsAfterBedit = st.drawing.blockDefs.size();

    submit("BSAVEAS B");
    REQUIRE(st.blockEditorName == "B");
    CHECK(st.blockEditorSnapshot.name == "B");

    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    CHECK(st.blockEditorName.empty());
    CHECK(st.blockEditorSnapshot.name.empty());
    REQUIRE(st.drawing.blockDefs.size() == defsAfterBedit + 1);
    CHECK(countNamed("A") == 1);
    CHECK(countNamed("B") == 1);
    CHECK(findDef("A").name == "A");
    CHECK(findDef("B").name == "B");
    CHECK(findDef("A").content.lineCount() == 1);
    CHECK(findDef("B").content.lineCount() == 1);
  }

  SECTION("BSAVEAS saves pre-save edits to B, leaves A at its last saved state, and discards later edits to B") {
    submit("BEDIT A");
    REQUIRE(st.blockEditActive);
    const size_t defsAfterBedit = st.drawing.blockDefs.size();

    // Unsaved geometry + metadata edits before BSAVEAS must land in B, not leak into A.
    submit("BEDITADD LINE, 0, 1, 2, 1");
    submit("BPARAM Width, linear, 10");
    submit("ATTDEF TAG1, Prompt1, Default1");
    submit("BSAVEAS B");
    REQUIRE(st.blockEditorName == "B");
    CHECK_FALSE(st.blockEditorDirty);

    // Further edits to B must be dropped by BCLOSE DISCARD.
    submit("BEDITADD LINE, 0, 2, 2, 2");
    submit("BPARAM Height, linear, 20");
    submit("ATTDEF TAG2, Prompt2, Default2");
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);

    REQUIRE(st.drawing.blockDefs.size() == defsAfterBedit + 1);
    CHECK(countNamed("A") == 1);
    CHECK(countNamed("B") == 1);

    const auto& a = findDef("A");
    CHECK(a.name == "A");
    CHECK(a.id == 42);
    CHECK(a.content.lineCount() == 1);
    CHECK(a.parameters.empty());
    CHECK(a.attrDefs.empty());

    const auto& b = findDef("B");
    CHECK(b.name == "B");
    CHECK(b.id == 0);
    CHECK(b.content.lineCount() == 2);
    REQUIRE(b.parameters.size() == 1);
    CHECK(b.parameters.front().name == "Width");
    REQUIRE(b.attrDefs.size() == 1);
    CHECK(b.attrDefs.front().tag == "TAG1");
  }

  SECTION("BSAVE before BSAVEAS preserves A's saved baseline and chained BSAVEAS keeps each baseline") {
    submit("BEDIT A");
    const size_t defsAfterBedit = st.drawing.blockDefs.size();
    submit("BEDITADD LINE, 0, 1, 1, 1");
    submit("BSAVE");

    submit("BEDITADD LINE, 0, 2, 1, 2");
    submit("BSAVEAS B");

    submit("BEDITADD LINE, 0, 3, 1, 3");
    submit("BSAVEAS C");

    submit("BEDITADD LINE, 0, 4, 1, 4");
    submit("BCLOSE DISCARD");

    REQUIRE(st.drawing.blockDefs.size() == defsAfterBedit + 2);
    CHECK(countNamed("A") == 1);
    CHECK(countNamed("B") == 1);
    CHECK(countNamed("C") == 1);
    CHECK(findDef("A").content.lineCount() == 2);
    CHECK(findDef("B").content.lineCount() == 3);
    CHECK(findDef("C").content.lineCount() == 4);
  }

  SECTION("BSAVEAS marks B clean for BCLOSE and rejected BSAVEAS leaves state intact") {
    submit("BEDIT A");
    const size_t defsAfterBedit = st.drawing.blockDefs.size();
    submit("BEDITADD LINE, 0, 1, 1, 1");

    // Rejected calls must not change blockEditorName, blockEditorSnapshot, or blockDefs.
    submit("BSAVEAS a");
    CHECK(st.blockEditorName == "A");
    CHECK(st.blockEditorSnapshot.name == "A");
    CHECK(st.drawing.blockDefs.size() == defsAfterBedit);
    submit("BSAVEAS , ,");
    CHECK(st.blockEditorName == "A");
    CHECK(st.blockEditorSnapshot.name == "A");
    CHECK(st.drawing.blockDefs.size() == defsAfterBedit);

    // After BSAVEAS B, B is clean so plain BCLOSE closes without prompting.
    submit("BSAVEAS B");
    CHECK(st.blockEditorName == "B");
    submit("BCLOSE");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);
    CHECK(findDef("A").content.lineCount() == 1);
    CHECK(findDef("B").content.lineCount() == 2);

    // Editing B after BSAVEAS C makes C dirty again until saved.
    submit("BEDIT B");
    submit("BSAVEAS C");
    submit("BEDITADD LINE, 0, 5, 1, 5");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE SAVE");
    CHECK_FALSE(st.blockEditActive);
    CHECK(findDef("B").content.lineCount() == 2);
    CHECK(findDef("C").content.lineCount() == 3);
  }

  SECTION("BSAVEAS preserves surviving entity visibility and discard keeps both A and B consistent") {
    st.drawing.blockDefs.clear();
    CadBlockDefinition visDef;
    visDef.name = "VIS_A";
    visDef.visibilityStates = {"Open", "Closed"};
    visDef.content.pushLine({0, 0, 0, 1, 0, 0});
    visDef.content.pushLine({0, 1, 0, 1, 1, 0});
    visDef.content.lineVis = {"Open", "Closed"};
    st.drawing.blockDefs.push_back(std::move(visDef));

    submit("BEDIT VIS_A");
    const size_t defsAfterBedit = st.drawing.blockDefs.size();
    st.selection = {{SelectedEntity::Type::LineSeg, 0}};
    submit("ERASE");
    REQUIRE(st.drawing.lineCount() == 1);

    submit("BSAVEAS VIS_B");
    submit("BEDITADD LINE, 0, 2, 1, 2");
    submit("BCLOSE DISCARD");

    REQUIRE(st.drawing.blockDefs.size() == defsAfterBedit + 1);
    CHECK(countNamed("VIS_A") == 1);
    CHECK(countNamed("VIS_B") == 1);
    const auto& a = findDef("VIS_A");
    CHECK(a.content.lineCount() == 2);
    CHECK(a.content.lineVis == std::vector<std::string>{"Open", "Closed"});

    const auto& b = findDef("VIS_B");
    CHECK(b.content.lineCount() == 1);
    CHECK(b.content.lineVis == std::vector<std::string>{"Closed"});
  }
}

TEST_CASE("BCLOSE prompts on metadata-only block edits and preserves Save, Discard, and Cancel",
          "[issue1661][block][bedit][bclose]") {
  AppCommandState st;
  st.documents.resize(1);
  st.activeDrawingIdx = 0;
  std::vector<std::string> log;
  const auto submit = [&](std::string command) {
    ProcessCommandLineSubmit(command.data(), static_cast<int>(command.size() + 1), st, log);
  };
  const auto findDef = [&](const char* name) -> const CadBlockDefinition& {
    const int idx = CadBlockFindDef(st.drawing.blockDefs, name);
    REQUIRE(idx >= 0);
    return st.drawing.blockDefs[static_cast<size_t>(idx)];
  };

  // One model-space line outside the block so we can verify BCLOSE restores the drawing stash.
  st.drawing.pushLine({10.0, 10.0, 0.0, 20.0, 10.0, 0.0});
  st.drawing.userLineAttrs.emplace_back();

  CadBlockDefinition defA;
  defA.name = "A";
  defA.units = "feet";
  defA.content.pushLine({0.0, 0.0, 0.0, 1.0, 0.0, 0.0});
  st.drawing.blockDefs.push_back(std::move(defA));

  CadBlockDefinition defB;
  defB.name = "B";
  defB.units = "feet";
  defB.content.pushLine({0.0, 0.0, 0.0, 2.0, 0.0, 0.0});
  st.drawing.blockDefs.push_back(std::move(defB));

  SECTION("ATTDEF without geometry changes prompts on bare BCLOSE and honors Cancel, Save, and Discard") {
    submit("BEDIT A");
    REQUIRE(st.blockEditActive);
    REQUIRE(st.drawing.lineCount() == 1);

    submit("ATTDEF TAG1, Prompt1, Default1");
    CHECK(st.blockEditorDirty);
    CHECK(st.cadGpuRevision != st.blockEditCleanRevision);

    // Bare BCLOSE must prompt instead of closing silently.
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().find("unsaved changes") != std::string::npos);
    CHECK(log.back().find("Save, Don't Save, or Cancel") != std::string::npos);

    // Cancel keeps BEDIT open with the edit intact and still dirty.
    submit("BCLOSE CANCEL");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    REQUIRE(findDef("A").attrDefs.size() == 1);
    CHECK(findDef("A").attrDefs.front().tag == "TAG1");

    // Bare BCLOSE prompts again after Cancel; Save closes and preserves TAG1.
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE SAVE");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);
    CHECK_FALSE(st.blockEditorDirty);
    CHECK(st.drawing.lineCount() == 1);
    REQUIRE(st.drawing.userLinesFlat.size() == 6);
    CHECK(st.drawing.userLinesFlat[0] == 10.0);
    REQUIRE(findDef("A").attrDefs.size() == 1);
    CHECK(findDef("A").attrDefs.front().tag == "TAG1");

    // Re-open, add TAG2, prompt on bare BCLOSE, then Discard reverts back to TAG1.
    submit("BEDIT A");
    REQUIRE(st.blockEditActive);
    submit("ATTDEF TAG2, Prompt2, Default2");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);
    CHECK_FALSE(st.blockEditorDirty);
    REQUIRE(findDef("A").attrDefs.size() == 1);
    CHECK(findDef("A").attrDefs.front().tag == "TAG1");

    // BSAVE clears dirty state so bare BCLOSE closes cleanly.
    submit("BEDIT A");
    submit("ATTDEF TAG3, Prompt3, Default3");
    submit("BSAVE");
    CHECK_FALSE(st.blockEditorDirty);
    submit("BCLOSE");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);
    REQUIRE(findDef("A").attrDefs.size() == 2);
    CHECK(findDef("A").attrDefs[1].tag == "TAG3");

    // BTESTBLOCK round-trip preserves metadata-only dirty state.
    submit("BEDIT A");
    submit("ATTDEF TAG4, Prompt4, Default4");
    submit("BTESTBLOCK");
    REQUIRE(st.blockTest.has_value());
    submit("BCLOSE");
    CHECK_FALSE(st.blockTest.has_value());
    REQUIRE(st.blockEditActive);
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    REQUIRE(findDef("A").attrDefs.size() == 2);
  }

  SECTION("BLOCKUNITS without geometry changes prompts on bare BCLOSE and honors Cancel, Save, and Discard") {
    // Outside BEDIT, changing units still advances cadGpuRevision for drawing dirty tracking.
    const uint32_t revOutside = st.cadGpuRevision;
    submit("BLOCKUNITS B, meters");
    CHECK(findDef("B").units == "meters");
    CHECK(st.cadGpuRevision != revOutside);

    submit("BEDIT A");
    REQUIRE(st.blockEditActive);

    // No-op units change does not dirty the session.
    submit("BLOCKUNITS A, feet");
    CHECK_FALSE(st.blockEditorDirty);
    submit("BCLOSE");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);

    // Changing a different block's units while A is clean does not falsely prompt for A.
    submit("BEDIT A");
    REQUIRE(st.blockEditActive);
    submit("BLOCKUNITS B, inches");
    CHECK(findDef("B").units == "inches");
    CHECK_FALSE(st.blockEditorDirty);
    submit("BCLOSE");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);
    CHECK(findDef("B").units == "inches");

    // Changing the open block's units (case-insensitive name) dirties the session and prompts.
    submit("BEDIT A");
    REQUIRE(st.blockEditActive);
    submit("BLOCKUNITS a, inches");
    CHECK(st.blockEditorDirty);
    CHECK(st.cadGpuRevision != st.blockEditCleanRevision);
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);

    // Cancel keeps the editor open and preserves the pending units change.
    submit("BCLOSE CANCEL");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    CHECK(findDef("A").units == "inches");

    // Save persists the units change.
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    submit("BCLOSE SAVE");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);
    CHECK(findDef("A").units == "inches");

    // Discard reverts the units change back to the snapshot.
    submit("BEDIT A");
    submit("BLOCKUNITS A, millimeters");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);
    CHECK(findDef("A").units == "inches");
  }

  SECTION("Connection and fitting metadata-only edits prompt on bare BCLOSE and discard cleanly") {
    submit("BEDIT A");
    REQUIRE(st.blockEditActive);

    // BLOCKFITTING with all defaults (no change) stays clean.
    submit("BLOCKFITTING");
    submit("");
    submit("");
    submit("");
    submit("");
    CHECK_FALSE(st.blockEditorDirty);
    submit("BCLOSE");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);

    // BLOCKFITTING changing metadata dirties and prompts; Discard reverts it.
    submit("BEDIT A");
    submit("BLOCKFITTING");
    submit("elbow-90");
    submit("4in");
    submit("CS150");
    submit("E90-4");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    CHECK(findDef("A").partType == CadPipePartType::None);
    CHECK(findDef("A").nominalSize.empty());

    // BCONNECT adding a port dirties and prompts; Save persists it.
    submit("BEDIT A");
    submit("BCONNECT P1");
    submit("4in");
    submit("inlet");
    submit("0.25");
    submit("class150");
    submit("0, 0, 0, 0, 0, 1");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE SAVE");
    CHECK_FALSE(st.blockEditActive);
    REQUIRE(findDef("A").connections.size() == 1);

    // BCONNECTMODE adding a mode dirties and prompts; Save persists it.
    submit("BEDIT A");
    submit("BCONNECTMODE P1");
    submit("pipe");
    submit("pipe-end");
    submit("inlet");
    submit("0.25");
    submit("");
    submit("y");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE SAVE");
    CHECK_FALSE(st.blockEditActive);
    REQUIRE(findDef("A").connections[0].modes.size() == 1);

    // BCONNECTMODE removing a mode dirties and prompts; Discard restores it.
    submit("BEDIT A");
    submit("BCONNECTMODE P1");
    submit("pipe");
    submit("y");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    REQUIRE(findDef("A").connections[0].modes.size() == 1);

    // BCONNECTEDIT updating a port dirties and prompts; Discard reverts it.
    submit("BEDIT A");
    submit("BCONNECTEDIT P1");
    submit("n");
    submit("6in");
    submit("outlet");
    submit("0.5");
    submit("class300");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    CHECK(findDef("A").connections[0].nominalSize == "4in");
    CHECK(findDef("A").connections[0].role == CadBlockConnectionRole::Inlet);

    // BCONNECTEDIT removing a port dirties and prompts; Discard restores it.
    submit("BEDIT A");
    submit("BCONNECTEDIT P1");
    submit("y");
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    REQUIRE(findDef("A").connections.size() == 1);
  }
}

TEST_CASE("BEDITADD records the requested visibility state", "[issue1666][block][bedit]") {
  AppCommandState st;
  st.documents.resize(1);
  st.activeDrawingIdx = 0;
  std::vector<std::string> log;
  const auto submit = [&](std::string command) {
    ProcessCommandLineSubmit(command.data(), static_cast<int>(command.size() + 1), st, log);
  };
  const auto content = [&](const char* name) -> const CadBlockContent& {
    const int idx = CadBlockFindDef(st.drawing.blockDefs, name);
    REQUIRE(idx >= 0);
    return st.drawing.blockDefs[static_cast<size_t>(idx)].content;
  };
  const auto visibleLines = [&](const char* name, const char* state) {
    CadBlockRef ref;
    ref.defName = name;
    ref.visState = state;
    std::vector<CadBlockWorldSeg> segs;
    CadBlockCollectWorldLines(st.drawing.blockDefs, ref, EntityAttributes{}, &segs);
    return segs.size();
  };
  using Vis = std::vector<std::string>;

  CadBlockDefinition def;
  def.name = "Host";
  def.visibilityStates = {"StateA", "StateB"};
  def.content.pushLine({0, 5, 0, 1, 5, 0});  // no attributes or tags, as in older definitions
  st.drawing.blockDefs.push_back(std::move(def));

  SECTION("active session, BSAVE then BCLOSE") {
    submit("BEDIT Host");
    REQUIRE(st.blockEditActive);
    submit("BEDITADD LINE,0,0,1,1,StateA");
    submit("BEDITADD LINE,0,0,1,2");
    submit("BSAVE");
    CHECK(content("Host").lineVis == Vis{"", "StateA", ""});
    submit("BSAVE");
    submit("BCLOSE");
    REQUIRE_FALSE(st.blockEditActive);
    CHECK(content("Host").lineVis == Vis{"", "StateA", ""});
    CHECK(visibleLines("Host", "StateA") == 3);
    CHECK(visibleLines("Host", "StateB") == 2);

    // A later session keeps the saved tag and can add to it.
    submit("BEDIT Host");
    submit("BEDITADD LINE,0,0,1,3,StateB");
    submit("BCLOSE SAVE");
    CHECK(content("Host").lineVis == Vis{"", "StateA", "", "StateB"});
    CHECK(visibleLines("Host", "StateA") == 3);
    CHECK(visibleLines("Host", "StateB") == 3);
  }

  SECTION("active session, tag follows its line through erase, undo and redo") {
    submit("BEDIT Host");
    submit("BEDITADD LINE,0,0,1,1,StateA");
    submit("BEDITADD LINE,0,0,1,2,StateB");
    st.selection = {{SelectedEntity::Type::LineSeg, 0}, {SelectedEntity::Type::LineSeg, 1}};
    submit("ERASE");
    REQUIRE(st.drawing.lineCount() == 1);
    submit("BSAVE");
    CHECK(content("Host").lineVis == Vis{"StateB"});
    REQUIRE(DoUndo(st, log));
    REQUIRE(st.drawing.lineCount() == 3);
    REQUIRE(DoUndo(st, log));
    REQUIRE(st.drawing.lineCount() == 2);
    submit("BSAVE");
    CHECK(content("Host").lineVis == Vis{"", "StateA"});
    REQUIRE(DoRedo(st, log));
    submit("BCLOSE SAVE");
    CHECK(content("Host").lineVis == Vis{"", "StateA", "StateB"});
  }

  SECTION("active session, undone line does not tag its replacement") {
    submit("BEDIT Host");
    submit("BEDITADD LINE,0,0,1,1,StateA");
    REQUIRE(DoUndo(st, log));
    submit("BEDITADD LINE,0,0,1,2");
    submit("BCLOSE SAVE");
    CHECK(content("Host").lineVis == Vis{"", ""});
  }

  SECTION("active session, BSAVEAS tags only the copy and DISCARD drops later tags") {
    submit("BEDIT Host");
    submit("BEDITADD LINE,0,0,1,1,StateA");
    submit("BSAVEAS Copy");
    submit("BEDITADD LINE,0,0,1,2,StateB");
    submit("BCLOSE DISCARD");
    CHECK(content("Host").lineCount() == 1);
    CHECK(content("Host").lineVis.empty());
    CHECK(content("Copy").lineVis == Vis{"", "StateA"});
  }

  SECTION("inactive path tags the added line, not an earlier untagged one") {
    st.blockEditorName = "Host";
    submit("BEDITADD LINE,0,0,1,1,StateA");
    submit("BEDITADD LINE,0,0,1,2");
    REQUIRE_FALSE(st.blockEditActive);
    CHECK(content("Host").lineVis == Vis{"", "StateA", ""});
    CHECK(content("Host").userLineAttrs.size() == 3);
    submit("BSAVE");
    CHECK(content("Host").lineVis == Vis{"", "StateA", ""});
    CHECK(visibleLines("Host", "StateA") == 3);
    CHECK(visibleLines("Host", "StateB") == 2);
  }
}

TEST_CASE("BLOCKRENAME updates model, paper, nested, stashed, and active BEDIT references",
          "[issue1662][block][blockrename][bedit]") {
  AppCommandState st;
  st.documents.resize(1);
  st.activeDrawingIdx = 0;
  std::vector<std::string> log;
  const auto submit = [&](std::string command) {
    ProcessCommandLineSubmit(command.data(), static_cast<int>(command.size() + 1), st, log);
  };
  const auto findDef = [&](const char* name) -> const CadBlockDefinition& {
    const int idx = CadBlockFindDef(st.drawing.blockDefs, name);
    REQUIRE(idx >= 0);
    return st.drawing.blockDefs[static_cast<size_t>(idx)];
  };

  CadBlockDefinition childDef;
  childDef.name = "CHILD";
  childDef.content.pushLine({0, 0, 0, 2, 0, 0});
  st.drawing.blockDefs.push_back(std::move(childDef));

  CadBlockDefinition hostDef;
  hostDef.name = "HOST";
  hostDef.content.pushLine({0, 0, 0, 1, 0, 0});
  CadBlockNested nestedChild;
  nestedChild.defName = "CHILD";
  hostDef.content.nested.push_back(std::move(nestedChild));
  st.drawing.blockDefs.push_back(std::move(hostDef));

  CadBlockRef modelHost;
  modelHost.defName = "HOST";
  st.drawing.cadBlockRefs.push_back(modelHost);
  st.drawing.cadBlockRefAttrs.emplace_back();

  CadBlockRef modelChild;
  modelChild.defName = "CHILD";
  modelChild.dynamicCanonicalName = "CHILD";
  st.drawing.cadBlockRefs.push_back(modelChild);
  st.drawing.cadBlockRefAttrs.emplace_back();

  AddPaperLayout(st);
  REQUIRE_FALSE(st.drawing.paperLayouts.empty());
  CadBlockRef paperHost;
  paperHost.defName = "HOST";
  st.drawing.paperLayouts[0].paperBlockRefs.push_back(paperHost);
  st.drawing.paperLayouts[0].paperBlockRefAttrs.emplace_back();

  CadBlockRef paperChild;
  paperChild.defName = "CHILD";
  paperChild.dynamicCanonicalName = "CHILD";
  st.drawing.paperLayouts[0].paperBlockRefs.push_back(paperChild);
  st.drawing.paperLayouts[0].paperBlockRefAttrs.emplace_back();

  if (!st.drawing.surveyPointStyles.empty())
    st.drawing.surveyPointStyles[0].markerBlockName = "CHILD";
  st.drawing.activeMultileaderStyle.props["blockName"] = "CHILD";
  st.mleaderStyleDraft = st.drawing.activeMultileaderStyle;
  st.blockRecent = {"CHILD", "HOST"};
  st.blockFavorites = {"CHILD"};
  st.pipeFittingThumbStale = {"CHILD"};
  std::snprintf(st.insertBlockName, sizeof(st.insertBlockName), "%s", "CHILD");
  std::snprintf(st.blockEditPickerName, sizeof(st.blockEditPickerName), "%s", "CHILD");
  std::snprintf(st.wblockName, sizeof(st.wblockName), "%s", "CHILD");

  SECTION("Outside BEDIT: updates model, paper, nested, and style references and supports UNDO/REDO") {
    submit("BLOCKRENAME child, CHILD_RENAMED");

    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD") < 0);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD_RENAMED") >= 0);
    CHECK(st.drawing.cadBlockRefs[1].defName == "CHILD_RENAMED");
    CHECK(st.drawing.cadBlockRefs[1].dynamicCanonicalName == "CHILD_RENAMED");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[1].defName == "CHILD_RENAMED");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[1].dynamicCanonicalName == "CHILD_RENAMED");
    REQUIRE(findDef("HOST").content.nested.size() == 1);
    CHECK(findDef("HOST").content.nested[0].defName == "CHILD_RENAMED");
    if (!st.drawing.surveyPointStyles.empty())
      CHECK(st.drawing.surveyPointStyles[0].markerBlockName == "CHILD_RENAMED");
    CHECK(st.drawing.activeMultileaderStyle.props["blockName"] == "CHILD_RENAMED");
    CHECK(st.mleaderStyleDraft.props["blockName"] == "CHILD_RENAMED");
    CHECK(st.blockRecent == std::vector<std::string>{"CHILD_RENAMED", "HOST"});
    CHECK(st.blockFavorites == std::vector<std::string>{"CHILD_RENAMED"});
    CHECK(st.pipeFittingThumbStale == std::vector<std::string>{"CHILD_RENAMED"});
    CHECK(std::string(st.insertBlockName) == "CHILD_RENAMED");
    CHECK(std::string(st.blockEditPickerName) == "CHILD_RENAMED");
    CHECK(std::string(st.wblockName) == "CHILD_RENAMED");

    // Unrelated favorite added after rename stays intact when UNDO reverses the rename.
    st.blockFavorites.push_back("HOST");

    submit("UNDO");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD") >= 0);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD_RENAMED") < 0);
    CHECK(st.drawing.cadBlockRefs[1].defName == "CHILD");
    CHECK(st.drawing.cadBlockRefs[1].dynamicCanonicalName == "CHILD");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[1].defName == "CHILD");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[1].dynamicCanonicalName == "CHILD");
    CHECK(findDef("HOST").content.nested[0].defName == "CHILD");
    if (!st.drawing.surveyPointStyles.empty())
      CHECK(st.drawing.surveyPointStyles[0].markerBlockName == "CHILD");
    CHECK(st.drawing.activeMultileaderStyle.props["blockName"] == "CHILD");
    CHECK(st.mleaderStyleDraft.props["blockName"] == "CHILD");
    CHECK(st.blockRecent == std::vector<std::string>{"CHILD", "HOST"});
    CHECK(st.blockFavorites == std::vector<std::string>{"CHILD", "HOST"});
    CHECK(st.pipeFittingThumbStale == std::vector<std::string>{"CHILD"});
    CHECK(std::string(st.insertBlockName) == "CHILD");
    CHECK(std::string(st.blockEditPickerName) == "CHILD");
    CHECK(std::string(st.wblockName) == "CHILD");

    submit("REDO");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD_RENAMED") >= 0);
    CHECK(st.drawing.cadBlockRefs[1].defName == "CHILD_RENAMED");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[1].defName == "CHILD_RENAMED");
    CHECK(findDef("HOST").content.nested[0].defName == "CHILD_RENAMED");
    CHECK(st.drawing.activeMultileaderStyle.props["blockName"] == "CHILD_RENAMED");
    CHECK(st.mleaderStyleDraft.props["blockName"] == "CHILD_RENAMED");
    CHECK(st.blockRecent == std::vector<std::string>{"CHILD_RENAMED", "HOST"});
    CHECK(st.blockFavorites == std::vector<std::string>{"CHILD_RENAMED", "HOST"});
    CHECK(st.pipeFittingThumbStale == std::vector<std::string>{"CHILD_RENAMED"});
    CHECK(std::string(st.insertBlockName) == "CHILD_RENAMED");
    CHECK(std::string(st.blockEditPickerName) == "CHILD_RENAMED");
    CHECK(std::string(st.wblockName) == "CHILD_RENAMED");

    // A second UNDO after REDO reverses cleanly again.
    submit("UNDO");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD") >= 0);
    CHECK(st.blockRecent == std::vector<std::string>{"CHILD", "HOST"});
    CHECK(st.blockFavorites == std::vector<std::string>{"CHILD", "HOST"});
    CHECK(st.pipeFittingThumbStale == std::vector<std::string>{"CHILD"});
    CHECK(std::string(st.insertBlockName) == "CHILD");
    CHECK(std::string(st.blockEditPickerName) == "CHILD");
    CHECK(std::string(st.wblockName) == "CHILD");
    CHECK(st.mleaderStyleDraft.props["blockName"] == "CHILD");
  }

  SECTION("During BEDIT: renaming the edited definition updates stash, editor state, and BCLOSE DISCARD") {
    submit("BEDIT HOST");
    REQUIRE(st.blockEditActive);
    REQUIRE(st.blockEditorName == "HOST");
    REQUIRE(st.blockEditorSnapshot.name == "HOST");

    // Unsaved geometry edit before renaming must still be discarded on BCLOSE DISCARD.
    submit("BEDITADD LINE, 0, 1, 2, 1");
    submit("BLOCKRENAME HOST, HOST_V2");

    CHECK(st.blockEditorName == "HOST_V2");
    CHECK(st.blockEditorSnapshot.name == "HOST_V2");
    CHECK(st.blockEditModelStash.content.cadBlockRefs[0].defName == "HOST_V2");
    CHECK(st.blockEditModelStash.content.paperLayouts[0].paperBlockRefs[0].defName == "HOST_V2");

    // Plain BCLOSE must still prompt because of the unsaved BEDITADD edit.
    submit("BCLOSE");
    CHECK(st.blockEditCloseAsked);
    CHECK(st.blockEditActive);

    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    CHECK(st.blockEditorName.empty());
    CHECK(st.blockEditorSnapshot.name.empty());
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "HOST") < 0);
    CHECK(findDef("HOST_V2").content.lineCount() == 1);
    REQUIRE(st.drawing.cadBlockRefs.size() == 2);
    CHECK(st.drawing.cadBlockRefs[0].defName == "HOST_V2");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, st.drawing.cadBlockRefs[0].defName) >= 0);
    REQUIRE(st.drawing.paperLayouts[0].paperBlockRefs.size() == 2);
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[0].defName == "HOST_V2");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, st.drawing.paperLayouts[0].paperBlockRefs[0].defName) >= 0);
  }

  SECTION("During BEDIT: renaming the edited definition with BCLOSE SAVE and clean plain BCLOSE") {
    submit("BEDIT HOST");
    REQUIRE(st.blockEditActive);

    // Clean rename preserves clean status so plain BCLOSE closes without prompting.
    submit("BLOCKRENAME HOST, HOST_CLEAN");
    CHECK(st.blockEditorName == "HOST_CLEAN");
    submit("BCLOSE");
    CHECK_FALSE(st.blockEditCloseAsked);
    CHECK_FALSE(st.blockEditActive);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "HOST") < 0);
    CHECK(st.drawing.cadBlockRefs[0].defName == "HOST_CLEAN");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[0].defName == "HOST_CLEAN");

    // Re-enter, edit, chain two renames, and save; verify session fields reverse and replay on UNDO/REDO.
    st.blockRecent = {"HOST_CLEAN"};
    st.blockFavorites = {"HOST_CLEAN"};
    st.pipeFittingThumbStale = {"HOST_CLEAN"};
    std::snprintf(st.insertBlockName, sizeof(st.insertBlockName), "%s", "HOST_CLEAN");
    std::snprintf(st.blockEditPickerName, sizeof(st.blockEditPickerName), "%s", "HOST_CLEAN");
    std::snprintf(st.wblockName, sizeof(st.wblockName), "%s", "HOST_CLEAN");
    st.drawing.activeMultileaderStyle.props["blockName"] = "HOST_CLEAN";
    st.mleaderStyleDraft = st.drawing.activeMultileaderStyle;

    submit("BEDIT HOST_CLEAN");
    REQUIRE(st.blockEditActive);
    submit("BEDITADD LINE, 0, 2, 3, 2");
    submit("BLOCKRENAME HOST_CLEAN, HOST_MID");
    submit("BLOCKRENAME HOST_MID, HOST_SAVED");
    submit("BCLOSE SAVE");
    CHECK_FALSE(st.blockEditActive);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "HOST_CLEAN") < 0);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "HOST_MID") < 0);
    CHECK(findDef("HOST_SAVED").content.lineCount() == 2);
    CHECK(st.drawing.cadBlockRefs[0].defName == "HOST_SAVED");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[0].defName == "HOST_SAVED");
    CHECK(st.blockRecent == std::vector<std::string>{"HOST_SAVED"});
    CHECK(st.blockFavorites == std::vector<std::string>{"HOST_SAVED"});
    CHECK(st.pipeFittingThumbStale == std::vector<std::string>{"HOST_SAVED"});
    CHECK(std::string(st.insertBlockName) == "HOST_SAVED");
    CHECK(std::string(st.blockEditPickerName) == "HOST_SAVED");
    CHECK(std::string(st.wblockName) == "HOST_SAVED");
    CHECK(st.mleaderStyleDraft.props["blockName"] == "HOST_SAVED");

    // UNDO after BCLOSE rewinds the entire BEDIT session (including session fields) back to HOST_CLEAN.
    submit("UNDO");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "HOST_SAVED") < 0);
    CHECK(findDef("HOST_CLEAN").content.lineCount() == 1);
    CHECK(st.drawing.cadBlockRefs[0].defName == "HOST_CLEAN");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[0].defName == "HOST_CLEAN");
    CHECK(st.blockRecent == std::vector<std::string>{"HOST_CLEAN"});
    CHECK(st.blockFavorites == std::vector<std::string>{"HOST_CLEAN"});
    CHECK(st.pipeFittingThumbStale == std::vector<std::string>{"HOST_CLEAN"});
    CHECK(std::string(st.insertBlockName) == "HOST_CLEAN");
    CHECK(std::string(st.blockEditPickerName) == "HOST_CLEAN");
    CHECK(std::string(st.wblockName) == "HOST_CLEAN");
    CHECK(st.mleaderStyleDraft.props["blockName"] == "HOST_CLEAN");

    // REDO after UNDO replays the chained renames forward onto HOST_SAVED consistently.
    submit("REDO");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "HOST_CLEAN") < 0);
    CHECK(findDef("HOST_SAVED").content.lineCount() == 2);
    CHECK(st.drawing.cadBlockRefs[0].defName == "HOST_SAVED");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[0].defName == "HOST_SAVED");
    CHECK(st.blockRecent == std::vector<std::string>{"HOST_SAVED"});
    CHECK(st.blockFavorites == std::vector<std::string>{"HOST_SAVED"});
    CHECK(st.pipeFittingThumbStale == std::vector<std::string>{"HOST_SAVED"});
    CHECK(std::string(st.insertBlockName) == "HOST_SAVED");
    CHECK(std::string(st.blockEditPickerName) == "HOST_SAVED");
    CHECK(std::string(st.wblockName) == "HOST_SAVED");
    CHECK(st.mleaderStyleDraft.props["blockName"] == "HOST_SAVED");
  }

  SECTION("During BEDIT: renaming a nested child keeps snapshot, stash, and UNDO consistent") {
    submit("BEDIT HOST");
    REQUIRE(st.blockEditActive);
    submit("BEDITADD LINE, 0, 3, 3, 3");
    submit("BLOCKRENAME CHILD, CHILD_V2");

    CHECK(st.blockEditorName == "HOST");
    CHECK(st.blockEditorSnapshot.name == "HOST");
    REQUIRE(st.blockEditorSnapshot.content.nested.size() == 1);
    CHECK(st.blockEditorSnapshot.content.nested[0].defName == "CHILD_V2");
    CHECK(st.blockEditModelStash.content.cadBlockRefs[1].defName == "CHILD_V2");
    CHECK(st.blockEditModelStash.content.paperLayouts[0].paperBlockRefs[1].defName == "CHILD_V2");

    // UNDO inside BEDIT rewinds BEDITADD LINE without reverting blockDefs back to stale CHILD.
    submit("UNDO");
    CHECK(st.drawing.lineCount() == 1);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD") < 0);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD_V2") >= 0);

    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD") < 0);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD_V2") >= 0);
    REQUIRE(findDef("HOST").content.nested.size() == 1);
    CHECK(findDef("HOST").content.nested[0].defName == "CHILD_V2");
    CHECK(st.drawing.cadBlockRefs[1].defName == "CHILD_V2");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[1].defName == "CHILD_V2");
  }

  SECTION("Rejected inputs and BTESTBLOCK leave definitions and editor state untouched") {
    submit("BEDIT HOST");
    REQUIRE(st.blockEditActive);

    submit("BLOCKRENAME HOST");
    submit("BLOCKRENAME HOST, ");
    submit("BLOCKRENAME , NEWNAME");
    submit("BLOCKRENAME HOST, A, B");
    submit("BLOCKRENAME MISSING, NEWNAME");
    submit("BLOCKRENAME HOST, host");
    submit("BLOCKRENAME HOST, CHILD");
    CHECK(st.blockEditorName == "HOST");
    CHECK(st.blockEditorSnapshot.name == "HOST");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "HOST") >= 0);
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "CHILD") >= 0);

    submit("BTESTBLOCK");
    REQUIRE(st.blockTest.has_value());
    submit("BLOCKRENAME HOST, HOST_TEST");
    CHECK(st.blockEditorName == "HOST");
    CHECK(CadBlockFindDef(st.drawing.blockDefs, "HOST_TEST") < 0);
    CHECK(st.blockEditModelStash.content.cadBlockRefs[0].defName == "HOST");

    submit("BCLOSE");
    CHECK_FALSE(st.blockTest.has_value());
    CHECK(st.blockEditActive);
    submit("BCLOSE DISCARD");
    CHECK_FALSE(st.blockEditActive);
    CHECK(st.drawing.cadBlockRefs[0].defName == "HOST");
    CHECK(st.drawing.paperLayouts[0].paperBlockRefs[0].defName == "HOST");
  }
}

TEST_CASE("LSAEDITOR is the canonical command and preserves LSA/TRAVERSE aliases", "[commands][registry][issue1937]") {
  const std::vector<std::string> primaries = RegisteredCommandPrimariesForTest();
  CHECK(std::find(primaries.begin(), primaries.end(), "lsaeditor") != primaries.end());
  CHECK(std::find(primaries.begin(), primaries.end(), "traverse") == primaries.end());

  for (const char* alias : {"LSAEDITOR", "LSA", "TRAVERSE", "TRAV", "TRAVERSEEDITOR"}) {
    CAPTURE(alias);
    AppCommandState st;
    std::vector<std::string> log;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s", alias);
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    CHECK(st.showTraverseEditorWindow);
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().find("LSAEDITOR") != std::string::npos);
  }
}

TEST_CASE("MLEADER adds horizontal dogleg, chooses text side automatically, and opens without Multileader placeholder", "[commands][mleader][issue2021]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 40.0f;
  std::vector<std::string> log;
  auto submit = [&](const char* text) {
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%s", text);
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
  };

  // 1. Landing to the right of arrowhead: horizontal dogleg goes right (+10 ft = 0.25" * 40),
  //    label sits +2 ft (0.05" * 40) past the dogleg end, MiddleLeft (4), empty initial text.
  submit("MLEADER");
  submit("100,200");
  submit("120,250");
  REQUIRE(st.drawing.cadMultileaders.size() == 1);
  {
    const CadMultileader& ml = st.drawing.cadMultileaders[0];
    REQUIRE(ml.pathXyz.size() == 9);
    CHECK(ml.pathXyz[0] == Catch::Approx(100.0));
    CHECK(ml.pathXyz[1] == Catch::Approx(200.0));
    CHECK(ml.pathXyz[3] == Catch::Approx(120.0));
    CHECK(ml.pathXyz[4] == Catch::Approx(250.0));
    CHECK(ml.pathXyz[6] == Catch::Approx(130.0));
    CHECK(ml.pathXyz[7] == Catch::Approx(250.0));
    CHECK(ml.label.mtextAttach == 4);
    CHECK(ml.label.insX == Catch::Approx(132.0));
    CHECK(ml.label.insY == Catch::Approx(250.0));
    CHECK(ml.label.boxMinX == Catch::Approx(132.0));
    CHECK(ml.label.boxMaxX > ml.label.boxMinX);
    CHECK(ml.label.text.empty());
    CHECK(st.mtextRichEditorOpen);
    CHECK(st.mtextRichEditorBuf.empty());
  }
  st.mtextRichEditorBuf = "A-A SEE SHEET C-102";
  CommitMtextRichEditor(st, log);
  CHECK(st.drawing.cadMultileaders[0].label.text == "A-A SEE SHEET C-102");
  CHECK_FALSE(st.mtextRichEditorOpen);

  // 2. Landing to the left of arrowhead: horizontal dogleg goes left (-10 ft),
  //    label sits -2 ft past the dogleg end, MiddleRight (6) so text extends left without crossing the leader.
  submit("MLEADER");
  submit("200,200");
  submit("150,250");
  REQUIRE(st.drawing.cadMultileaders.size() == 2);
  {
    const CadMultileader& ml = st.drawing.cadMultileaders[1];
    REQUIRE(ml.pathXyz.size() == 9);
    CHECK(ml.pathXyz[3] == Catch::Approx(150.0));
    CHECK(ml.pathXyz[4] == Catch::Approx(250.0));
    CHECK(ml.pathXyz[6] == Catch::Approx(140.0));
    CHECK(ml.pathXyz[7] == Catch::Approx(250.0));
    CHECK(ml.label.mtextAttach == 6);
    CHECK(ml.label.insX == Catch::Approx(138.0));
    CHECK(ml.label.insY == Catch::Approx(250.0));
    CHECK(ml.label.boxMaxX == Catch::Approx(138.0));
    CHECK(ml.label.boxMinX < ml.label.boxMaxX);
  }
  st.mtextRichEditorBuf = "C-C SEE SHEET C-103";
  CommitMtextRichEditor(st, log);
  CHECK(st.drawing.cadMultileaders[1].label.text == "C-C SEE SHEET C-103");

  // 3. Add Leader: arrowhead between elbow (120) and label attachment (132) still joins same-side elbow;
  //    opposite-side branch resolves metrics from the target multileader's own style (not a newly active style)
  //    and places its dogleg outside the label's actual drawn frame.
  st.selection = {{SelectedEntity::Type::Multileader, 0}};
  StartMleaderAddLeaderCommand(st, log);
  CommitMleaderAddLeaderAt(st, 125.0, 180.0, log);
  REQUIRE(st.drawing.cadMultileaders[0].extraLeaderPaths.size() == 1);
  CHECK(st.drawing.cadMultileaders[0].extraLeaderPaths[0].size() == 6);
  CHECK(st.drawing.cadMultileaders[0].extraLeaderPaths[0][3] == Catch::Approx(120.0));
  CHECK(st.drawing.cadMultileaders[0].extraLeaderPaths[0][4] == Catch::Approx(250.0));

  MultileaderStyle giant = MultileaderStyles::Default();
  giant.name = "Giant";
  giant.landingGapInches = 2.0;
  giant.props["landingLength"] = "5.0";
  st.drawing.multileaderStyles = {MultileaderStyles::Default(), giant};
  st.drawing.activeMultileaderStyle = giant;
  StartMleaderAddLeaderCommand(st, log);
  CommitMleaderAddLeaderAt(st, 360.0, 190.0, log);
  REQUIRE(st.drawing.cadMultileaders[0].extraLeaderPaths.size() == 2);
  CHECK(st.drawing.cadMultileaders[0].extraLeaderPaths[1].size() == 9);
  CHECK(st.drawing.cadMultileaders[0].extraLeaderPaths[1][6] == Catch::Approx(st.drawing.cadMultileaders[0].label.boxMaxX + 2.0));
  CHECK(st.drawing.cadMultileaders[0].extraLeaderPaths[1][3] == Catch::Approx(st.drawing.cadMultileaders[0].extraLeaderPaths[1][6] + 10.0));
  st.drawing.activeMultileaderStyle = MultileaderStyles::Default();

  // 4. Disabling landing in style omits the dogleg segment while preserving smart side + landing gap.
  st.drawing.activeMultileaderStyle.props["landingEnabled"] = "0";
  submit("MLEADER");
  submit("300,100");
  submit("260,120");
  REQUIRE(st.drawing.cadMultileaders.size() == 3);
  CHECK(st.drawing.cadMultileaders[2].pathXyz.size() == 6);
  CHECK(st.drawing.cadMultileaders[2].label.mtextAttach == 6);
  CHECK(st.drawing.cadMultileaders[2].label.insX == Catch::Approx(258.0));
  CommitMtextRichEditor(st, log);
}
