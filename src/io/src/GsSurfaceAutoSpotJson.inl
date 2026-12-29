SurfaceAutoSpotSettings ReadSurfaceAutoSpotSettings(const json& el) {
  SurfaceAutoSpotSettings a;
  if (const auto it = el.find("autoSpots"); it != el.end() && it->is_object()) {
    a.enabled = true;
    const auto readFlag = [&](const char* key, bool& value) {
      const auto v = it->find(key);
      if (v != it->end() && v->is_boolean()) value = v->get<bool>();
    };
    const auto readThreshold = [&](const char* key, double& value) {
      const auto v = it->find(key);
      if (v != it->end() && v->is_number()) {
        const double number = v->get<double>();
        if (std::isfinite(number) && number >= 0.0) value = number;
      }
    };
    readFlag("enabled", a.enabled);
    readFlag("highs", a.highs);
    readFlag("lows", a.lows);
    readFlag("gradeBreaks", a.gradeBreaks);
    readThreshold("relief", a.minimumRelief);
    readThreshold("slopeChange", a.minimumSlopeChangePercent);
    readThreshold("spacing", a.minimumSpacing);
  }
  return a;
}

void WriteSurfaceAutoSpotSettings(json& o, const SurfaceAutoSpotSettings& a) {
  if (a.enabled || !a.highs || !a.lows || !a.gradeBreaks ||
      a.minimumRelief != SurfaceAutoSpotSettings{}.minimumRelief ||
      a.minimumSlopeChangePercent != SurfaceAutoSpotSettings{}.minimumSlopeChangePercent ||
      a.minimumSpacing != SurfaceAutoSpotSettings{}.minimumSpacing) {
    o["autoSpots"] = {{"enabled", a.enabled}, {"highs", a.highs}, {"lows", a.lows}, {"gradeBreaks", a.gradeBreaks},
                      {"relief", a.minimumRelief}, {"slopeChange", a.minimumSlopeChangePercent},
                      {"spacing", a.minimumSpacing}};
  }
}
