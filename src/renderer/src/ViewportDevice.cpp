#include <GoSurvey/Renderer/ViewportRenderer.hpp>
#include "ViewportRendererInternal.hpp"
#include "ViewportShadedLighting.hpp"
#include <GoSurvey/Geometry/geom2d.hpp>

#include <GL/glew.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

// REQ-341 / ADR-058 — the live section clip.
//
// Every vertex shader below that draws model geometry carries the same two added lines: a
// `uClipPlane` uniform and one write to `gl_ClipDistance[0]`. The plane is a UNIFORM and not a
// matrix, which is what keeps the REQ-058 camera untouched by this feature — `uMVP` and every path
// that builds it are exactly as they were.
//
// `uClipPlane` is in the space `aPos` is in — XY relative to the view anchor, Z absolute — NOT in
// world coordinates. `SectionClipToShaderVec4` does that conversion and documents what skipping it
// costs (up to 2,196,000 ft at state-plane coordinates, and a clip that slides when the view pans).
// A vertex survives when `dot(uClipPlane.xyz, aPos) + uClipPlane.w >= 0`.
//
// `gl_ClipDistance[0]` is written UNCONDITIONALLY, and the plane is neutralised (0,0,0,1) rather
// than the shader branching, for two reasons: a vertex shader that leaves gl_ClipDistance
// unwritten while GL_CLIP_DISTANCE0 is enabled has undefined contents, and a uniform swap is
// cheaper than a shader permutation.
const char* kLineVs = R"(#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 uMVP;
uniform vec4 uClipPlane;
void main() {
  gl_Position = uMVP * vec4(aPos, 1.0);
  gl_ClipDistance[0] = dot(uClipPlane.xyz, aPos) + uClipPlane.w;
}
)";

// REQ-518 (paper ink): on a white paper viewport, near-white linework is drawn black, as AutoCAD does on a white
// sheet. `uPaperInk` is set only for the duration of a paper viewport's scene (SetPaperInk), so model space is unchanged.
const char* kPaperInkGlsl = R"(
uniform float uPaperInk;
vec4 PaperInk(vec4 c) {
  if (uPaperInk > 0.5 && min(c.r, min(c.g, c.b)) > 0.85) return vec4(0.05, 0.05, 0.05, c.a);
  return c;
}
)";

const std::string kLineFs = std::string("#version 330 core\nuniform vec4 uColor;\nout vec4 FragColor;\n") + kPaperInkGlsl +
                           "void main() {\n  FragColor = PaperInk(uColor);\n}\n";

const char* kLineVcVs = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aColor;
uniform mat4 uMVP;
uniform vec4 uClipPlane;
uniform vec4 uSlice;       // the middle of a point cloud slice, in the space of aPos
uniform float uSliceHalf;  // half its thickness; 0 draws everything
out vec4 vColor;
void main() {
  gl_Position = uMVP * vec4(aPos, 1.0);
  if (uSliceHalf > 0.0 && abs(dot(uSlice.xyz, aPos) + uSlice.w) > uSliceHalf)
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
  gl_ClipDistance[0] = dot(uClipPlane.xyz, aPos) + uClipPlane.w;
  vColor = aColor;
}
)";

const std::string kLineVcFs = std::string("#version 330 core\nin vec4 vColor;\nout vec4 FragColor;\n") + kPaperInkGlsl +
                              "void main() {\n  FragColor = PaperInk(vColor);\n}\n";

// Expand GL_LINES to screen-space quads so lineweights are independent of driver line-width limits.
// Wireframe filters across the line against the square pixel. Depth-tested passes use the quad's
// actual width so MSAA coverage and depth refer to the same samples.
std::string LineAaGeometryShader(bool vertexColour) {
  std::string s = "#version 330 core\nlayout(lines) in;\nlayout(triangle_strip, max_vertices = 4) out;\n"
                  "uniform vec2 uViewportPx;\nuniform float uLineWidthPx;\nuniform bool uFilterCoverage;\n"
                  "noperspective out float gDist;\nflat out vec2 gNormal;\n";
  // The vertex-colour twin interpolates the colour along the segment; the other has a uniform colour.
  s += vertexColour ? "in vec4 vColor[];\nout vec4 gColor;\nvoid SetColour(float t) { gColor = mix(vColor[0], vColor[1], t); }\n"
                    : "void SetColour(float t) {}\n";
  s += R"(
void Emit(vec2 screen, vec4 clip, float clipDistance, float dist, vec2 normal, float t) {
  SetColour(t);
  gl_Position = vec4(screen / (0.5 * uViewportPx) * clip.w, clip.z, clip.w);
  gl_ClipDistance[0] = clipDistance;
  gDist = dist;
  gNormal = normal;
  EmitVertex();
}
void main() {
  // Cut the segment at the near plane first: a vertex behind the eye has no screen position. kNearW is the
  // smallest clip w kept, small enough to be inside any near plane the cameras use.
  const float kNearW = 1e-5;
  vec4 p0 = gl_in[0].gl_Position, p1 = gl_in[1].gl_Position;
  if (p0.w < kNearW && p1.w < kNearW) return;
  float t0 = p0.w < kNearW ? (kNearW - p0.w) / (p1.w - p0.w) : 0.0;
  float t1 = p1.w < kNearW ? (kNearW - p0.w) / (p1.w - p0.w) : 1.0;
  vec4 a = mix(p0, p1, t0), b = mix(p0, p1, t1);
  float ca = mix(gl_in[0].gl_ClipDistance[0], gl_in[1].gl_ClipDistance[0], t0);
  float cb = mix(gl_in[0].gl_ClipDistance[0], gl_in[1].gl_ClipDistance[0], t1);
  vec2 sa = a.xy / a.w * (0.5 * uViewportPx), sb = b.xy / b.w * (0.5 * uViewportPx);
  vec2 d = sb - sa;
  float len = length(d);
  if (len < 1e-3) {
    // A zero-length segment is a dot (PDMODE 0): the whole pixel under it, or a lineweight square, with no feather.
    if (any(notEqual(p0, p1))) return;
    vec2 h = vec2(0.5 * max(uLineWidthPx, 1.0));
    vec2 c = floor(sa + 0.5 * uViewportPx) + 0.5 - 0.5 * uViewportPx;
    Emit(c + vec2(-h.x, -h.y), a, ca, 0.0, vec2(0.0), t0);
    Emit(c + vec2(h.x, -h.y), a, ca, 0.0, vec2(0.0), t0);
    Emit(c + vec2(-h.x, h.y), a, ca, 0.0, vec2(0.0), t0);
    Emit(c + vec2(h.x, h.y), a, ca, 0.0, vec2(0.0), t0);
    EndPrimitive();
    return;
  }
  vec2 dir = d / len;
  vec2 n = vec2(-dir.y, dir.x);
  float r = 0.5 * max(uLineWidthPx, 1.0);
  // Cover all raster samples in pixels reached by the analytic filter. Otherwise MSAA
  // attenuates the outer pixels a second time before the resolve.
  if (uFilterCoverage) r += abs(n.x) + abs(n.y);
  // Shared endpoints of collinear segments partition the raster samples without overlapping caps.
  Emit(sa + n * r, a, ca, r, n, t0);
  Emit(sa - n * r, a, ca, -r, n, t0);
  Emit(sb + n * r, b, cb, r, n, t1);
  Emit(sb - n * r, b, cb, -r, n, t1);
  EndPrimitive();
}
)";
  return s;
}

