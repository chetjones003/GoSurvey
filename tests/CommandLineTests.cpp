#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <GoSurvey/UI/CommandBar.hpp>
#include <GoSurvey/UI/StepPrompt.hpp>

using Catch::Approx;

// REQ-040: the recent-history overlay is fully opaque until the idle delay, then
// fades to zero over the fade duration.
TEST_CASE("Command-bar history fade alpha", "[commandline]") {
  const double delay = 4.0;
  const double dur = 1.0;

  // Before and at the delay: fully opaque.
  REQUIRE(cmdbar::HistoryAlpha(0.0, delay, dur) == Approx(1.0f));
  REQUIRE(cmdbar::HistoryAlpha(4.0, delay, dur) == Approx(1.0f));

  // Mid-fade: linear ramp down.
  REQUIRE(cmdbar::HistoryAlpha(4.5, delay, dur) == Approx(0.5f));

  // At/after the end of the fade: fully transparent.
  REQUIRE(cmdbar::HistoryAlpha(5.0, delay, dur) == Approx(0.0f));
  REQUIRE(cmdbar::HistoryAlpha(9.0, delay, dur) == Approx(0.0f));

  // Failure mode: a zero-length fade snaps to 0 the instant the delay passes.
  REQUIRE(cmdbar::HistoryAlpha(4.0, delay, 0.0) == Approx(1.0f));
  REQUIRE(cmdbar::HistoryAlpha(4.0001, delay, 0.0) == Approx(0.0f));
}

// REQ-040: the recent-tail / F2-console start index shows the last N lines.
TEST_CASE("Command-log tail start index", "[commandline]") {
  // Fewer lines than the window: show everything from the top.
  REQUIRE(cmdbar::LogTailStart(2, 3) == 0);
  REQUIRE(cmdbar::LogTailStart(3, 3) == 0);

  // More lines than the window: skip the oldest.
  REQUIRE(cmdbar::LogTailStart(10, 3) == 7);

  // Empty log.
  REQUIRE(cmdbar::LogTailStart(0, 3) == 0);

  // Failure mode: a non-positive window shows nothing (start == total).
  REQUIRE(cmdbar::LogTailStart(10, 0) == 10);
  REQUIRE(cmdbar::LogTailStart(10, -1) == 10);
}

TEST_CASE("Step prompt reader returns plain prompt data", "[commandline][prompt]") {
  using GoSurvey::UI::ReadStepPrompt;
  auto line = ReadStepPrompt("LINE: First point — click or X,Y | ESC cancel");
  REQUIRE(line.command == "LINE");
  REQUIRE(line.instruction == "First point");
  REQUIRE(line.notes.empty());
  auto nextPoint = ReadStepPrompt("LINE: Next: click");
  REQUIRE(nextPoint.instruction == "Next");
  GoSurvey::UI::FillStepPromptInstruction(nextPoint, true);
  REQUIRE(nextPoint.instruction == "Next point");
  auto pointFallback = ReadStepPrompt("LINE: click or X,Y");
  GoSurvey::UI::FillStepPromptInstruction(pointFallback, true);
  REQUIRE(pointFallback.instruction == "Specify a point");
  auto optionFallback = ReadStepPrompt("[A/B]");
  GoSurvey::UI::FillStepPromptInstruction(optionFallback, false);
  REQUIRE(optionFallback.instruction == "Choose an option");
  auto keyNote = ReadStepPrompt("LINE: Select objects | Enter done");
  REQUIRE(keyNote.notes.size() == 1);
  REQUIRE(keyNote.notes[0].key == "Enter");
  REQUIRE(keyNote.notes[0].text == "done");
  auto combinedKey = ReadStepPrompt("HATCH: Select boundary | ENTER or ESC to end");
  REQUIRE(combinedKey.notes.size() == 1);
  REQUIRE(combinedKey.notes[0].key == "Enter");
  REQUIRE(combinedKey.notes[0].text == "end");
  auto escNote = ReadStepPrompt("LINE: Select next | ESC ends command");
  REQUIRE(escNote.notes.size() == 1);
  REQUIRE(escNote.notes[0].key == "Esc");
  REQUIRE(escNote.notes[0].text == "ends command");
  auto insert = ReadStepPrompt("INSERT — complete the Insert dialog, or ESC to cancel.");
  REQUIRE(insert.command == "INSERT");
  REQUIRE(insert.instruction == "Complete the Insert dialog, or Esc to cancel");
  REQUIRE(insert.notes.empty());
  auto unicodeInstruction = ReadStepPrompt("≥ threshold");
  REQUIRE(unicodeInstruction.instruction == "≥ threshold");
  auto unicodeCommand = ReadStepPrompt("\u00A0LINE:\u00A0First\u00A0\u00A0point\u00A0");
  REQUIRE(unicodeCommand.command == "LINE");
  REQUIRE(unicodeCommand.instruction == "First point");
  auto unicodeInitial = ReadStepPrompt("Choose [A] Éclair");
  REQUIRE(unicodeInitial.options.size() == 1);
  REQUIRE(unicodeInitial.options[0].description == "éclair");
  auto unicodeCommandInitial = ReadStepPrompt("LINE — échantillon");
  REQUIRE(unicodeCommandInitial.instruction == "Échantillon");
  auto supplementaryCharacter = ReadStepPrompt("😀 first point");
  REQUIRE(supplementaryCharacter.instruction == "😀 first point");
  auto specified = ReadStepPrompt("Specify mode [A/B] <A>:");
  REQUIRE(specified.instruction == "Specify mode");
  REQUIRE(specified.defaultValue == "A");
  REQUIRE(specified.options.size() == 2);
  REQUIRE(specified.options[0].shortcut == "A");
  auto section = ReadStepPrompt("SECTION — Select boundary. ESC cancels.");
  REQUIRE(section.command == "SECTION");
  REQUIRE(section.instruction == "Select boundary");
  REQUIRE(section.notes.empty());
  auto reference = ReadStepPrompt("[R]eference = two-point ref length");
  REQUIRE(reference.options.size() == 1);
  REQUIRE(reference.options[0].shortcut == "R");
  REQUIRE(reference.options[0].emphasized == "R");
  REQUIRE(reference.options[0].label == "Reference");
  REQUIRE(reference.options[0].description == "two-point ref length");
  auto aside = ReadStepPrompt("Specify point (click, X,Y or @dx,dy)");
  REQUIRE(aside.instruction == "Specify point");
}

