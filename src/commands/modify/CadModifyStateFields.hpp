  // --- Deferred survey-duplicate modal state (survives after COPY/ROTATE/MIRROR session ends) ---
  /// COPY modal: when true, duplicate survey selection by pending rotation instead of translation.
  bool pendingSurveyDupIsRotate = false;
  double pendingRotateCopyBx = 0.0, pendingRotateCopyBy = 0.0, pendingRotateCopyRad = 0.0;
  /// COPY modal: when true, duplicate survey selection by pending reflection instead of
  /// translation/rotation. Checked ahead of \ref pendingSurveyDupIsRotate.
  bool pendingSurveyDupIsMirror = false;
  double pendingMirrorX0 = 0.0, pendingMirrorY0 = 0.0, pendingMirrorX1 = 0.0, pendingMirrorY1 = 0.0;
  /// MIRROR erase-source, survey half: whether original survey points must also be removed once
  /// the duplicate-policy modal resolves.
  bool mirrorEraseSourcePending = false;

  // --- LENGTHEN persisted session settings (REQ-103 step 2) ---
  enum class LengthenMode : std::uint8_t { Delta, Percent, Total, Dynamic } lengthenMode = LengthenMode::Total;
  double lengthenDeltaValue = 0.0;
  double lengthenPercentValue = 100.0;
  double lengthenTotalValue = 0.0;
  bool lengthenModeValueSet = false;

  // --- FILLET / CHAMFER persisted app-level settings (REQ-103 step 6) ---
  double filletRadius = 0.5;
  int cornerTrimMode = 1;
  double chamferDist1 = 0.5;
  double chamferDist2 = 0.5;
  double chamferAngle = 45.0;
  int chamferMode = 0;
