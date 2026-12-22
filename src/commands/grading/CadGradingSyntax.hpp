#pragma once

// Issue #1783 / ADR-0019: how the grading commands are typed. Each command's usage message and its command-list
// description quote the same text, so the two cannot drift apart.

inline constexpr const char kGradingGroupSyntax[] =
    "GRADINGGROUP <name>[, Add/Remove/List | Mode <Auto/Fixed/Shift/Tilt>[, <member>] | Edge <Slope/Hard>[, "
    "<member>] | Lock <x> <y> | Unlock <x> <y> | Spot <x> <y> <z>, <member> | Unspot <x> <y>, <member> | "
    "Outlet/Unoutlet <x> <y> [<x2> <y2>], <member> | Flow [<x> <y>], <member> | Area <drain>, <closed feature line> | "
    "Unarea <drain>[, <closed feature line>]]";

inline constexpr const char kDrainSyntax[] =
    "DRAIN <name>, <x>, <y>[, Rim <elev> | Rim Free | Range <low> <high>][, Sump <depth> <radius> | Sump None]";

inline constexpr const char kGradingRuleSyntax[] =
    "GRADINGRULE <group>[, List]; GRADINGRULE <group>, <rule>[, Should]; GRADINGRULE <group>, Remove/Must/Should, <n>";

inline constexpr const char kGradingOptimizeSyntax[] =
    "GRADINGOPTIMIZE <ground surface>, <grading group>[, <target net yd3>][, Preview][, Rigid | Redaylight][, "
    "Tolerance <yd3>][, Ponding <ft>][, Time <s>][, Answer <n>][, Drainage | Drainage Off][, Spacing <ft>][, "
    "Smooth <0-1>]";