std::string LineAaFragmentShader(bool vertexColour) {
  std::string s = "#version 330 core\nnoperspective in float gDist;\nflat in vec2 gNormal;\n"
                  "uniform float uLineWidthPx;\nuniform bool uFilterCoverage;\nout vec4 FragColor;\n";
  s += vertexColour ? "in vec4 gColor;\n" : "uniform vec4 uColor;\n";
  s += kPaperInkGlsl;
  s += R"(
// Fraction of a square pixel below a signed distance along the normal. Projecting the square
// onto the normal convolves two uniform intervals, giving quadratic tails and a linear middle.
float PixelAreaBelow(float distance, vec2 normal) {
  vec2 span = abs(normal);
  float wide = max(span.x, span.y), narrow = min(span.x, span.y);
  if (narrow < 1e-5) return clamp(0.5 + distance / wide, 0.0, 1.0);
  float x = clamp(distance + 0.5 * (wide + narrow), 0.0, wide + narrow);
  if (x < narrow) return x * x / (2.0 * wide * narrow);
  if (x < wide) return (x - 0.5 * narrow) / wide;
  float tail = wide + narrow - x;
  return 1.0 - tail * tail / (2.0 * wide * narrow);
}
void main() {
  float coverage = 1.0;
  if (uFilterCoverage && any(notEqual(gNormal, vec2(0.0)))) {
    float halfWidth = 0.5 * max(uLineWidthPx, 1.0);
    coverage = PixelAreaBelow(halfWidth - gDist, gNormal) - PixelAreaBelow(-halfWidth - gDist, gNormal);
    if (coverage <= 0.0) discard;
  }
)";
  s += vertexColour ? "  vec4 c = PaperInk(gColor);\n" : "  vec4 c = PaperInk(uColor);\n";
  s += "  FragColor = vec4(c.rgb, c.a * coverage);\n}\n";
  return s;
}

// Diffuse-lit triangles for the Shaded visual style (REQ-064 / ADR-026 (f)).
//
// A headlight held over the viewer's left shoulder: a surface facing the camera is nearly fully lit and
// one turning edge-on falls to ambient. (Straight along the view, an isometric view lit the top and both
// sides of a box exactly alike, and the solid read as a flat hexagon.) That is what makes an orbit read as shape rather
// than as a flat silhouette, and it needs no light position, no scene lighting model and no
// material system — the anti-requirement in ADR-025 (c) still holds.
//
// `abs(dot(N, V))` deliberately, not `max(dot(N, V), 0)`: lighting is TWO-SIDED. Imported meshes
// routinely have inconsistent triangle winding, and open surfaces (a hatch, a wall) are legitimately
// viewed from behind. One-sided lighting renders those faces black, which reads as a hole in the
// model rather than as a back face.
/// Ambient floor for Shaded. Not zero: a surface turned edge-on should read as dark, not as a hole,
/// and geometry that has fallen out of the light must still be pickable by eye.

const char* kShadedVs = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
uniform mat4 uMVP;
uniform vec4 uClipPlane;
out vec3 vNormal;
void main() {
  gl_Position = uMVP * vec4(aPos, 1.0);
  gl_ClipDistance[0] = dot(uClipPlane.xyz, aPos) + uClipPlane.w;
  vNormal = aNormal;
}
)";

const std::string kShadedFs = std::string("#version 330 core\nin vec3 vNormal;\nuniform vec4 uColor;\n"
                              "uniform vec3 uViewDir;   // world-space direction the camera looks ALONG\n"
                              "uniform float uAmbient;\nout vec4 FragColor;\n") +
                              "void main() {\n  vec3 n = normalize(vNormal);\n"
                              "  vec3 v = normalize(uViewDir);\n"
                              "  vec3 right = abs(v.z) > 0.999 ? vec3(1.0, 0.0, 0.0) : normalize(cross(v, vec3(0.0, 0.0, 1.0)));\n"
                              "  vec3 light = normalize(v + 0.25 * right - 0.35 * cross(right, v));\n"
                              "  float d = abs(dot(n, light));\n"
                              "  float i = uAmbient + (1.0 - uAmbient) * d;\n"
                              "  FragColor = vec4(uColor.rgb * i, uColor.a);\n}\n";

// Textured geometry — used for PDF underlays and terrain drapes. The VAO chooses vec2 XY for
// underlays/map tiles (Z defaults to zero) or vec3 XYZ for draped TIN triangles.
const char* kTexVs = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUV;
uniform mat4 uMVP;
uniform vec4 uClipPlane;
out vec2 vUV;
void main() {
  gl_Position = uMVP * vec4(aPos, 1.0);
  gl_ClipDistance[0] = dot(uClipPlane.xyz, aPos) + uClipPlane.w;
  vUV = aUV;
}
)";