TEST_CASE("Step prompt option shortcuts cover REQ-119 variants", "[commandline][req119]") {
  using GoSurvey::UI::ReadStepPrompt;
  auto inlineOptions = ReadStepPrompt("LINE: Next: click; X, Y; @dx,dy; [A]zimuth, [2P];");
  REQUIRE(inlineOptions.options.size() == 2);
  REQUIRE(inlineOptions.options[0].label == "Azimuth");
  REQUIRE(inlineOptions.options[0].shortcut == "A");
  REQUIRE(inlineOptions.options[1].shortcut == "2P");
  REQUIRE(inlineOptions.instruction == "Next");
  auto lengthen = ReadStepPrompt("LENGTHEN — select object, or [DElta/Percent/Total/DYnamic]:");
  REQUIRE(lengthen.options.size() == 4);
  REQUIRE(lengthen.options[0].shortcut == "DE");
  REQUIRE(lengthen.options[1].shortcut == "P");
  REQUIRE(lengthen.options[2].shortcut == "T");
  REQUIRE(lengthen.options[3].shortcut == "DY");
  auto mirror = ReadStepPrompt("Erase source objects? [Yes/No] <N>:");
  REQUIRE(mirror.options.size() == 2);
  REQUIRE(mirror.options[0].shortcut == "Y");
  REQUIRE(mirror.options[1].shortcut == "N");
  auto trim = ReadStepPrompt("FILLET — Enter Trim mode option [Trim/No trim] <Trim>:");
  REQUIRE(trim.options[1].shortcut == "N");
  auto chamfer = ReadStepPrompt("CHAMFER — select first object or [Distance/Angle/Trim]");
  REQUIRE(chamfer.options.size() == 3);
  REQUIRE(chamfer.options[0].shortcut == "D");
  REQUIRE(chamfer.options[1].shortcut == "A");
  REQUIRE(chamfer.options[2].shortcut == "T");
  auto partial = ReadStepPrompt("[Yes/]");
  REQUIRE(partial.options.size() == 1);
  REQUIRE(partial.options[0].label == "Yes");
  REQUIRE(partial.options[0].shortcut == "Y");
  auto lowercase = ReadStepPrompt("choose [through]");
  REQUIRE(lowercase.options.size() == 1);
  REQUIRE(lowercase.options[0].shortcut == "through");
  REQUIRE(ReadStepPrompt("Malformed [Azimuth without a close").options.empty());
  REQUIRE(ReadStepPrompt("empty [] and slashes [/] only").options.empty());
  auto groupedSuffix = ReadStepPrompt("Choose [A/B] then continue");
  REQUIRE(groupedSuffix.instruction == "Choose then continue");
  REQUIRE(groupedSuffix.options.size() == 2);
  auto literalBeforeOptions = ReadStepPrompt("Choose [] first, then [A/B] later");
  REQUIRE(literalBeforeOptions.instruction == "Choose [] first, then later");
  REQUIRE(literalBeforeOptions.options.size() == 2);
  auto optionDescription = ReadStepPrompt("Choose [A] then continue");
  REQUIRE(optionDescription.instruction == "Choose");
  REQUIRE(optionDescription.options[0].description == "then continue");
}
