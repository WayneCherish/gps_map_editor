#pragma once

#include "../core/document.hpp"
#include "camera.hpp"
#include "text_renderer.hpp"
#include "tile_manager.hpp"

#include <GL/glew.h>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace gme::render {

struct RenderState {
  bool showBaseMap = true;
  bool showOtherRoutes = true;
  bool showCenterline = true;
  bool showBoundaries = true;
  bool showNodes = true;
  // Guidance overlay: heading arrows plus the 10 m preview chords.
  bool showGuidance = false;
  // Speed profile overlay: colour segments by the combined speed limit.
  bool showSpeedProfile = false;
  bool laneSelected = false;
  int selectedNode = -1;
  std::vector<int> selectedNodes;
  bool boxSelecting = false;
  float boxX0 = 0.0F;
  float boxY0 = 0.0F;
  float boxX1 = 0.0F;
  float boxY1 = 0.0F;

  // Two-point alignment preview: transformed track (Web Mercator metres) and
  // the picked anchors on the track (red) and on the map (green).
  std::vector<Vec2> alignPreview;
  std::vector<Vec2> alignTrackPoints;
  std::vector<Vec2> alignMapPoints;

  // HiL consistency compare overlay: actual vehicle trajectory (Web Mercator)
  // drawn over the reference lane, with deviation metrics in the status bar.
  bool showCompare = false;
  std::vector<Vec2> compareTrajectory;
  // Per-point lateral deviation (signed, metres) matching compareTrajectory.
  // Used for per-segment colouring: red where |dev| > threshold, green otherwise.
  std::vector<double> compareLateralDev;
  double compareThreshold = 0.1;
  bool compareMetricsValid = false;
  double compareLateralRms = 0.0;
  double compareLateralMax = 0.0;
  bool comparePass = false;
};

class Renderer {
 public:
  Renderer();
  ~Renderer();

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  void resize(int framebufferWidth, int framebufferHeight);
  // Switches the online tile source; local disk tiles are always preferred.
  void setTileUrl(const std::string& url);
  // Releases OpenGL resources; call while the context is still current.
  void shutdown();
  void render(const Document& document, const Camera& camera, const RenderState& state,
              const std::string& statusText = {}, const std::string& helpText = {},
              const std::string& inputText = {}, const std::string& shortcutText = {},
              const std::string& routeText = {});

 private:
  using Color = std::array<float, 4>;
  struct Vertex {
    float x;
    float y;
  };
  struct TileVertex {
    float x;
    float y;
    float u;
    float v;
  };

  void initializeGraphics();
  void releaseGraphics();
  void drawBaseMap(const Camera& camera);
  void drawDocument(const Document& document, const Camera& camera,
                    const RenderState& state);
  void drawWorldPolyline(const std::vector<Vec2>& points, const Camera& camera,
                         float width, const Color& color);
  // Draws the polyline in runs of equal class, one draw call per run.
  void drawColoredRuns(const std::vector<Vec2>& points, const std::vector<int>& classes,
                       const Camera& camera, float width,
                       const std::vector<Color>& palette, const Color& fallback);
  void drawHeadingArrow(Vec2 center, double headingDeg, float length, const Color& color);
  void drawDeviationTicks(const std::vector<Vec2>& traj,
                          const std::vector<double>& lateral_dev,
                          double threshold, const Camera& camera);
  void drawScreenPolyline(const std::vector<Vec2>& points, float width,
                          const Color& color);
  void drawCircle(Vec2 center, float radius, const Color& color);
  void drawRect(float x, float y, float width, float height, const Color& color);
  void drawAttributeMarkers(const std::vector<GeoPoint>& points, const Camera& camera,
                            float alpha);
  void drawPoiMarkers(const Document& document, const Camera& camera);
  void drawDiamond(Vec2 center, float radius, const Color& color);
  void drawSolid(const std::vector<Vertex>& vertices, const Color& color);
  void drawTextBlock(const std::string& text, float x, float y, float height,
                     const Color& color);
  void drawPanel(const std::string& text, float rightMargin, float topMargin,
                 float pixelHeight, bool bottomAnchored);

  int width_ = 0;
  int height_ = 0;
  TileManager tileManager_;
  TextRenderer textRenderer_;

  GLuint solidProgram_ = 0;
  GLuint tileProgram_ = 0;
  GLuint solidVertexArray_ = 0;
  GLuint solidVertexBuffer_ = 0;
  GLuint tileVertexArray_ = 0;
  GLuint tileVertexBuffer_ = 0;
  int solidViewportUniform_ = -1;
  int solidColorUniform_ = -1;
  int tileViewportUniform_ = -1;
  int tileTextureUniform_ = -1;
};

}  // namespace gme::render