const char* kTexFs = R"(#version 330 core
in vec2 vUV;
uniform sampler2D uTex;
uniform float uAlpha;
uniform float uTransparentBg;  // 1.0 = filter background out, 0.0 = full raster
uniform float uDarkBg;         // 1.0 = dark-background PDF (filter black), 0.0 = light-background
out vec4 FragColor;
void main() {
  vec4  s     = texture(uTex, vUV);
  vec3  col   = s.rgb;
  float alpha = s.a * uAlpha;

  if (uTransparentBg > 0.5) {
    if (uDarkBg > 0.5) {
      // Dark-background PDF (e.g. CAD DWG export): background = black.
      // contentA = how far the pixel is from pure black.
      // Un-premultiply the black tint so line colors are restored to full saturation.
      float contentA = max(max(s.r, s.g), s.b);
      float fadeA    = smoothstep(0.10, 0.35, contentA);
      col   = contentA > 0.01 ? clamp(s.rgb / contentA, 0.0, 1.0) : s.rgb;
      alpha = s.a * uAlpha * fadeA;
    } else {
      // Light-background PDF (e.g. white-paper scan/print): background = white.
      // Un-premultiply the white tint so line colors are restored to full saturation.
      float bgMix    = min(min(s.r, s.g), s.b);   // white fraction blended into pixel
      float contentA = 1.0 - bgMix;               // 0 = pure white bg, 1 = full content
      float fadeA    = smoothstep(0.05, 0.30, contentA);
      col   = contentA > 0.05 ? clamp((s.rgb - bgMix) / contentA, 0.0, 1.0) : s.rgb;
      // Boost dark/gray content so it's visible on a dark-theme CAD viewport.
      // Uses max-channel as a proxy for "how coloured is this pixel":
      //   - Black/gray lines (maxC≈0): lifted toward white so they're readable.
      //   - Saturated fills (maxC≈1): boost≈0, colour preserved exactly.
      float maxC = max(max(col.r, col.g), col.b);
      col = clamp(col + vec3((1.0 - maxC) * 0.85), 0.0, 1.0);
      alpha = s.a * uAlpha * fadeA;
    }
  }

  FragColor = vec4(col, alpha);
}
)";

GLuint CompileShader(GLenum type, const char* src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    glDeleteShader(s);
    return 0;
  }
  return s;
}

struct ShaderSource {
  GLenum type;
  const char* source;
};

/// Compiles and links \p stages into a program; 0 if any stage fails. Every shader it compiled is deleted
/// either way, so a failure leaks nothing.
GLuint BuildProgram(std::initializer_list<ShaderSource> stages) {
  std::vector<GLuint> shaders;
  bool compiled = true;
  for (const ShaderSource& stage : stages) {
    const GLuint s = CompileShader(stage.type, stage.source);
    compiled = compiled && s != 0;
    if (s) shaders.push_back(s);
  }
  GLuint p = 0;
  if (compiled) {
    p = glCreateProgram();
    for (GLuint s : shaders) glAttachShader(p, s);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    for (GLuint s : shaders) glDetachShader(p, s);
    if (!ok) {
      glDeleteProgram(p);
      p = 0;
    }
  }
  for (GLuint s : shaders) glDeleteShader(s);
  return p;
}

}  // namespace

unsigned int ViewportRenderer::CreateMapTileTexture(const std::vector<unsigned char>& rgba, int width, int height) {
  if (width <= 0 || height <= 0 || rgba.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u)
    return 0;
  GLuint tex = 0;
  glGenTextures(1, &tex);
  if (!tex)
    return 0;
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  return tex;
}

void ViewportRenderer::DeleteMapTileTexture(unsigned int texture) {
  const GLuint tex = texture;
  glDeleteTextures(1, &tex);
}

bool ViewportRenderer::Init(std::string* errorOut) {
  const GLenum glewErr = glewInit();
  if (glewErr != GLEW_OK) {
    if (errorOut) {
      const char* msg = reinterpret_cast<const char*>(glewGetErrorString(glewErr));
      *errorOut       = (msg && msg[0]) ? msg : "glewInit failed";
    }
    return false;
  }
  // GLEW fires GL_INVALID_ENUM on core contexts; clear once (common workaround).
  glGetError();
  if (!EnsureShader()) {
    if (errorOut)
      *errorOut = "OpenGL shader setup failed (driver may not support OpenGL 3.3 core).";
    return false;
  }
  return true;
}

void ViewportRenderer::Shutdown() {
  DestroyFramebuffer();
  DestroyShader();
  // ADR-062 — the part-thumbnail cache owns real GL objects (one FBO, texture and depth buffer per
  // cached part), so it is released with the rest of them rather than leaked at tab close.
  ReleasePartThumbnails();
}

void ViewportRenderer::Ortho(float left, float right, float bottom, float top, float nearp, float farp,
                             float* m) {
  std::memset(m, 0, sizeof(float) * 16);
  // Column-major (OpenGL): columns 0–2 are scale/shear; column 3 is translation.
  m[0] = 2.f / (right - left);
  m[5] = 2.f / (top - bottom);
  m[10] = -2.f / (farp - nearp);
  m[12] = -(right + left) / (right - left);
  m[13] = -(top + bottom) / (top - bottom);
  m[14] = -(farp + nearp) / (farp - nearp);
  m[15] = 1.f;
}

void ViewportRenderer::ReleaseMeshGpu() {
  for (MeshGpuEntry& e : meshGpu_) {
    if (e.ebo) glDeleteBuffers(1, &e.ebo);
    if (e.vbo) glDeleteBuffers(1, &e.vbo);
    if (e.vao) glDeleteVertexArrays(1, &e.vao);
  }
  meshGpu_.clear();
}

