// Issue #1783: the Grading Optimization window's 3D view, drawn by the drawing's own renderer.
//
// The ground and the grading group become one shaded mesh (ground, the pad's top coloured by cut and fill depth, and
// walls where the pad meets the ground), with contours, outlines and the section line as surface linework. It is the
// same renderer, lighting and Shaded visual style as the main viewport, so the preview looks like the drawing.
#include <GL/glew.h>

#include <GoSurvey/Qt/GradingOptimizerViews.hpp>

#include <GoSurvey/Renderer/Camera.hpp>
#include <GoSurvey/Renderer/ViewportRenderer.hpp>

#include <GoSurvey/Qt/QtTheme.hpp>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLTextureBlitter>
#include <QOpenGLWidget>
#include <QPainter>
#include <QResizeEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gradingopt {
namespace {

using GoSurvey::Terrain::GradingOptimizationPicture;

constexpr float kAzimuth = 35.f, kElevation = 30.f;
constexpr int kMaxNodes = 160;  // nodes across the longer side of the mesh
constexpr int kDepthBins = 6;   // colour steps for cut and fill depth

struct Rgb {
  float r, g, b;
};
Rgb ToRgb(const QColor& c) { return {static_cast<float>(c.redF()), static_cast<float>(c.greenF()), static_cast<float>(c.blueF())}; }

// The scene's rasters on a coarser node grid, in a frame centred on the site: x and y from the site's centre, z
// exaggerated from its lowest point. The renderer and the overlay both draw in this frame.
struct Grid {
  std::shared_ptr<const GradingOptimizationPicture> source;
  std::shared_ptr<const GradingOptimizationPicture> movedSource;
  int nx = 0, ny = 0;
  std::vector<double> xs, ys;      // drawing-local plan coordinates of the node columns and rows
  std::vector<float> gz, dz, mz;   // ground, the design as drawn, the design on show (NaN where none)
  std::vector<size_t> src;         // the picture cell each node samples
  double cx = 0, cy = 0, zBase = 0, zTop = 0, exaggeration = 1;

  [[nodiscard]] size_t At(int i, int j) const { return static_cast<size_t>(j) * static_cast<size_t>(nx) + static_cast<size_t>(i); }
  [[nodiscard]] float Lx(double x) const { return static_cast<float>(x - cx); }
  [[nodiscard]] float Ly(double y) const { return static_cast<float>(y - cy); }
  [[nodiscard]] float Lz(double z) const { return static_cast<float>((z - zBase) * exaggeration); }
  [[nodiscard]] bool Ground(int i, int j) const {
    return i >= 0 && j >= 0 && i < nx && j < ny && std::isfinite(gz[At(i, j)]);
  }
  [[nodiscard]] bool CellHasGround(int i, int j) const {
    return Ground(i, j) && Ground(i + 1, j) && Ground(i, j + 1) && Ground(i + 1, j + 1);
  }
  [[nodiscard]] bool CellIs(const std::vector<float>& z, int i, int j) const {
    if (!CellHasGround(i, j)) return false;
    return std::isfinite(z[At(i, j)]) && std::isfinite(z[At(i + 1, j)]) && std::isfinite(z[At(i, j + 1)]) &&
           std::isfinite(z[At(i + 1, j + 1)]);
  }
};

// A transparent widget over the GL view for the labels and symbols: Qt composites a child widget over a
// QOpenGLWidget reliably, where a QPainter on the GL widget after the renderer's pass draws nothing.
class Overlay final : public QWidget {
public:
  Overlay(QWidget* parent, std::function<void(QPainter&)> paint) : QWidget(parent), m_Paint(std::move(paint)) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter g(this);
    m_Paint(g);
  }

private:
  std::function<void(QPainter&)> m_Paint;
};

