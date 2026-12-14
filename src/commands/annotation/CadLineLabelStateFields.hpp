  // --- Line labels (issue #1816); see annotation/CadLineLabels.hpp ---
  /// The line label style ADDLINELABELS places (LineLabelStyle, 1-12). Like the current layer, it is
  /// a sticky choice the Add Labels window and the command share, so it is read at every pick.
  int lineLabelStyle = 3;  // Bearing over Distance
  /// The render revision RefreshLineLabels last checked. Session-only.
  std::uint64_t lineLabelsRevisionSeen = ~0ull;