void ViewportRenderer::ReleasePointCloudGpu() {
  for (PointCloudGpuEntry& e : pointCloudGpu_) {
    if (e.vbo) glDeleteBuffers(1, &e.vbo);
    if (e.vao) glDeleteVertexArrays(1, &e.vao);
    for (PointCloudGpuEntry::LeafGpuEntry& leaf : e.leafGpu) {
      if (leaf.vbo) glDeleteBuffers(1, &leaf.vbo);
      if (leaf.vao) glDeleteVertexArrays(1, &leaf.vao);
    }
  }
  pointCloudGpu_.clear();
}

void ViewportRenderer::ReleaseSolidGpu() {
  for (SolidGpuBatch& e : solidGpu_) {
    if (e.faceVbo) glDeleteBuffers(1, &e.faceVbo);
    if (e.faceVao) glDeleteVertexArrays(1, &e.faceVao);
    if (e.edgeVbo) glDeleteBuffers(1, &e.edgeVbo);
    if (e.edgeVao) glDeleteVertexArrays(1, &e.edgeVao);
  }
  solidGpu_.clear();
  solidGpuSig_ = 0;
}

bool ViewportRenderer::EnsureShader() {
  if (lineProgram_)
    return true;

  lineProgram_ = BuildProgram({{GL_VERTEX_SHADER, kLineVs}, {GL_FRAGMENT_SHADER, kLineFs.c_str()}});
  if (!lineProgram_)
    return false;
  clipLocLine_ = glGetUniformLocation(lineProgram_, "uClipPlane");

  gridProgram_ = lineProgram_;

  vcLineProgram_ = BuildProgram({{GL_VERTEX_SHADER, kLineVcVs}, {GL_FRAGMENT_SHADER, kLineVcFs.c_str()}});
  if (!vcLineProgram_)
    return false;
  clipLocVcLine_ = glGetUniformLocation(vcLineProgram_, "uClipPlane");

  for (const bool vertexColour : {false, true}) {
    const std::string gsSource = LineAaGeometryShader(vertexColour), fsSource = LineAaFragmentShader(vertexColour);
    AaLineProgram& twin = aaLines_[vertexColour ? 1 : 0];
    twin.base = vertexColour ? vcLineProgram_ : lineProgram_;
    twin.aa = BuildProgram({{GL_VERTEX_SHADER, vertexColour ? kLineVcVs : kLineVs},
                            {GL_GEOMETRY_SHADER, gsSource.c_str()},
                            {GL_FRAGMENT_SHADER, fsSource.c_str()}});
    if (!twin.aa)
      return false;
    const char* carried[4]{"uMVP", "uClipPlane", "uColor", "uPaperInk"};
    for (int i = 0; i < 4; ++i) {
      twin.baseLoc[i] = glGetUniformLocation(twin.base, carried[i]);
      twin.aaLoc[i] = glGetUniformLocation(twin.aa, carried[i]);
    }
    twin.viewportPxLoc = glGetUniformLocation(twin.aa, "uViewportPx");
    twin.lineWidthPxLoc = glGetUniformLocation(twin.aa, "uLineWidthPx");
    twin.filterCoverageLoc = glGetUniformLocation(twin.aa, "uFilterCoverage");
  }

  shadedProgram_ = BuildProgram({{GL_VERTEX_SHADER, kShadedVs}, {GL_FRAGMENT_SHADER, kShadedFs.c_str()}});
  if (!shadedProgram_)
    return false;
  clipLocShaded_ = glGetUniformLocation(shadedProgram_, "uClipPlane");
  glGenVertexArrays(1, &vaoShaded_);
  glGenBuffers(1, &vboShaded_);
  glBindVertexArray(vaoShaded_);
  glBindBuffer(GL_ARRAY_BUFFER, vboShaded_);
  {
    const GLsizei shStride = static_cast<GLsizei>(6 * sizeof(float));  // xyz + normal
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, shStride, nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, shStride, reinterpret_cast<const void*>(sizeof(float) * 3));
  }
  glBindVertexArray(0);

  glGenVertexArrays(1, &vaoLines_);
  glGenBuffers(1, &vboLines_);

  glGenVertexArrays(1, &vaoVcLines_);
  glGenBuffers(1, &vboVcLines_);
  glBindVertexArray(vaoVcLines_);
  glBindBuffer(GL_ARRAY_BUFFER, vboVcLines_);
  const GLsizei vcStride = static_cast<GLsizei>(7 * sizeof(float));
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, vcStride, nullptr);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, vcStride, reinterpret_cast<const void*>(sizeof(float) * 3));
  glBindVertexArray(0);

  glGenVertexArrays(1, &vaoVcCircles_);
  glGenBuffers(1, &vboVcCircles_);
  glBindVertexArray(vaoVcCircles_);
  glBindBuffer(GL_ARRAY_BUFFER, vboVcCircles_);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, vcStride, nullptr);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, vcStride, reinterpret_cast<const void*>(sizeof(float) * 3));
  glBindVertexArray(0);

  glGenVertexArrays(1, &vaoGrid_);
  glGenBuffers(1, &vboGrid_);
  glGenVertexArrays(1, &vaoGuide_);
  glGenBuffers(1, &vboGuide_);

  // Textured quad for PDF underlays
  texProgram_ = BuildProgram({{GL_VERTEX_SHADER, kTexVs}, {GL_FRAGMENT_SHADER, kTexFs}});
  if (texProgram_) {
    clipLocTex_ = glGetUniformLocation(texProgram_, "uClipPlane");
    glGenVertexArrays(1, &vaoTex_);
    glGenBuffers(1, &vboTex_);
    glBindVertexArray(vaoTex_);
    glBindBuffer(GL_ARRAY_BUFFER, vboTex_);
    // layout: vec2 pos + vec2 uv (4 floats per vertex, 6 verts per quad — streamed each frame)
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                           reinterpret_cast<const void*>(2 * sizeof(float)));
    glBindVertexArray(0);
  }

  return true;
}

