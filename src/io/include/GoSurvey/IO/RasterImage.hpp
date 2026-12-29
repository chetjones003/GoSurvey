#pragma once
// Public IO seam for raster image probing and sheet/model image construction.

#include <string>

struct CadRasterImage;

bool ProbeRasterImage(const std::string& path, int* pixelW, int* pixelH, std::string* why);
bool MakeSheetRasterImage(const std::string& path, double insX, double insY, double width, double height,
                          double rotationRad, CadRasterImage* out, std::string* why);