class SiteGlView final : public QOpenGLWidget {
public:
  SiteGlView(const Scene& scene, QWidget* parent) : QOpenGLWidget(parent), m_Scene(scene) {
    setMinimumSize(320, 240);
    setCursor(Qt::OpenHandCursor);
    setToolTip("Drag to turn the view. Scroll to zoom. Double-click to reset it.");
    ResetCamera();
    m_Overlay = new Overlay(this, [this](QPainter& g) { PaintOverlay(g, ThemePalette(), m_HaveScene); });
  }
  ~SiteGlView() override { Cleanup(); }

protected:
  void initializeGL() override {
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) {
      m_Error = "OpenGL initialization failed.";
      return;
    }
    while (glGetError() != GL_NO_ERROR) {}
    std::string error;
    m_Renderer = std::make_unique<ViewportRenderer>();
    m_Ready = m_Renderer->Init(&error);
    if (m_Ready && !m_TextureBlitter.create()) {
      m_Renderer->Shutdown();
      m_Ready = false;
      error = "Could not initialize the 3D preview framebuffer copy.";
    }
    if (!m_Ready) m_Error = QString::fromStdString(error);
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] { Cleanup(); }, Qt::DirectConnection);
  }

  void resizeEvent(QResizeEvent* e) override {
    QOpenGLWidget::resizeEvent(e);
    m_Overlay->setGeometry(rect());
  }

  void paintGL() override {
    const Palette p = ThemePalette();
    const int w = qRound(width() * devicePixelRatioF()), h = qRound(height() * devicePixelRatioF());
    const bool haveScene = m_Scene.picture && m_Scene.picture->cols > 1 && m_Scene.picture->rows > 1;
    if (haveScene) Rebuild(p);
    if (m_Ready && haveScene && m_Mesh) {
      if (!m_Fitted) FitCamera();
      RenderTuning tuning;
      tuning.visualStyle = VisualStyle::Shaded;
      tuning.bgR = 32.f / 255.f;  // the main viewport's model-space background
      tuning.bgG = 36.f / 255.f;
      tuning.bgB = 40.f / 255.f;
      const std::vector<double> noLines, noCircles;
      const std::vector<float> noRubber;
      const CadExtendedGeometryInput extended;
      m_Renderer->RenderScene(m_Camera, w, h, noLines, noCircles, 1u, noRubber, nullptr, 0.f, nullptr, nullptr, nullptr,
                              nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &extended, false, nullptr, tuning,
                              nullptr, -1, nullptr, nullptr, &m_Meshes, nullptr, nullptr, &m_Lines);
      DrawRenderedFrame(w, h);
    } else {
      glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
      glClearColor(32.f / 255.f, 36.f / 255.f, 40.f / 255.f, 1.f);
      glClear(GL_COLOR_BUFFER_BIT);
    }
    m_HaveScene = haveScene;
    m_Overlay->update();
  }

  void mousePressEvent(QMouseEvent* e) override {
    m_Drag = e->position();
    m_Dragging = true;
    setCursor(Qt::ClosedHandCursor);
  }
  void mouseMoveEvent(QMouseEvent* e) override {
    if (!m_Dragging) return;
    const QPointF d = e->position() - m_Drag;
    m_Drag = e->position();
    m_Camera.Orbit(static_cast<float>(-d.x() * 0.4), 0.f);
    m_Camera.elevationDeg = std::clamp(m_Camera.elevationDeg + static_cast<float>(d.y() * 0.3), 5.f, 89.f);
    update();
  }
  void mouseReleaseEvent(QMouseEvent*) override {
    m_Dragging = false;
    setCursor(Qt::OpenHandCursor);
  }
  void mouseDoubleClickEvent(QMouseEvent*) override {
    ResetCamera();
    update();
  }
  void wheelEvent(QWheelEvent* e) override {
    const double steps = e->angleDelta().y() / 120.0;
    m_Camera.orthoHalfH = std::clamp(static_cast<float>(m_Camera.orthoHalfH * std::pow(0.85, steps)), m_FitHalfH * 0.1f,
                                     m_FitHalfH * 4.f);
    update();
  }