void ViewportRenderer::DestroyShader() {
  if (vboTex_) { glDeleteBuffers(1, &vboTex_); vboTex_ = 0; }
  if (vaoTex_) { glDeleteVertexArrays(1, &vaoTex_); vaoTex_ = 0; }
  if (texProgram_) { glDeleteProgram(texProgram_); texProgram_ = 0; }
  if (vboGuide_) { glDeleteBuffers(1, &vboGuide_); vboGuide_ = 0; }
  if (vaoGuide_) { glDeleteVertexArrays(1, &vaoGuide_); vaoGuide_ = 0; }
  if (vboGrid_) {
    glDeleteBuffers(1, &vboGrid_);
    vboGrid_ = 0;
  }
  if (vaoGrid_) {
    glDeleteVertexArrays(1, &vaoGrid_);
    vaoGrid_ = 0;
  }
  if (vboVcCircles_) {
    glDeleteBuffers(1, &vboVcCircles_);
    vboVcCircles_ = 0;
  }
  if (vaoVcCircles_) {
    glDeleteVertexArrays(1, &vaoVcCircles_);
    vaoVcCircles_ = 0;
  }
  if (vboVcLines_) {
    glDeleteBuffers(1, &vboVcLines_);
    vboVcLines_ = 0;
  }
  if (vaoVcLines_) {
    glDeleteVertexArrays(1, &vaoVcLines_);
    vaoVcLines_ = 0;
  }
  if (vboLines_) {
    glDeleteBuffers(1, &vboLines_);
    vboLines_ = 0;
  }
  if (vaoLines_) {
    glDeleteVertexArrays(1, &vaoLines_);
    vaoLines_ = 0;
  }
  gridProgram_ = 0;
  ReleaseMeshGpu();
  ReleasePointCloudGpu();
  ReleaseSolidGpu();
  ReleaseHatchGpu();
  if (shadedProgram_) {
    glDeleteProgram(shadedProgram_);
    shadedProgram_ = 0;
  }
  if (vaoShaded_) {
    glDeleteVertexArrays(1, &vaoShaded_);
    vaoShaded_ = 0;
  }
  if (vboShaded_) {
    glDeleteBuffers(1, &vboShaded_);
    vboShaded_ = 0;
  }
  for (AaLineProgram& twin : aaLines_) {
    if (twin.aa) glDeleteProgram(twin.aa);
    twin = AaLineProgram{};
  }
  if (vcLineProgram_) {
    glDeleteProgram(vcLineProgram_);
    vcLineProgram_ = 0;
  }
  if (lineProgram_) {
    glDeleteProgram(lineProgram_);
    lineProgram_ = 0;
  }
}

void ViewportRenderer::DrawLines(int first, int count) const {
  if (count <= 0)
    return;
  GLint bound = 0;
  glGetIntegerv(GL_CURRENT_PROGRAM, &bound);
  const GLuint base = static_cast<GLuint>(bound);
  const AaLineProgram* twin = nullptr;
  for (const AaLineProgram& candidate : aaLines_)
    if (base != 0 && candidate.base == base && candidate.aa != 0) twin = &candidate;
  if (twin == nullptr) {
    glDrawArrays(GL_LINES, first, count);
    return;
  }
  // Every call site sets its uniforms on the base program, as it did before the AA twins existed, so they are
  // copied across here: matrix, clip plane, colour, paper ink, in AaLineProgram's order.
  glUseProgram(twin->aa);
  for (int i = 0; i < 4; ++i) {
    if (twin->baseLoc[i] < 0 || twin->aaLoc[i] < 0)
      continue;
    GLfloat value[16]{};
    glGetUniformfv(base, twin->baseLoc[i], value);
    if (i == 0) glUniformMatrix4fv(twin->aaLoc[i], 1, GL_FALSE, value);
    else if (i == 3) glUniform1f(twin->aaLoc[i], value[0]);
    else glUniform4fv(twin->aaLoc[i], 1, value);
  }
  GLint viewport[4]{};
  glGetIntegerv(GL_VIEWPORT, viewport);
  glUniform2f(twin->viewportPxLoc, static_cast<float>(std::max(1, viewport[2])),
              static_cast<float>(std::max(1, viewport[3])));
  glUniform1f(twin->lineWidthPxLoc, lineWidthPx_);
  const bool filterCoverage = glIsEnabled(GL_DEPTH_TEST) != GL_TRUE;
  glUniform1i(twin->filterCoverageLoc, filterCoverage);
  const bool enableBlend = filterCoverage && glIsEnabled(GL_BLEND) != GL_TRUE;
  GLint blendFunc[4]{};
  if (enableBlend) {
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendFunc[0]);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendFunc[1]);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendFunc[2]);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &blendFunc[3]);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  }
  glDrawArrays(GL_LINES, first, count);
  if (enableBlend) {
    glBlendFuncSeparate(static_cast<GLenum>(blendFunc[0]), static_cast<GLenum>(blendFunc[1]),
                        static_cast<GLenum>(blendFunc[2]), static_cast<GLenum>(blendFunc[3]));
    glDisable(GL_BLEND);
  }
  glUseProgram(base);
}

void ViewportRenderer::DestroyMultisamplePass() {
  if (msColorRbo_) {
    glDeleteRenderbuffers(1, &msColorRbo_);
    msColorRbo_ = 0;
  }
  if (msDepthRbo_) {
    glDeleteRenderbuffers(1, &msDepthRbo_);
    msDepthRbo_ = 0;
  }
  if (msFbo_) {
    glDeleteFramebuffers(1, &msFbo_);
    msFbo_ = 0;
  }
  msFbW_ = msFbH_ = 0;
  msaaAvailable_ = false;
}

