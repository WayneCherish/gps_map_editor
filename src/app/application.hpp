#pragma once

#include "core/align.hpp"
#include "core/compare_mode.hpp"
#include "core/document.hpp"
#include "core/history.hpp"
#include "io/hil_client.hpp"
#include "render/camera.hpp"
#include "render/renderer.hpp"

#include <GLFW/glfw3.h>

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace gme::app {

class Application {
 public:
  Application();
  ~Application();

  Application(const Application&) = delete;
  Application& operator=(const Application&) = delete;

  int run(int argc, char** argv);

 private:
  enum class InputMode {
    None,
    OpenFile,
    ImportFile,
    SaveFile,
    SaveAsFile,
    ExportOsm,
    ExportCsv,
    Command,
  };

  // Two-point alignment workflow: pick a track node, then the matching map
  // position, twice. Preview is shown before the transform is baked in.
  enum class AlignStage {
    None,
    PickTrackFirst,
    PickMapFirst,
    PickTrackSecond,
    PickMapSecond,
    Preview,
    PickTrackThird,
    PickMapThird,
  };

  static void onKey(GLFWwindow* window, int key, int scancode, int action, int mods);
  static void onChar(GLFWwindow* window, unsigned int codepoint);
  static void onMouseButton(GLFWwindow* window, int button, int action, int mods);
  static void onCursor(GLFWwindow* window, double x, double y);
  static void onScroll(GLFWwindow* window, double xOffset, double yOffset);
  static void onFramebufferSize(GLFWwindow* window, int width, int height);

  void handleKey(int key, int action, int mods);
  void handleChar(unsigned int codepoint);
  void handleMouseButton(int button, int action, int mods);
  void handleCursor(double x, double y);
  void handleScroll(double xOffset, double yOffset);
  void zoomAtCenter(double wheelSteps);
  void handleFramebufferSize(int width, int height);

  void openPath(const std::string& path, std::int64_t osmLaneId = 0);
  void importPath(const std::string& path);
  void savePath(const std::string& path);
  void beginInput(InputMode mode, std::string prompt, std::string initial = {});
  void commitInput();
  void executeCommand(const std::string& command);
  void updateStatus();
  void fitView();
  void applyProjectView();
  void prepareProjectForSave(const std::string& path);
  void markLaneEdited();
  void switchRoute(int delta);
  void toggleAttributeOnSelection(const std::string& key);
  void mergeRoute(int index);
  void stitchAllRoutes();
  void resetHistory();
  std::string helpText() const;
  std::string shortcutText() const;
  std::string routeText() const;
  std::string trackText() const;

  render::Vec2 mouseToScreen(double x, double y) const;
  int nodeAt(render::Vec2 screen) const;
  bool segmentAt(render::Vec2 screen, std::size_t& index) const;
  void selectSingle(int index);
  void clearSelection();
  void deleteSelection();
  void insertPointAt(std::size_t segment, render::Vec2 screen);
  void pushLaneChange();

  void startAlignment();
  void cancelAlignment(bool silent = false);
  void handleAlignmentClick(render::Vec2 screen);
  void updateAlignmentPreview();
  void applyAlignment();

  // Build GLOBAL_TRAJ + MAP_META from the current document's active lane and
  // send them to the requester (Orin). Called from the MapRequestServer callback.
  bool sendGlobalTrajAndMapMeta(const std::string& target_ip, uint16_t target_port);

  GLFWwindow* window_ = nullptr;
  render::Renderer renderer_;
  render::Camera camera_;
  render::RenderState renderState_;
  Document document_;
  LaneHistory history_;

  int framebufferWidth_ = 1280;
  int framebufferHeight_ = 800;
  double windowWidth_ = 1280.0;
  double windowHeight_ = 800.0;
  double cursorX_ = 0.0;
  double cursorY_ = 0.0;

  bool draggingNode_ = false;
  bool panning_ = false;
  bool boxSelecting_ = false;
  bool laneDirtyDuringDrag_ = false;
  int draggedNode_ = -1;
  bool movedDuringDrag_ = false;
  render::Vec2 dragStartScreen_;
  render::Vec2 boxStart_;
  std::set<int> selection_;
  double lastClickTime_ = -1.0;
  double lastClickX_ = 0.0;
  double lastClickY_ = 0.0;

  bool showHelp_ = false;
  bool showBaseMap_ = true;
  bool showOtherRoutes_ = true;
  bool showGuidance_ = false;
  bool showSpeedProfile_ = false;
  // HiL consistency compare mode: toggle with 'C', start UDP listener with
  // :hil <port>. Rendered as reference lane + received vehicle-state history.
  bool showCompare_ = false;
  std::unique_ptr<CompareMode> compareMode_;
  std::unique_ptr<HilClient> hilClient_;
  std::unique_ptr<MapRequestServer> mapRequestServer_;
  std::string compareStatus_;
  std::string message_;
  std::string error_;
  std::string statusText_;

  InputMode inputMode_ = InputMode::None;
  std::string inputPrompt_;
  std::string inputBuffer_;
  std::size_t inputCursor_ = 0;

  AlignStage alignStage_ = AlignStage::None;
  int alignTrackNode_ = -1;
  GeoPoint alignPendingTrack_;
  std::vector<AlignAnchor> alignAnchors_;
  Similarity alignTransform_;
  std::vector<GeoPoint> alignPreview_;
};

}  // namespace gme::app