private:
  void ResetCamera() {
    m_Camera.projection = Camera::Projection::Orthographic;
    m_Camera.azimuthDeg = kAzimuth;
    m_Camera.elevationDeg = kElevation;
    m_Fitted = false;
  }

  void DrawRenderedFrame(int width, int height) {
    if (!m_Renderer->HasRenderedFrame()) return;
    const QRect target(0, 0, width, height);
    const QRectF source(0, 0, m_Renderer->RenderedWidth(), m_Renderer->RenderedHeight());
    const QSize texture(m_Renderer->ColorTextureWidth(), m_Renderer->ColorTextureHeight());
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    glViewport(0, 0, width, height);
    const bool depth = glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
    const bool blend = glIsEnabled(GL_BLEND) == GL_TRUE;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    m_TextureBlitter.bind();
    m_TextureBlitter.blit(m_Renderer->ColorTexture(), QOpenGLTextureBlitter::targetTransform(target, target),
                         QOpenGLTextureBlitter::sourceTransform(source, texture, QOpenGLTextureBlitter::OriginBottomLeft));
    m_TextureBlitter.release();
    if (depth) glEnable(GL_DEPTH_TEST);
    if (blend) glEnable(GL_BLEND);
  }

  void Cleanup() {
    if (!m_Renderer || !context()) return;
    makeCurrent();
    if (m_TextureBlitter.isCreated()) m_TextureBlitter.destroy();
    if (m_Ready) m_Renderer->Shutdown();
    m_Renderer.reset();
    m_Ready = false;
    doneCurrent();
  }

  // Fit the whole site, at its lowest and highest, to the panel, around its centre.
  void FitCamera() {
    const float w = static_cast<float>(std::max(width(), 1)), h = static_cast<float>(std::max(height(), 1));
    const double hx = 0.5 * (m_Grid.xs.back() - m_Grid.xs.front()), hy = 0.5 * (m_Grid.ys.back() - m_Grid.ys.front());
    const double zTop = m_Grid.Lz(m_Grid.zTop);
    m_Camera.targetX = 0.0;
    m_Camera.targetY = 0.0;
    m_Camera.targetZ = 0.5 * zTop;
    m_Camera.orthoHalfH = 1.f;
    float need = 0.f;
    for (const double x : {-hx, hx})
      for (const double y : {-hy, hy})
        for (const double z : {0.0, zTop}) {
          float px = 0, py = 0;
          m_Camera.WorldToScreen(x, y, z, w, h, &px, &py);
          // At a half-height of 1 a world unit spans h/2 pixels; leave room for the title and the legend.
          need = std::max({need, std::abs(px - w / 2) / (0.44f * w), std::abs(py - h / 2) / (0.38f * h)});
        }
    m_Camera.orthoHalfH = std::max(need, 1e-3f);
    m_FitHalfH = m_Camera.orthoHalfH;
    m_Fitted = true;
  }

  // Resample the scene when its picture or the answer on show changes.
  void Rebuild(const Palette& p) {
    const GradingOptimizationPicture& pic = *m_Scene.picture;
    if (m_Grid.source != m_Scene.picture) {
      BuildGrid(pic);
      m_Fitted = false;
    } else if (m_Grid.movedSource == m_Scene.moved && m_Mesh && m_Dark == IsDark()) {
      return;
    }
    m_Grid.movedSource = m_Scene.moved;
    m_Grid.mz = m_Grid.dz;
    if (m_Scene.moved && m_Scene.moved->designZ.size() == pic.designZ.size())
      for (size_t n = 0; n < m_Grid.src.size(); ++n) m_Grid.mz[n] = m_Scene.moved->designZ[m_Grid.src[n]];
    m_Dark = IsDark();
    BuildMesh(p);
    BuildLines(p);
  }

  void BuildGrid(const GradingOptimizationPicture& pic) {
    Grid g;
    g.source = m_Scene.picture;
    const int stride = std::max(1, (std::max(pic.cols, pic.rows) + kMaxNodes - 1) / kMaxNodes);
    g.nx = (pic.cols + stride - 1) / stride;
    g.ny = (pic.rows + stride - 1) / stride;
    const double cw = (pic.x1 - pic.x0) / pic.cols, ch = (pic.y1 - pic.y0) / pic.rows;
    for (int i = 0; i < g.nx; ++i) g.xs.push_back(pic.x0 + (std::min(i * stride, pic.cols - 1) + 0.5) * cw);
    for (int j = 0; j < g.ny; ++j) g.ys.push_back(pic.y0 + (std::min(j * stride, pic.rows - 1) + 0.5) * ch);
    g.cx = 0.5 * (g.xs.front() + g.xs.back());
    g.cy = 0.5 * (g.ys.front() + g.ys.back());
    double lo = 1e300, hi = -1e300;
    for (int j = 0; j < g.ny; ++j)
      for (int i = 0; i < g.nx; ++i) {
        const size_t s = static_cast<size_t>(std::min(j * stride, pic.rows - 1)) * static_cast<size_t>(pic.cols) +
                         static_cast<size_t>(std::min(i * stride, pic.cols - 1));
        g.src.push_back(s);
        g.gz.push_back(pic.groundZ[s]);
        g.dz.push_back(pic.designZ[s]);
        for (const float z : {pic.groundZ[s], pic.designZ[s]})
          if (std::isfinite(z)) lo = std::min(lo, double(z)), hi = std::max(hi, double(z));
      }
    if (lo > hi) lo = hi = 0.0;
    // Answers move the pad up or down; leave headroom so the fitted view holds them.
    const double relief = std::max(hi - lo, 0.5);
    g.zBase = lo - 0.25 * relief;
    g.zTop = hi + 0.25 * relief;
    // Relief at about a fifth of the site's width reads well; the factor is 1, 2 or 5 times a power of ten.
    const double span = std::max(g.xs.back() - g.xs.front(), g.ys.back() - g.ys.front());
    const double want = std::clamp(0.2 * span / relief, 1.0, 50.0);
    const double power = std::pow(10.0, std::floor(std::log10(want)));
    const double f = want / power;
    g.exaggeration = (f >= 5 ? 5.0 : f >= 2 ? 2.0 : 1.0) * power;
    m_Grid = std::move(g);
  }

  // One mesh: the ground, the pad's top in cut and fill depth steps, the pad's walls, and standing water. Parts are
  // contiguous index runs, one colour each.
  void BuildMesh(const Palette& p) {
    const Grid& G = m_Grid;
    auto mesh = std::make_shared<CadMesh>();
    mesh->sourceName = "Grading Optimization";
    // Per-node normals of an exaggerated height field, from central differences.
    const auto addSurface = [&](const std::vector<float>& z, std::vector<int>& index) {
      index.assign(z.size(), -1);
      for (int j = 0; j < G.ny; ++j)
        for (int i = 0; i < G.nx; ++i) {
          const size_t k = G.At(i, j);
          if (!std::isfinite(z[k])) continue;
          const auto zAt = [&](int a, int b) {
            a = std::clamp(a, 0, G.nx - 1);
            b = std::clamp(b, 0, G.ny - 1);
            const float v = z[G.At(a, b)];
            return std::isfinite(v) ? double(G.Lz(v)) : double(G.Lz(z[k]));
          };
          const int i0 = std::max(i - 1, 0), i1 = std::min(i + 1, G.nx - 1), j0 = std::max(j - 1, 0), j1 = std::min(j + 1, G.ny - 1);
          const double dx = std::max(G.xs[static_cast<size_t>(i1)] - G.xs[static_cast<size_t>(i0)], 1e-9);
          const double dy = std::max(G.ys[static_cast<size_t>(j1)] - G.ys[static_cast<size_t>(j0)], 1e-9);
          double nx = -(zAt(i1, j) - zAt(i0, j)) / dx, ny = -(zAt(i, j1) - zAt(i, j0)) / dy, nz = 1.0;
          const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
          index[k] = mesh->vertexCount();
          mesh->vertsXyz.insert(mesh->vertsXyz.end(), {G.Lx(G.xs[static_cast<size_t>(i)]), G.Ly(G.ys[static_cast<size_t>(j)]), G.Lz(z[k])});
          mesh->normalsXyz.insert(mesh->normalsXyz.end(),
                                  {static_cast<float>(nx / len), static_cast<float>(ny / len), static_cast<float>(nz / len)});
        }
    };
    std::vector<int> groundIndex, designIndex;
    addSurface(G.gz, groundIndex);
    addSurface(G.mz, designIndex);

    // Triangles by colour: 0 ground, 1..kDepthBins fill, then cut, then the two wall colours, then water.
    const int fillWall = 1 + 2 * kDepthBins, cutWall = fillWall + 1, waterPart = cutWall + 1;
    std::vector<std::vector<std::uint32_t>> runs(static_cast<size_t>(waterPart + 1));
    const auto quad = [&](std::vector<std::uint32_t>& run, int a, int b, int c, int d) {
      run.insert(run.end(), {std::uint32_t(a), std::uint32_t(b), std::uint32_t(c), std::uint32_t(a), std::uint32_t(c), std::uint32_t(d)});
    };
    const double scale = std::max(m_Scene.depthScale, 1e-6);
    const auto& water = m_Scene.ponding.waterDepth;
    const auto wet = [&](int i, int j) {
      const size_t s = G.src[G.At(i, j)];
      return s < water.size() ? double(water[s]) : 0.0;
    };
    const auto addVertex = [&](double x, double y, double z, float nx, float ny, float nz) {
      const int v = mesh->vertexCount();
      mesh->vertsXyz.insert(mesh->vertsXyz.end(), {G.Lx(x), G.Ly(y), G.Lz(z)});
      mesh->normalsXyz.insert(mesh->normalsXyz.end(), {nx, ny, nz});
      return v;
    };
    for (int j = 0; j + 1 < G.ny; ++j)
      for (int i = 0; i + 1 < G.nx; ++i) {
        const size_t k00 = G.At(i, j), k10 = G.At(i + 1, j), k11 = G.At(i + 1, j + 1), k01 = G.At(i, j + 1);
        if (!G.CellHasGround(i, j)) continue;
        const bool pad = G.CellIs(G.mz, i, j);
        if (!pad) {
          quad(runs[0], groundIndex[k00], groundIndex[k10], groundIndex[k11], groundIndex[k01]);
        } else {
          const double d = 0.25 * (double(G.mz[k00]) + G.mz[k10] + G.mz[k11] + G.mz[k01] - G.gz[k00] - G.gz[k10] - G.gz[k11] - G.gz[k01]);
          const int bin = std::min(kDepthBins - 1, static_cast<int>(std::pow(std::min(1.0, std::abs(d) / scale), 0.75) * kDepthBins));
          quad(runs[static_cast<size_t>((d > 0 ? 1 : 1 + kDepthBins) + bin)], designIndex[k00], designIndex[k10],
               designIndex[k11], designIndex[k01]);
          // Walls where the pad ends, from its edge down (fill) or up (cut) to the ground.
          struct Edge { int ai, aj, bi, bj, ni, nj; float ox, oy; };
          const Edge edges[4] = {{i, j, i + 1, j, i, j - 1, 0, -1},
                                 {i + 1, j, i + 1, j + 1, i + 1, j, 1, 0},
                                 {i + 1, j + 1, i, j + 1, i, j + 1, 0, 1},
                                 {i, j + 1, i, j, i - 1, j, -1, 0}};
          for (const Edge& e : edges) {
            if (G.CellIs(G.mz, e.ni, e.nj)) continue;
            const size_t a = G.At(e.ai, e.aj), b = G.At(e.bi, e.bj);
            const double xa = G.xs[static_cast<size_t>(e.ai)], ya = G.ys[static_cast<size_t>(e.aj)];
            const double xb = G.xs[static_cast<size_t>(e.bi)], yb = G.ys[static_cast<size_t>(e.bj)];
            const bool fill = double(G.mz[a]) + G.mz[b] > double(G.gz[a]) + G.gz[b];
            quad(runs[static_cast<size_t>(fill ? fillWall : cutWall)], addVertex(xa, ya, G.mz[a], e.ox, e.oy, 0),
                 addVertex(xb, yb, G.mz[b], e.ox, e.oy, 0), addVertex(xb, yb, G.gz[b], e.ox, e.oy, 0),
                 addVertex(xa, ya, G.gz[a], e.ox, e.oy, 0));
          }
        }
        // Standing water: a flat sheet at each wet node's water level.
        if (!water.empty()) {
          const double w00 = wet(i, j), w10 = wet(i + 1, j), w11 = wet(i + 1, j + 1), w01 = wet(i, j + 1);
          if (w00 > 0 || w10 > 0 || w11 > 0 || w01 > 0) {
            const auto top = [&](size_t k, double wd) { return (std::isfinite(G.mz[k]) ? double(G.mz[k]) : double(G.gz[k])) + wd; };
            quad(runs[static_cast<size_t>(waterPart)],
                 addVertex(G.xs[static_cast<size_t>(i)], G.ys[static_cast<size_t>(j)], top(k00, w00), 0, 0, 1),
                 addVertex(G.xs[static_cast<size_t>(i + 1)], G.ys[static_cast<size_t>(j)], top(k10, w10), 0, 0, 1),
                 addVertex(G.xs[static_cast<size_t>(i + 1)], G.ys[static_cast<size_t>(j + 1)], top(k11, w11), 0, 0, 1),
                 addVertex(G.xs[static_cast<size_t>(i)], G.ys[static_cast<size_t>(j + 1)], top(k01, w01), 0, 0, 1));
          }
        }
      }

    // Colours: a quiet earth for the ground, cut and fill stepping from the pad's neutral towards full colour.
    const Rgb ground = ToRgb(QColor("#8a857b"));
    std::vector<Rgb> colours(runs.size());
    colours[0] = ground;
    for (int b = 0; b < kDepthBins; ++b) {
      const double t = 0.2 + 0.8 * (b + 0.5) / kDepthBins;
      colours[static_cast<size_t>(1 + b)] = ToRgb(Mix(p.neutral, p.fill, t));
      colours[static_cast<size_t>(1 + kDepthBins + b)] = ToRgb(Mix(p.neutral, p.cut, t));
    }
    colours[static_cast<size_t>(fillWall)] = ToRgb(Mix(p.fill, QColor(Qt::black), 0.3));
    colours[static_cast<size_t>(cutWall)] = ToRgb(Mix(p.cut, QColor(Qt::black), 0.3));
    colours[static_cast<size_t>(waterPart)] = ToRgb(p.water);
    for (size_t r = 0; r < runs.size(); ++r) {
      if (runs[r].empty()) continue;
      CadMeshPart part;
      part.name = r == 0 ? "ground" : "grading";
      part.indexBegin = static_cast<int>(mesh->indices.size());
      part.indexCount = static_cast<int>(runs[r].size());
      part.r = colours[r].r;
      part.g = colours[r].g;
      part.b = colours[r].b;
      mesh->indices.insert(mesh->indices.end(), runs[r].begin(), runs[r].end());
      mesh->parts.push_back(std::move(part));
    }
    m_Mesh = std::move(mesh);  // a new object, so the renderer uploads it afresh
    m_Meshes.assign(1, m_Mesh);
  }

  // Contours of the ground and of the pad's top, the pad's outline, where it started, and the section line A-A'.
  void BuildLines(const Palette& p) {
    const Grid& G = m_Grid;
    m_Lines = CadSurfaceDisplayGeometry{};
    m_LineStore.assign(6, {});
    auto& minor = m_LineStore[0];
    auto& major = m_LineStore[1];
    auto& outline = m_LineStore[2];
    auto& start = m_LineStore[3];
    auto& section = m_LineStore[4];
    const float lift = static_cast<float>(0.002 * std::max(G.xs.back() - G.xs.front(), G.ys.back() - G.ys.front()));
    const auto seg = [&](std::vector<float>& out, double x0, double y0, double z0, double x1, double y1, double z1) {
      out.insert(out.end(), {G.Lx(x0), G.Ly(y0), G.Lz(z0) + lift, G.Lx(x1), G.Ly(y1), G.Lz(z1) + lift});
    };

    // Contours at the drawing's interval (or a round one), every fifth heavier.
    double lo = 1e300, hi = -1e300;
    for (size_t k = 0; k < G.gz.size(); ++k)
      for (const float z : {G.gz[k], G.mz[k]})
        if (std::isfinite(z)) lo = std::min(lo, double(z)), hi = std::max(hi, double(z));
    double interval = m_Scene.contourInterval > 0 ? m_Scene.contourInterval : NiceStep(hi - lo, 12);
    while (hi > lo && (hi - lo) / interval > 60) interval *= 2;  // keep a coarse raster legible
    const auto contour = [&](const std::vector<float>& z, bool padCells) {
      std::vector<double> verts, minorXyz, majorXyz;
      std::vector<std::uint32_t> tris;
      std::vector<int> index(z.size(), -1);
      for (int j = 0; j + 1 < G.ny; ++j)
        for (int i = 0; i + 1 < G.nx; ++i) {
          const bool pad = G.CellIs(G.mz, i, j);
          if (padCells ? !pad : (pad || !G.CellHasGround(i, j))) continue;
          int id[4];
          const int ci[4] = {i, i + 1, i + 1, i}, cj[4] = {j, j, j + 1, j + 1};
          for (int c = 0; c < 4; ++c) {
            const size_t k = G.At(ci[c], cj[c]);
            if (index[k] < 0) {
              index[k] = static_cast<int>(verts.size() / 3);
              verts.insert(verts.end(), {G.xs[static_cast<size_t>(ci[c])], G.ys[static_cast<size_t>(cj[c])], double(z[k])});
            }
            id[c] = index[k];
          }
          tris.insert(tris.end(), {std::uint32_t(id[0]), std::uint32_t(id[1]), std::uint32_t(id[2]), std::uint32_t(id[0]),
                                   std::uint32_t(id[2]), std::uint32_t(id[3])});
        }
      ContourSegments(verts, tris, interval, &minorXyz, &majorXyz);
      for (const auto& [from, to] : {std::pair{&minorXyz, &minor}, std::pair{&majorXyz, &major}})
        for (size_t v = 0; v + 5 < from->size(); v += 6)
          seg(*to, (*from)[v], (*from)[v + 1], (*from)[v + 2], (*from)[v + 3], (*from)[v + 4], (*from)[v + 5]);
    };
    if (hi > lo) {
      contour(G.gz, false);
      contour(G.mz, true);
    }

    // The outline of a design on the grid: the cell sides a pad cell shares with a cell that is not one.
    const auto outlineOf = [&](const std::vector<float>& z, std::vector<float>& out) {
      for (int j = 0; j + 1 < G.ny; ++j)
        for (int i = 0; i + 1 < G.nx; ++i) {
          if (!G.CellIs(z, i, j)) continue;
          const int s[4][6] = {{i, j, i + 1, j, i, j - 1}, {i + 1, j, i + 1, j + 1, i + 1, j},
                               {i + 1, j + 1, i, j + 1, i, j + 1}, {i, j + 1, i, j, i - 1, j}};
          for (const auto& e : s)
            if (!G.CellIs(z, e[4], e[5]))
              seg(out, G.xs[static_cast<size_t>(e[0])], G.ys[static_cast<size_t>(e[1])], z[G.At(e[0], e[1])],
                  G.xs[static_cast<size_t>(e[2])], G.ys[static_cast<size_t>(e[3])], z[G.At(e[2], e[3])]);
        }
    };
    outlineOf(G.mz, outline);
    if (m_Scene.moved) outlineOf(G.dz, start);

    // A-A', draped on whatever is on top along it.
    const auto& pic = *m_Scene.picture;
    const auto& design = m_Scene.SectionDesignZ();
    double px = 0, pz = 0;
    bool have = false;
    for (size_t n = 0; n < pic.sectionX.size(); ++n) {
      double z = pic.sectionGroundZ[n];
      if (n < design.size() && std::isfinite(design[n])) z = design[n];
      if (!std::isfinite(z)) {
        have = false;
        continue;
      }
      if (have) seg(section, px, pic.sectionY, pz, pic.sectionX[n], pic.sectionY, z);
      px = pic.sectionX[n];
      pz = z;
      have = true;
    }

    const auto batch = [&](const std::vector<float>& verts, const QColor& c, float alpha, float mm) {
      if (verts.empty()) return;
      SurfaceDisplayBatch b;
      b.verts = &verts;
      b.rgba[0] = static_cast<float>(c.redF());
      b.rgba[1] = static_cast<float>(c.greenF());
      b.rgba[2] = static_cast<float>(c.blueF());
      b.rgba[3] = alpha;
      b.lineweightMm = mm;
      m_Lines.lines.push_back(b);
    };
    const QColor ink("#1d2125");
    batch(minor, ink, 0.35f, -1.f);
    batch(major, ink, 0.7f, 0.3f);
    batch(start, QColor("#e6e9eb"), 0.75f, -1.f);
    batch(outline, ink, 0.9f, 0.35f);
    batch(section, p.accent, 1.f, 0.4f);
  }

  // The overlay: the rules on the ground, A and A', the title and the legend.
  void PaintOverlay(QPainter& g, const Palette& p, bool haveScene) {
    // The overlay sits on the renderer's dark background in both themes, so it uses the dark palette's text.
    Palette onDark = p;
    onDark.text = QColor(QtNeutral(true, 18));
    onDark.muted = QColor(QtNeutral(true, 13));
    onDark.canvas = QColor(QtNeutral(true, 3));
    g.setRenderHint(QPainter::Antialiasing);
    if (!haveScene || !m_Ready) {
      g.setPen(onDark.muted);
      g.drawText(rect(), Qt::AlignCenter, m_Error.isEmpty() ? QString("Sampling the surfaces…") : m_Error);
      DrawPanelTitle(g, rect(), "3D view", "", onDark);
      return;
    }
    const Grid& G = m_Grid;
    const float w = static_cast<float>(width()), h = static_cast<float>(height());
    const auto screen = [&](double x, double y, double z) {
      float sx = 0, sy = 0;
      m_Camera.WorldToScreen(G.Lx(x), G.Ly(y), G.Lz(z), w, h, &sx, &sy);
      return QPointF(sx, sy);
    };
    const auto surfaceZ = [&](double x, double y) {
      const auto nearest = [](const std::vector<double>& v, double t) {
        return static_cast<int>(std::lower_bound(v.begin(), v.end(), t) - v.begin());
      };
      const int i = std::clamp(nearest(G.xs, x), 0, G.nx - 1), j = std::clamp(nearest(G.ys, y), 0, G.ny - 1);
      const size_t k = G.At(i, j);
      return std::isfinite(G.mz[k]) ? double(G.mz[k]) : double(G.gz[k]);
    };
    const auto& pic = *m_Scene.picture;
    for (const auto* lines : {&m_Scene.ruleLines, &m_Scene.answerLines})
      for (const SceneLine& line : *lines) {
        QPolygonF at;
        for (size_t v = 0; v + 2 < line.xyz.size(); v += 3) {
          const double z = surfaceZ(line.xyz[v], line.xyz[v + 1]);
          if (std::isfinite(z)) at << screen(line.xyz[v], line.xyz[v + 1], z);
        }
        DrawSceneLine(g, line.kind, at, onDark);
      }
    for (const Marker& mk : m_Scene.markers) {
      if (mk.x < pic.x0 || mk.x > pic.x1 || mk.y < pic.y0 || mk.y > pic.y1) continue;
      const double z = surfaceZ(mk.x, mk.y);
      if (!std::isfinite(z)) continue;
      const double rad = mk.towardDeg * 3.14159265358979323846 / 180.0;
      const QPointF here = screen(mk.x, mk.y, z);
      DrawMarker(g, mk, here, screen(mk.x + std::cos(rad), mk.y + std::sin(rad), z) - here, onDark);
    }
    // A and A' at the ends of the section line.
    for (size_t n = 0; n < pic.sectionX.size(); ++n) {
      const double z = pic.sectionGroundZ[n];
      if (!std::isfinite(z)) continue;
      g.setPen(p.accent);
      g.drawText(screen(pic.sectionX[n], pic.sectionY, z) + QPointF(-14, -4), "A");
      break;
    }
    for (size_t n = pic.sectionX.size(); n-- > 0;) {
      const double z = pic.sectionGroundZ[n];
      if (!std::isfinite(z)) continue;
      g.setPen(p.accent);
      g.drawText(screen(pic.sectionX[n], pic.sectionY, z) + QPointF(4, -4), "A′");
      break;
    }
    DrawMeaningLegend(g, rect(), m_Scene.moved != nullptr, !m_Scene.ponding.ponds.empty(), onDark);
    DrawPanelTitle(g, rect(), "3D view",
                   "vertical ×" + QString::number(G.exaggeration, 'g', 3) + " · drag to turn · scroll to zoom", onDark);
  }

  const Scene& m_Scene;
  Overlay* m_Overlay = nullptr;
  bool m_HaveScene = false;
  std::unique_ptr<ViewportRenderer> m_Renderer;
  QOpenGLTextureBlitter m_TextureBlitter;
  bool m_Ready = false;
  QString m_Error;
  Camera m_Camera;
  bool m_Fitted = false;
  float m_FitHalfH = 1.f;
  bool m_Dark = true;
  Grid m_Grid;
  std::shared_ptr<CadMesh> m_Mesh;
  std::vector<std::shared_ptr<const CadMesh>> m_Meshes;
  std::vector<std::vector<float>> m_LineStore;  // owns the vertices m_Lines borrows
  CadSurfaceDisplayGeometry m_Lines;
  QPointF m_Drag;
  bool m_Dragging = false;
};

}  // namespace

QWidget* MakeSiteView(const Scene& scene, QWidget* parent) { return new SiteGlView(scene, parent); }

}  // namespace gradingopt