bool ViewportRenderer::EnsureMultisamplePass(int w, int h) {
  if (w <= 0 || h <= 0)
    return false;
  if (msaaAvailable_ && msFbo_ && w == msFbW_ && h == msFbH_)
    return true;

  DestroyMultisamplePass();

  GLint samples = 0;
  glGetIntegerv(GL_MAX_SAMPLES, &samples);
  GLint n = 4;
  if (samples < 2)
    return false;
  if (samples >= 8)
    n = 8;
  else if (samples >= 4)
    n = 4;
  else
    n = 2;

  glGenFramebuffers(1, &msFbo_);
  glBindFramebuffer(GL_FRAMEBUFFER, msFbo_);

  glGenRenderbuffers(1, &msColorRbo_);
  glBindRenderbuffer(GL_RENDERBUFFER, msColorRbo_);
  glRenderbufferStorageMultisample(GL_RENDERBUFFER, n, GL_RGBA8, w, h);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msColorRbo_);

  glGenRenderbuffers(1, &msDepthRbo_);
  glBindRenderbuffer(GL_RENDERBUFFER, msDepthRbo_);
  glRenderbufferStorageMultisample(GL_RENDERBUFFER, n, GL_DEPTH24_STENCIL8, w, h);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, msDepthRbo_);

  const GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glBindRenderbuffer(GL_RENDERBUFFER, 0);

  if (st != GL_FRAMEBUFFER_COMPLETE) {
    DestroyMultisamplePass();
    return false;
  }

  msFbW_ = w;
  msFbH_ = h;
  msaaAvailable_ = true;
  return true;
}

void ViewportRenderer::DestroyFramebuffer() {
  DestroyMultisamplePass();
  if (colorTex_) {
    glDeleteTextures(1, &colorTex_);
    colorTex_ = 0;
  }
  if (rbo_) {
    glDeleteRenderbuffers(1, &rbo_);
    rbo_ = 0;
  }
  if (fbo_) {
    glDeleteFramebuffers(1, &fbo_);
    fbo_ = 0;
  }
  fbW_ = fbH_ = 0;
  renderedW_ = renderedH_ = 0;
}

bool ViewportRenderer::EnsureFramebuffer(int w, int h) {
  if (w <= 0 || h <= 0)
    return false;
  if (fbo_ && w <= fbW_ && h <= fbH_)
    return true;

  const auto roundUp = [](int value) {
    constexpr int allocationBlock = 256;
    return ((value + allocationBlock - 1) / allocationBlock) * allocationBlock;
  };
  const int allocationWidth = roundUp(std::max(w, fbW_));
  const int allocationHeight = roundUp(std::max(h, fbH_));
  DestroyFramebuffer();
  fbW_ = allocationWidth;
  fbH_ = allocationHeight;

  glGenFramebuffers(1, &fbo_);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);

  glGenTextures(1, &colorTex_);
  glBindTexture(GL_TEXTURE_2D, colorTex_);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, allocationWidth, allocationHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex_, 0);

  glGenRenderbuffers(1, &rbo_);
  glBindRenderbuffer(GL_RENDERBUFFER, rbo_);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, allocationWidth, allocationHeight);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rbo_);

  GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  return status == GL_FRAMEBUFFER_COMPLETE;
}

void ViewportRenderer::SetSize(int width, int height) {
  viewW_ = width;
  viewH_ = height;
  EnsureFramebuffer(width, height);
}

namespace {

/// The one view every part thumbnail is drawn from (ADR-062 (e)): SW isometric. The elevation is
/// atan(1/sqrt(2)) = 35.264 degrees, the angle at which all three axes foreshorten equally, and 45
/// degrees of azimuth is the app's own "SW Isometric" named view.
///
/// Stated as literals here rather than shared with `viewcube::kIsometricElevationDeg`, because that
/// constant lives in `src/ui/` and the renderer must not depend upward on the UI layer (§2). The
/// value is a mathematical constant, not a policy the two could drift apart on.
constexpr float kPartThumbAzimuthDeg = 45.f;
constexpr float kPartThumbElevationDeg = 35.26438968f;

/// Padding around the fitted part, as a fraction of its own half-extent — so a flange does not touch
/// the edges of its own picture.
constexpr float kPartThumbFitPad = 1.12f;

/// Cache ceiling. A size-filtered palette shows a handful of parts, so this sits far above anything a
/// visible list reaches; it exists so a session that browses many sizes cannot grow the cache without
/// bound. Eviction is least-recently-requested, and an evicted entry is by definition one that no
/// visible row asked for this frame.
constexpr std::size_t kMaxPartThumbnails = 96;

} // namespace

void ViewportRenderer::DestroyPartThumbnailEntry(PartThumbnailEntry& e) {
  if (e.fbo) {
    glDeleteFramebuffers(1, &e.fbo);
    e.fbo = 0;
  }
  if (e.tex) {
    glDeleteTextures(1, &e.tex);
    e.tex = 0;
  }
  if (e.depthRbo) {
    glDeleteRenderbuffers(1, &e.depthRbo);
    e.depthRbo = 0;
  }
  e.px = 0;
}

void ViewportRenderer::ReleasePartThumbnails() {
  for (PartThumbnailEntry& e : partThumbs_)
    DestroyPartThumbnailEntry(e);
  partThumbs_.clear();
  if (partThumbVao_) {
    glDeleteVertexArrays(1, &partThumbVao_);
    partThumbVao_ = 0;
  }
  if (partThumbVbo_) {
    glDeleteBuffers(1, &partThumbVbo_);
    partThumbVbo_ = 0;
  }
}

unsigned int ViewportRenderer::PartThumbnailTexture(const std::string& key) const {
  for (const PartThumbnailEntry& e : partThumbs_) {
    if (e.key == key)
      return e.tex;
  }
  return 0;
}

