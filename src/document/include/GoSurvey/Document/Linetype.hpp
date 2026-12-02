#pragma once
// A linetype definition: what a DWG's LTYPE table or a .lin file says a named pattern is (issue #1624).

#include <string>
#include <vector>

/// Text or a shape standing on the line at the end of one pattern element, as in --- GAS ---.
struct CadLinetypeEmbed {
  int afterElement = 0;  ///< index into \ref CadLinetypeDef::elements
  std::string text;      ///< text to draw; empty = the shape numbered \ref shape
  int shape = 0;         ///< ltypeshp.shx number: 130 TRACK1, 131 ZIG, 132 BOX, 133 CIRC1, 134 BAT
  double scale = 0.1;    ///< text height, or shape scale, in pattern units
  double rotationRad = 0.0;
  bool absoluteRotation = false;  ///< rotation is from the drawing's X axis, not from the line
  double offsetX = 0.0;  ///< along the line, pattern units
  double offsetY = 0.0;  ///< to its left

  bool operator==(const CadLinetypeEmbed& o) const {
    return afterElement == o.afterElement && text == o.text && shape == o.shape && scale == o.scale &&
           rotationRad == o.rotationRad && absoluteRotation == o.absoluteRotation && offsetX == o.offsetX && offsetY == o.offsetY;
  }
};

struct CadLinetypeDef {
  std::string name;
  std::string description;
  std::vector<double> elements;  ///< positive = dash, negative = gap, 0 = dot; pattern units
  std::vector<CadLinetypeEmbed> embeds;

  bool operator==(const CadLinetypeDef& o) const {
    return name == o.name && description == o.description && elements == o.elements && embeds == o.embeds;
  }
};
