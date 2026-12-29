# 0021. Coordinates are double everywhere, and narrowing one is a build error

- Status: Accepted
- Date: 2026-12-22

## Context

The drawing stores have held `double` coordinates since ADR-054, but the code between the user and the store still passed many of them through `float`. A `float` near 5,000 ft is spaced about 0.0005 ft apart, so two points on the same easting read an azimuth of 179.9997 and a 403 ft line read 402.9999 (issue #1906). Each earlier report was fixed where it was noticed, and the next one came from another place. The compiler could have named every place, but its narrowing warnings (C4244 and C4305) were switched off for the whole project.

## Decision

1. **Every coordinate, distance, angle, bulge, axis vector and drawing size is `double`**, from input through every command to the store and the file.
2. **`float` is only for values that never go back into the drawing**: vertex buffers and previews sent to the graphics card, colours, lineweights, pixels, camera zoom and angles, and the PDF libraries' own page units. Imported reference meshes (`CadMesh`) also keep `float` vertices, because they are display geometry and large. The drawing's plot scale (`modelUnitsPerPlottedInch`) and the survey point marker and label heights stay `float` too: they size text and symbols and never place anything.
3. **C4244 and C4305 are errors in all of GoSurvey's own code** (`cmake/Compiler.cmake`). A value that belongs in a `float` says so with `static_cast<float>`. Qt's headers switch C4244 off for any file that includes them, so the same function defines `QT_CC_WARNINGS` to keep it on. Test code is exempt.

## Consequences

An accidental narrowing no longer compiles. An explicit `static_cast<float>` still does, so a review should ask of each new one: can this value reach the drawing? Two things the compiler does not catch are a number read as `float` and then stored as `double` (`stof`, `toFloat`, `get<float>`), and comparing a `double` with a `float` literal such as `1.4f`. `clang-cl -Wdouble-promotion -Wfloat-equal` lists both.

Text parsed into a `double` no longer overflows at 3.4e38, so a parser that relied on that must check the range itself (`CadCoord::IsStorableMagnitude`).

Old files open unchanged. An angle an old file saved as a rounded `float` keeps its rounded value.