bool ViewportRenderer::ReadPartThumbnailPixels(const std::string& key, std::vector<unsigned char>* rgba,
                                               int* px) const {
  if (rgba == nullptr || px == nullptr)
    return false;
  for (const PartThumbnailEntry& e : partThumbs_) {
    if (e.key != key || e.fbo == 0 || e.px <= 0)
      continue;
    const std::size_t n = static_cast<std::size_t>(e.px);
    std::vector<unsigned char> bottomUp(n * n * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, e.fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, e.px, e.px, GL_RGBA, GL_UNSIGNED_BYTE, bottomUp.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    // GL reads the bottom row first; every image API a frontend hands this to wants the top row first.
    rgba->resize(bottomUp.size());
    for (std::size_t row = 0; row < n; ++row)
      std::copy_n(bottomUp.begin() + static_cast<std::ptrdiff_t>((n - 1 - row) * n * 4),
                  static_cast<std::ptrdiff_t>(n * 4), rgba->begin() + static_cast<std::ptrdiff_t>(row * n * 4));
    *px = e.px;
    return true;
  }
  return false;
}

void ViewportRenderer::InvalidatePartThumbnail(const std::string& key) {
  for (std::size_t i = 0; i < partThumbs_.size(); ++i) {
    if (partThumbs_[i].key != key)
      continue;
    DestroyPartThumbnailEntry(partThumbs_[i]);
    partThumbs_.erase(partThumbs_.begin() + static_cast<std::ptrdiff_t>(i));
    return;
  }
}

bool ViewportRenderer::EnsurePartThumbnail(const std::string& key, const PartThumbnailInput& in, int px) {
  if (key.empty() || px < 8 || px > 512)
    return false;
  const bool haveTris = in.triVerts != nullptr && in.triVerts->size() >= 9;
  const bool haveEdges = in.edgeVerts != nullptr && in.edgeVerts->size() >= 6;
  if (!haveTris && !haveEdges)
    return false;  // a part with no drawable geometry gets a name-only row, not a blank picture
  if (!EnsureShader())
    return false;

  ++partThumbStamp_;

  // Find, or make, this part's slot. An existing entry at the same size is already drawn — that early
  // return is the whole point of the cache (REQ-350's REQ-100 acceptance condition).
  PartThumbnailEntry* slot = nullptr;
  for (PartThumbnailEntry& e : partThumbs_) {
    if (e.key == key) {
      slot = &e;
      break;
    }
  }
  if (slot != nullptr) {
    if (slot->px == px && slot->tex != 0) {
      slot->stamp = partThumbStamp_;
      return true;
    }
    DestroyPartThumbnailEntry(*slot);
  } else {
    if (partThumbs_.size() >= kMaxPartThumbnails) {
      std::size_t victim = 0;
      for (std::size_t i = 1; i < partThumbs_.size(); ++i) {
        if (partThumbs_[i].stamp < partThumbs_[victim].stamp)
          victim = i;
      }
      DestroyPartThumbnailEntry(partThumbs_[victim]);
      partThumbs_.erase(partThumbs_.begin() + static_cast<std::ptrdiff_t>(victim));
    }
    partThumbs_.push_back(PartThumbnailEntry{});
    slot = &partThumbs_.back();
    slot->key = key;
  }
  slot->stamp = partThumbStamp_;
  slot->px = px;

  // Its own framebuffer and colour texture (ADR-062 (c)).
  glGenTextures(1, &slot->tex);
  glBindTexture(GL_TEXTURE_2D, slot->tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, px, px, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glBindTexture(GL_TEXTURE_2D, 0);
  glGenRenderbuffers(1, &slot->depthRbo);
  glBindRenderbuffer(GL_RENDERBUFFER, slot->depthRbo);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, px, px);
  glBindRenderbuffer(GL_RENDERBUFFER, 0);
  glGenFramebuffers(1, &slot->fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, slot->fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, slot->tex, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, slot->depthRbo);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    DestroyPartThumbnailEntry(*slot);
    return false;
  }

  // Its own VAO/VBO, NOT the scene's: `vboLines_` holds committed geometry whose re-upload is gated
  // on `cadGpuRevision`, so streaming a thumbnail through it would blank the drawing until something
  // unrelated happened to bump that revision. Shared across thumbnails, since each render is
  // immediate and finishes before the next begins.
  if (partThumbVao_ == 0)
    glGenVertexArrays(1, &partThumbVao_);
  if (partThumbVbo_ == 0)
    glGenBuffers(1, &partThumbVbo_);

  // Fit the part: centre on its bounds, and size the ortho box from its largest half-extent.
  float mn[3] = {1.e30f, 1.e30f, 1.e30f};
  float mx[3] = {-1.e30f, -1.e30f, -1.e30f};
  const auto sweep = [&](const std::vector<float>* v) {
    if (v == nullptr)
      return;
    for (std::size_t i = 0; i + 2 < v->size(); i += 3) {
      for (int k = 0; k < 3; ++k) {
        mn[k] = std::min(mn[k], (*v)[i + static_cast<std::size_t>(k)]);
        mx[k] = std::max(mx[k], (*v)[i + static_cast<std::size_t>(k)]);
      }
    }
  };
  sweep(in.triVerts);
  sweep(in.edgeVerts);
  if (!(mx[0] >= mn[0])) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    DestroyPartThumbnailEntry(*slot);
    return false;
  }
  const float cx = 0.5f * (mn[0] + mx[0]);
  const float cy = 0.5f * (mn[1] + mx[1]);
  const float cz = 0.5f * (mn[2] + mx[2]);
  float half = 0.f;
  for (int k = 0; k < 3; ++k)
    half = std::max(half, 0.5f * (mx[k] - mn[k]));
  // A degenerate part must not divide by zero; give it an arbitrary but finite box rather than
  // refusing to picture it at all.
  if (!(half > 1.e-9f))
    half = 1.f;
  // An isometric view's diagonal reaches further than any single axis half-extent, so fit the body
  // diagonal: sqrt(3) covers the worst-case corner at this rotation.
  const float fit = half * 1.7320508f * kPartThumbFitPad;

  Camera cam;
  cam.azimuthDeg = kPartThumbAzimuthDeg;
  cam.elevationDeg = kPartThumbElevationDeg;
  cam.rollDeg = 0.f;
  cam.targetX = static_cast<double>(cx);
  cam.targetY = static_cast<double>(cy);
  cam.targetZ = static_cast<double>(cz);
  float viewRot[16];
  cam.ViewRotation(viewRot);
  float proj[16];
  Ortho(-fit, fit, -fit, fit, -fit * 4.f, fit * 4.f, proj);
  float model[16];
  TranslateMat(-cx, -cy, -cz, model);
  float projRot[16];
  MulMat4(proj, viewRot, projRot);
  float mvp[16];
  MulMat4(projRot, model, mvp);

  glViewport(0, 0, px, px);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_CLIP_DISTANCE0);
  glDisable(GL_BLEND);
  glDisable(GL_CULL_FACE);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LESS);
  glDepthMask(GL_TRUE);
  // Cleared fully TRANSPARENT, so the thumbnail sits on whatever the palette's own background is and
  // needs no knowledge of the active theme (REQ-081's chrome palette is a UI concern, and this is the
  // renderer).
  glClearColor(0.f, 0.f, 0.f, 0.f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  glBindVertexArray(partThumbVao_);
  glBindBuffer(GL_ARRAY_BUFFER, partThumbVbo_);

  if (haveTris && shadedProgram_ != 0) {
    const std::size_t nv = in.triVerts->size() / 3;
    const bool haveNormals = in.triNormals != nullptr && in.triNormals->size() == in.triVerts->size();
    std::vector<float> interleaved(nv * 6);
    for (std::size_t v = 0; v < nv; ++v) {
      float* o = &interleaved[v * 6];
      o[0] = (*in.triVerts)[v * 3 + 0];
      o[1] = (*in.triVerts)[v * 3 + 1];
      o[2] = (*in.triVerts)[v * 3 + 2];
      o[3] = haveNormals ? (*in.triNormals)[v * 3 + 0] : 0.f;
      o[4] = haveNormals ? (*in.triNormals)[v * 3 + 1] : 0.f;
      o[5] = haveNormals ? (*in.triNormals)[v * 3 + 2] : 1.f;
    }
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(interleaved.size() * sizeof(float)),
                 interleaved.data(), GL_STREAM_DRAW);
    const GLsizei stride = static_cast<GLsizei>(6 * sizeof(float));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<const void*>(sizeof(float) * 3));
    glUseProgram(shadedProgram_);
    glUniformMatrix4fv(glGetUniformLocation(shadedProgram_, "uMVP"), 1, GL_FALSE, mvp);
    glUniform4f(glGetUniformLocation(shadedProgram_, "uClipPlane"), 0.f, 0.f, 0.f, 1.f);
    const ray3d::Vec3 fwd = cam.ForwardWorld();
    glUniform3f(glGetUniformLocation(shadedProgram_, "uViewDir"), static_cast<float>(fwd.x),
                static_cast<float>(fwd.y), static_cast<float>(fwd.z));
    glUniform1f(glGetUniformLocation(shadedProgram_, "uAmbient"), kShadedAmbient);
    glUniform4f(glGetUniformLocation(shadedProgram_, "uColor"), in.rgba[0], in.rgba[1], in.rgba[2], 1.f);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(nv));
    glDisableVertexAttribArray(1);
  }

  if (haveEdges && lineProgram_ != 0) {
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(in.edgeVerts->size() * sizeof(float)),
                 in.edgeVerts->data(), GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(3 * sizeof(float)), nullptr);
    glDisableVertexAttribArray(1);
    glUseProgram(lineProgram_);
    glUniformMatrix4fv(glGetUniformLocation(lineProgram_, "uMVP"), 1, GL_FALSE, mvp);
    glUniform4f(glGetUniformLocation(lineProgram_, "uClipPlane"), 0.f, 0.f, 0.f, 1.f);
    // The part's own colour, darkened — an outline, not a second bright surface. Without the edges a
    // shaded part reads as a blob at 64 px; with them it reads as a part.
    glUniform4f(glGetUniformLocation(lineProgram_, "uColor"), in.rgba[0] * 0.35f, in.rgba[1] * 0.35f,
                in.rgba[2] * 0.35f, 1.f);
    SetLineWidth(1.f);
    DrawLines(0, static_cast<GLsizei>(in.edgeVerts->size() / 3));
  }

  // Connection ports last and with DEPTH TESTING OFF: a port marks where the part mates, which is
  // exactly the information a 64 px picture must not lose to the body of the part in front of it.
  if (in.portMarkers != nullptr && in.portMarkers->size() >= 7 && vcLineProgram_ != 0) {
    glDisable(GL_DEPTH_TEST);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(in.portMarkers->size() * sizeof(float)),
                 in.portMarkers->data(), GL_STREAM_DRAW);
    const GLsizei vcStride = static_cast<GLsizei>(7 * sizeof(float));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, vcStride, nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, vcStride,
                          reinterpret_cast<const void*>(sizeof(float) * 3));
    glUseProgram(vcLineProgram_);
    glUniformMatrix4fv(glGetUniformLocation(vcLineProgram_, "uMVP"), 1, GL_FALSE, mvp);
    glUniform4f(glGetUniformLocation(vcLineProgram_, "uClipPlane"), 0.f, 0.f, 0.f, 1.f);
    glPointSize(std::max(3.f, static_cast<float>(px) / 14.f));
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(in.portMarkers->size() / 7));
    glDisableVertexAttribArray(1);
    glEnable(GL_DEPTH_TEST);
  }

  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glUseProgram(0);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  // Leave the viewport as the scene pass left it, so nothing downstream inherits a 64 px viewport.
  if (viewW_ > 0 && viewH_ > 0)
    glViewport(0, 0, viewW_, viewH_);
  return true;
}

// REQ-308 / D-2026-08-30-c — write the current resolved viewport image as a 24-bit BMP thumbnail,
// downscaled so the longer side is at most \p maxDim. Reads from fbo_ (colorTex_ is its colour
// attachment), which holds the last RenderScene output — so the caller invokes this right after
// RenderScene for the drawing it wants pictured. Best-effort: returns false on any failure and
// writes nothing. This is the only gl* path for the feature; keeping it here holds invariant §11.6.
