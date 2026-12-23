#include "app/application.hpp"

#include "core/geo.hpp"
#include "core/geometry.hpp"
#include "io/document_io.hpp"
#include <hil_transport/codec.hpp>

#include <GL/glew.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <thread>
#include <vector>

namespace gme::app {
namespace {

constexpr double kNodePickRadiusPixels = 9.0;
constexpr double kSegmentPickRadiusPixels = 7.0;
constexpr double kDoubleClickSeconds = 0.35;

std::string trim(std::string value) {
  const auto notSpace = [](unsigned char character) {
    return !std::isspace(character);
  };
  value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
  value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
  return value;
}

std::string lowercase(std::string value) {
  for (char& character : value) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  }
  return value;
}

std::vector<std::string> splitWhitespace(const std::string& text) {
  std::istringstream input(text);
  std::vector<std::string> tokens;
  std::string token;
  while (input >> token) tokens.push_back(token);
  return tokens;
}

render::Vec2 toMercator(const GeoPoint& point) {
  return render::wgs84ToWebMercator(point.latitudeDeg, point.longitudeDeg);
}

const char* pointRoleText(PointRole role) {
  switch (role) {
    case PointRole::Start: return "start";
    case PointRole::End: return "end";
    case PointRole::Middle: return "middle";
  }
  return "middle";
}

double distanceToSegment(render::Vec2 point, render::Vec2 a, render::Vec2 b) {
  const double dx = b.x - a.x;
  const double dy = b.y - a.y;
  const double lengthSquared = dx * dx + dy * dy;
  if (lengthSquared < 1e-12) return std::hypot(point.x - a.x, point.y - a.y);
  double t = ((point.x - a.x) * dx + (point.y - a.y) * dy) / lengthSquared;
  t = std::clamp(t, 0.0, 1.0);
  const double x = a.x + t * dx;
  const double y = a.y + t * dy;
  return std::hypot(point.x - x, point.y - y);
}

// ISO-8601 UTC timestamp used for project / import metadata.
std::string nowIso8601() {
  const std::time_t now = std::time(nullptr);
  std::tm utc{};
  gmtime_r(&now, &utc);
  char buffer[32] = {};
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return buffer;
}

std::string sourceFormatOf(const std::string& path) {
  std::string extension = lowercase(std::filesystem::path(path).extension().string());
  if (!extension.empty() && extension.front() == '.') extension.erase(extension.begin());
  return extension;
}

// Converts a tile zoom level into the camera scale used by the renderer.
double zoomToPixelsPerMeter(double zoom) {
  return std::exp2(zoom) * 256.0 / render::kWebMercatorWorldSize;
}

double pixelsPerMeterToZoom(double pixelsPerMeter) {
  return std::log2(pixelsPerMeter * render::kWebMercatorWorldSize / 256.0);
}

}  // namespace

Application::Application() : history_(document_.lane()) {}

Application::~Application() {
  if (window_ != nullptr) glfwDestroyWindow(window_);
}

int Application::run(int argc, char** argv) {
  // GLEW needs a GLX context, so prefer X11 when it is available (XWayland counts).
  if (std::getenv("DISPLAY") != nullptr) {
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
  }
  if (glfwInit() != GLFW_TRUE) {
    glfwInitHint(GLFW_PLATFORM, GLFW_ANY_PLATFORM);
    if (glfwInit() != GLFW_TRUE) {
      std::fprintf(stderr, "failed to initialize GLFW\n");
      return 1;
    }
  }
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);

  window_ = glfwCreateWindow(1280, 800, "GPS Track Map Editor", nullptr, nullptr);
  if (window_ == nullptr) {
    std::fprintf(stderr, "failed to create window (is a display available?)\n");
    glfwTerminate();
    return 1;
  }
  glfwMakeContextCurrent(window_);
  glfwSwapInterval(1);
  glfwSetWindowUserPointer(window_, this);
  glfwSetKeyCallback(window_, &Application::onKey);
  glfwSetCharCallback(window_, &Application::onChar);
  glfwSetMouseButtonCallback(window_, &Application::onMouseButton);
  glfwSetCursorPosCallback(window_, &Application::onCursor);
  glfwSetScrollCallback(window_, &Application::onScroll);
  glfwSetFramebufferSizeCallback(window_, &Application::onFramebufferSize);

  glewExperimental = GL_TRUE;
  if (glewInit() != GLEW_OK) {
    std::fprintf(stderr, "failed to initialize GLEW\n");
    glfwDestroyWindow(window_);
    window_ = nullptr;
    glfwTerminate();
    return 1;
  }
  glGetError();

  int width = 0;
  int height = 0;
  glfwGetFramebufferSize(window_, &width, &height);
  handleFramebufferSize(width, height);

  if (argc > 1) openPath(argv[1]);

  while (glfwWindowShouldClose(window_) == 0) {
    renderer_.resize(framebufferWidth_, framebufferHeight_);

    renderState_.showBaseMap = showBaseMap_;
    renderState_.showOtherRoutes = showOtherRoutes_;
    renderState_.showGuidance = showGuidance_;
    renderState_.showSpeedProfile = showSpeedProfile_;
    renderState_.showCompare = showCompare_;
    renderState_.selectedNodes.assign(selection_.begin(), selection_.end());
    renderState_.selectedNode = selection_.empty() ? -1 : *selection_.begin();
    renderState_.boxSelecting = boxSelecting_;
    renderState_.boxX0 = static_cast<float>(boxStart_.x);
    renderState_.boxY0 = static_cast<float>(boxStart_.y);
    renderState_.boxX1 = static_cast<float>(mouseToScreen(cursorX_, cursorY_).x);
    renderState_.boxY1 = static_cast<float>(mouseToScreen(cursorX_, cursorY_).y);

    renderState_.alignPreview.clear();
    renderState_.alignTrackPoints.clear();
    renderState_.alignMapPoints.clear();
    if (alignStage_ != AlignStage::None) {
      renderState_.alignPreview.reserve(alignPreview_.size());
      for (const GeoPoint& point : alignPreview_) {
        renderState_.alignPreview.push_back(toMercator(point));
      }
      for (const AlignAnchor& anchor : alignAnchors_) {
        renderState_.alignTrackPoints.push_back(toMercator(anchor.track));
        renderState_.alignMapPoints.push_back(toMercator(anchor.map));
      }
      if (alignTrackNode_ >= 0) {
        renderState_.alignTrackPoints.push_back(toMercator(alignPendingTrack_));
      }
    }

    // HiL compare mode: feed received vehicle states into the render state so
    // the renderer can draw the actual trajectory over the reference lane.
    renderState_.compareTrajectory.clear();
    renderState_.compareLateralDev.clear();
    renderState_.compareMetricsValid = false;
    if (showCompare_ && compareMode_ && compareMode_->hasStates()) {
      auto states = compareMode_->getRecentStates(2000);
      renderState_.compareTrajectory.reserve(states.size());
      renderState_.compareLateralDev.reserve(states.size());
      for (const auto& s : states) {
        // Convert ENU (x=east, y=north) to Web Mercator for overlay.
        // The document origin defines the ENU frame; if absent, skip.
        if (document_.origin.valid) {
          GeodeticPoint geo;
          geo.latitudeDeg = document_.origin.latitudeDeg;
          geo.longitudeDeg = document_.origin.longitudeDeg;
          EnuPoint enu;
          enu.east = s.x;
          enu.north = s.y;
          enu.up = 0.0;
          auto merc = gme::geodeticToWebMercator(
              gme::enuToGeodetic(enu, document_.origin));
          renderState_.compareTrajectory.push_back({merc.x, merc.y});
          // Compute per-point lateral deviation for per-segment colouring.
          auto lat = compareMode_->projectState(s);
          renderState_.compareLateralDev.push_back(lat.value_or(0.0));
        }
      }
      if (!renderState_.compareTrajectory.empty()) {
        auto metrics = compareMode_->computeMetrics();
        renderState_.compareMetricsValid = true;
        renderState_.compareLateralRms = metrics.lateral_rms;
        renderState_.compareLateralMax = metrics.lateral_max;
        renderState_.comparePass = metrics.pass;
        renderState_.compareThreshold = metrics.threshold_m;
      }
    }

    updateStatus();
    renderer_.render(document_, camera_, renderState_, statusText_,
                     showHelp_ ? helpText() : std::string{},
                     inputMode_ == InputMode::None ? std::string{}
                                                   : inputPrompt_ + inputBuffer_,
                     shortcutText(), routeText());

    glfwSwapBuffers(window_);
    glfwWaitEventsTimeout(0.03);
  }

  renderer_.shutdown();
  glfwDestroyWindow(window_);
  window_ = nullptr;
  glfwTerminate();
  return 0;
}

void Application::onKey(GLFWwindow* window, int key, int, int action, int mods) {
  static_cast<Application*>(glfwGetWindowUserPointer(window))->handleKey(key, action, mods);
}

void Application::onChar(GLFWwindow* window, unsigned int codepoint) {
  static_cast<Application*>(glfwGetWindowUserPointer(window))->handleChar(codepoint);
}

void Application::onMouseButton(GLFWwindow* window, int button, int action, int mods) {
  static_cast<Application*>(glfwGetWindowUserPointer(window))
      ->handleMouseButton(button, action, mods);
}

void Application::onCursor(GLFWwindow* window, double x, double y) {
  static_cast<Application*>(glfwGetWindowUserPointer(window))->handleCursor(x, y);
}

void Application::onScroll(GLFWwindow* window, double xOffset, double yOffset) {
  static_cast<Application*>(glfwGetWindowUserPointer(window))
      ->handleScroll(xOffset, yOffset);
}

void Application::onFramebufferSize(GLFWwindow* window, int width, int height) {
  static_cast<Application*>(glfwGetWindowUserPointer(window))
      ->handleFramebufferSize(width, height);
}

void Application::handleFramebufferSize(int width, int height) {
  framebufferWidth_ = std::max(1, width);
  framebufferHeight_ = std::max(1, height);
  camera_.resize(framebufferWidth_, framebufferHeight_);
  int windowWidth = 1;
  int windowHeight = 1;
  if (window_ != nullptr) glfwGetWindowSize(window_, &windowWidth, &windowHeight);
  windowWidth_ = std::max(1, windowWidth);
  windowHeight_ = std::max(1, windowHeight);
}

render::Vec2 Application::mouseToScreen(double x, double y) const {
  return {x * framebufferWidth_ / windowWidth_,
          y * framebufferHeight_ / windowHeight_};
}

void Application::handleKey(int key, int action, int mods) {
  if (action == GLFW_RELEASE) return;
  const bool control = (mods & GLFW_MOD_CONTROL) != 0;
  const bool shift = (mods & GLFW_MOD_SHIFT) != 0;

  if (inputMode_ != InputMode::None) {
    switch (key) {
      case GLFW_KEY_ENTER:
      case GLFW_KEY_KP_ENTER:
        commitInput();
        return;
      case GLFW_KEY_ESCAPE:
        inputMode_ = InputMode::None;
        inputBuffer_.clear();
        return;
      case GLFW_KEY_BACKSPACE:
        if (inputCursor_ > 0 && !inputBuffer_.empty()) {
          inputBuffer_.erase(inputCursor_ - 1, 1);
          --inputCursor_;
        }
        return;
      case GLFW_KEY_DELETE:
        if (inputCursor_ < inputBuffer_.size()) inputBuffer_.erase(inputCursor_, 1);
        return;
      case GLFW_KEY_LEFT:
        if (inputCursor_ > 0) --inputCursor_;
        return;
      case GLFW_KEY_RIGHT:
        if (inputCursor_ < inputBuffer_.size()) ++inputCursor_;
        return;
      case GLFW_KEY_HOME:
        inputCursor_ = 0;
        return;
      case GLFW_KEY_END:
        inputCursor_ = inputBuffer_.size();
        return;
      case GLFW_KEY_V:
        if (control) {
          if (const char* clipboard = glfwGetClipboardString(window_)) {
            inputBuffer_.insert(inputCursor_, clipboard);
            inputCursor_ += std::string(clipboard).size();
          }
        }
        return;
      default:
        return;
    }
  }

  if (alignStage_ != AlignStage::None) {
    if (key == GLFW_KEY_ESCAPE) {
      cancelAlignment();
      return;
    }
    if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) {
      if (alignStage_ == AlignStage::Preview) applyAlignment();
      return;
    }
    if (key == GLFW_KEY_T && alignStage_ == AlignStage::Preview) {
      alignStage_ = AlignStage::PickTrackThird;
      message_ = "align: click track point 3";
      error_.clear();
      return;
    }
    if (key == GLFW_KEY_A) {
      cancelAlignment();
      return;
    }
    if (key == GLFW_KEY_F1) {
      showHelp_ = !showHelp_;
      return;
    }
    // Swallow other shortcuts so the track is not edited mid-alignment.
    return;
  }

  if (control) {
    switch (key) {
      case GLFW_KEY_O:
        if (shift) {
          beginInput(InputMode::ImportFile, "import route: ");
        } else {
          beginInput(InputMode::OpenFile, "open: ");
        }
        return;
      case GLFW_KEY_S: {
        const std::string extension = lowercase(document_.filePath.extension().string());
        const bool projectOpen = extension == ".yaml" || extension == ".yml" ||
                                  extension == ".geojson" || extension == ".json";
        std::filesystem::path defaultPath = document_.filePath;
        if (!projectOpen) {
          // YAML is the primary save format: editing any imported track
          // (CSV/OSM/GeoJSON) defaults to saving a .yaml next to the source.
          const std::filesystem::path directory =
              document_.filePath.empty() ? std::filesystem::current_path()
                                         : document_.filePath.parent_path();
          defaultPath = directory / "map.yaml";
        }
        if (!shift && projectOpen) {
          savePath(document_.filePath.string());
        } else {
          beginInput(shift ? InputMode::SaveAsFile : InputMode::SaveFile,
                     shift ? "save as: " : "save: ", defaultPath.string());
        }
        return;
      }
      case GLFW_KEY_E: {
        const std::filesystem::path directory =
            document_.filePath.empty() ? std::filesystem::current_path()
                                       : document_.filePath.parent_path();
        beginInput(shift ? InputMode::ExportCsv : InputMode::ExportOsm,
                   shift ? "export csv: " : "export lanelet2: ",
                   (shift ? (directory / "centerline.csv")
                          : (directory / "lanelet2_map.osm"))
                       .string());
        return;
      }
      case GLFW_KEY_Z:
        if (history_.undo()) {
          document_.lane() = history_.current();
          recomputeDerived(document_);
          clearSelection();
          message_ = "undo";
        }
        return;
      case GLFW_KEY_Y:
        if (history_.redo()) {
          document_.lane() = history_.current();
          recomputeDerived(document_);
          clearSelection();
          message_ = "redo";
        }
        return;
      case GLFW_KEY_M:
        stitchAllRoutes();
        return;
      default:
        return;
    }
  }

  switch (key) {
    case GLFW_KEY_F1:
      showHelp_ = !showHelp_;
      break;
    case GLFW_KEY_F:
      fitView();
      break;
    case GLFW_KEY_B:
      showBaseMap_ = !showBaseMap_;
      break;
    case GLFW_KEY_R:
      showOtherRoutes_ = !showOtherRoutes_;
      break;
    case GLFW_KEY_G:
      showGuidance_ = !showGuidance_;
      message_ = showGuidance_
                     ? "guidance overlay on: heading arrows + 10 m lookahead"
                     : "guidance overlay off";
      error_.clear();
      break;
    case GLFW_KEY_K:
      showSpeedProfile_ = !showSpeedProfile_;
      message_ = showSpeedProfile_
                     ? "speed profile on: colour by combined speed limit (grey = no curvature)"
                     : "speed profile off";
      error_.clear();
      break;
    case GLFW_KEY_C:
      showCompare_ = !showCompare_;
      message_ = showCompare_
                     ? "HiL compare mode on: :hil <port> to start UDP listener"
                     : "HiL compare mode off";
      error_.clear();
      break;
    case GLFW_KEY_A:
      startAlignment();
      break;
    case GLFW_KEY_EQUAL:
    case GLFW_KEY_KP_ADD:
      zoomAtCenter(1.0);
      break;
    case GLFW_KEY_MINUS:
    case GLFW_KEY_KP_SUBTRACT:
      zoomAtCenter(-1.0);
      break;
    case GLFW_KEY_1:
      toggleAttributeOnSelection("stop");
      break;
    case GLFW_KEY_2:
      toggleAttributeOnSelection("gate");
      break;
    case GLFW_KEY_3:
      toggleAttributeOnSelection("berth_wait");
      break;
    case GLFW_KEY_4:
      toggleAttributeOnSelection("lane_change_start");
      break;
    case GLFW_KEY_5:
      toggleAttributeOnSelection("lane_change_end");
      break;
    case GLFW_KEY_6:
      toggleAttributeOnSelection("unload");
      break;
    case GLFW_KEY_7:
      toggleAttributeOnSelection("charge");
      break;
    case GLFW_KEY_LEFT_BRACKET:
      switchRoute(-1);
      break;
    case GLFW_KEY_RIGHT_BRACKET:
      switchRoute(1);
      break;
    case GLFW_KEY_DELETE:
    case GLFW_KEY_BACKSPACE:
      deleteSelection();
      break;
    case GLFW_KEY_ESCAPE:
      clearSelection();
      break;
    case GLFW_KEY_SEMICOLON:
    case GLFW_KEY_SLASH:
      beginInput(InputMode::Command, "> ");
      break;
    default:
      break;
  }
}

void Application::handleChar(unsigned int codepoint) {
  if (inputMode_ == InputMode::None) return;
  if (codepoint < 32 || codepoint > 126) return;
  inputBuffer_.insert(inputCursor_, 1, static_cast<char>(codepoint));
  ++inputCursor_;
}

void Application::beginInput(InputMode mode, std::string prompt, std::string initial) {
  inputMode_ = mode;
  inputPrompt_ = std::move(prompt);
  inputBuffer_ = std::move(initial);
  inputCursor_ = inputBuffer_.size();
}

void Application::commitInput() {
  const InputMode mode = inputMode_;
  const std::string value = trim(inputBuffer_);
  inputMode_ = InputMode::None;
  inputBuffer_.clear();
  inputCursor_ = 0;
  if (value.empty() && mode != InputMode::Command) {
    error_ = "empty path";
    return;
  }
  switch (mode) {
    case InputMode::OpenFile:
      openPath(value);
      break;
    case InputMode::ImportFile:
      importPath(value);
      break;
    case InputMode::SaveFile:
    case InputMode::SaveAsFile:
    case InputMode::ExportOsm:
    case InputMode::ExportCsv:
      savePath(value);
      break;
    case InputMode::Command:
      executeCommand(value);
      break;
    case InputMode::None:
      break;
  }
}

void Application::openPath(const std::string& path, std::int64_t osmLaneId) {
  try {
    document_ = openDocument(path, osmLaneId);
    if (document_.routes.empty()) document_.lane();
    if (document_.activeRoute < 0 ||
        document_.activeRoute >= static_cast<int>(document_.routes.size())) {
      document_.activeRoute = 0;
    }
    history_.reset(document_.lane());
    clearSelection();
    error_.clear();
    message_ = "opened " + path + " (" + std::to_string(document_.routes.size()) +
               " route(s), " + std::to_string(document_.lane().centerline.size()) +
               " active points)";
    applyProjectView();
    // Follow the project's recorded tile source unless the environment wins.
    const char* environmentUrl = std::getenv("GME_TILE_URL");
    if ((environmentUrl == nullptr || environmentUrl[0] == '\0') &&
        !document_.basemap.source.empty()) {
      renderer_.setTileUrl(document_.basemap.source);
    }
  } catch (const std::exception& exception) {
    error_ = exception.what();
  }
}

void Application::importPath(const std::string& path) {
  try {
    Document imported = openDocument(path);
    if (imported.routes.empty()) throw std::runtime_error("imported file has no route");
    std::int64_t nextId = 0;
    for (const Lane& lane : document_.routes) nextId = std::max(nextId, lane.id);
    const std::string stem = std::filesystem::path(path).stem().string();
    std::error_code absoluteError;
    const std::filesystem::path absolutePath = std::filesystem::absolute(path, absoluteError);
    const std::string recordedPath = absoluteError ? path : absolutePath.string();
    const std::string format = sourceFormatOf(path);
    const std::string importedAt = nowIso8601();
    const int firstNew = static_cast<int>(document_.routes.size());
    for (Lane& lane : imported.routes) {
      lane.id = ++nextId;
      if (lane.name.empty() || lane.name == "route") lane.name = stem;
      lane.status = "raw";
      lane.sourcePath = recordedPath;
      lane.sourceFormat = format;
      lane.importedAt = importedAt;
      document_.routes.push_back(std::move(lane));
    }
    if (document_.name.empty()) document_.name = stem;
    document_.activeRoute = firstNew;
    recomputeDerived(document_);
    history_.reset(document_.lane());
    clearSelection();
    fitView();
    error_.clear();
    message_ = "imported " + path + " as route " + std::to_string(firstNew + 1);
  } catch (const std::exception& exception) {
    error_ = exception.what();
  }
}

void Application::savePath(const std::string& path) {
  try {
    const std::string extension =
        lowercase(std::filesystem::path(path).extension().string());
    if (extension == ".yaml" || extension == ".yml") prepareProjectForSave(path);
    saveDocument(document_, path);
    document_.filePath = path;
    error_.clear();
    message_ = "saved " + path;
  } catch (const std::exception& exception) {
    error_ = exception.what();
  }
}

void Application::executeCommand(const std::string& command) {
  const std::vector<std::string> tokens = splitWhitespace(command);
  if (tokens.empty()) return;
  std::string rawName = tokens[0];
  // The UI prompt shows ":" while keeping command bodies colon-free, but users
  // often type the documented command form (`:hil start 15500`) verbatim.
  // Accept both forms by normalising a leading colon in the first token.
  if (!rawName.empty() && rawName.front() == ':') rawName.erase(rawName.begin());
  const std::string name = lowercase(rawName);
  const Lane before = document_.lane();
  const GuidanceOptions optionsBefore = document_.guidanceOptions;
  bool laneChanged = false;
  // Guidance tuning only affects derived values: recompute, but do not mark the
  // track as edited or push an undo entry.
  bool recomputeOnly = false;

  const auto valueOf = [](const std::string& token) -> std::string {
    const std::size_t equals = token.find('=');
    return equals == std::string::npos ? std::string{} : token.substr(equals + 1);
  };
  const auto parseNumber = [](const std::string& text, double& output) {
    try {
      std::size_t consumed = 0;
      output = std::stod(text, &consumed);
      return consumed == text.size() && std::isfinite(output);
    } catch (const std::exception&) {
      return false;
    }
  };
  const auto joinTokens = [&tokens](std::size_t start) {
    std::string result;
    for (std::size_t i = start; i < tokens.size(); ++i) {
      if (!result.empty()) result += ' ';
      result += tokens[i];
    }
    return result;
  };

  try {
    if (name == "set") {
      if (tokens.size() < 2) {
        std::ostringstream current;
        current.setf(std::ios::fixed);
        current.precision(2);
        current << "guidance params: lookahead " << document_.guidanceOptions.lookaheadM
                << " m | curve span " << document_.guidanceOptions.curvatureHalfSpanM
                << " m | lat acc "
                << document_.guidanceOptions.maxLateralAccelerationMps2 << " m/s2";
        message_ = current.str();
        return;
      }
      for (std::size_t i = 1; i < tokens.size(); ++i) {
        const std::string key = lowercase(tokens[i].substr(0, tokens[i].find('=')));
        const std::string value = valueOf(tokens[i]);
        double numeric = 0.0;
        if (key == "width") {
          if (!parseNumber(value, numeric) || numeric <= 0.0) {
            throw std::runtime_error("width must be a positive number");
          }
          document_.lane().width = numeric;
          laneChanged = true;
        } else if (key == "speed") {
          if (!parseNumber(value, numeric) || numeric < 0.0) {
            throw std::runtime_error("speed must be a non-negative number");
          }
          document_.lane().speedLimitKph = numeric;
          laneChanged = true;
        } else if (key == "direction") {
          const std::string direction = lowercase(value);
          if (direction == "forward") {
            document_.lane().direction = LaneDirection::Forward;
          } else if (direction == "backward") {
            document_.lane().direction = LaneDirection::Backward;
          } else if (direction == "bidirectional" || direction == "both") {
            document_.lane().direction = LaneDirection::Bidirectional;
          } else {
            throw std::runtime_error("direction must be forward, backward or bidirectional");
          }
          laneChanged = true;
        } else if (key == "lookahead") {
          if (!parseNumber(value, numeric) || numeric <= 0.0 || numeric > 200.0) {
            throw std::runtime_error("lookahead must be in (0, 200] metres");
          }
          document_.guidanceOptions.lookaheadM = numeric;
          recomputeOnly = true;
        } else if (key == "curve_span" || key == "curve_span_m" || key == "curv_span") {
          if (!parseNumber(value, numeric) || numeric < 0.2 || numeric > 50.0) {
            throw std::runtime_error("curve span must be in [0.2, 50] metres");
          }
          document_.guidanceOptions.curvatureHalfSpanM = numeric;
          recomputeOnly = true;
        } else if (key == "lat_acc" || key == "lat_accel") {
          if (!parseNumber(value, numeric) || numeric <= 0.0 || numeric > 20.0) {
            throw std::runtime_error("lat_acc must be in (0, 20] m/s2");
          }
          document_.guidanceOptions.maxLateralAccelerationMps2 = numeric;
          recomputeOnly = true;
        } else {
          throw std::runtime_error("unknown set key: " + key);
        }
      }
    } else if (name == "dedup") {
      double distance = 0.05;
      for (std::size_t i = 1; i < tokens.size(); ++i) {
        if (!parseNumber(valueOf(tokens[i]), distance) || distance < 0.0) {
          throw std::runtime_error("dedup distance must be non-negative");
        }
      }
      document_.lane().centerline =
          removeDuplicatePoints(document_.lane().centerline, distance);
      laneChanged = true;
    } else if (name == "resample") {
      double spacing = 1.0;
      bool provided = false;
      for (std::size_t i = 1; i < tokens.size(); ++i) {
        if (lowercase(tokens[i].substr(0, tokens[i].find('='))) == "spacing") {
          if (!parseNumber(valueOf(tokens[i]), spacing) || spacing <= 0.0) {
            throw std::runtime_error("resample spacing must be positive");
          }
          provided = true;
        }
      }
      if (!provided) throw std::runtime_error("usage: :resample spacing=1.0");
      document_.lane().centerline =
          resampleByArcLength(document_.lane().centerline, spacing);
      laneChanged = true;
    } else if (name == "smooth") {
      long long iterations = 1;
      for (std::size_t i = 1; i < tokens.size(); ++i) {
        try {
          iterations = std::stoll(valueOf(tokens[i]));
        } catch (const std::exception&) {
          throw std::runtime_error("smooth iterations must be an integer");
        }
      }
      if (iterations < 1 || iterations > 10) {
        throw std::runtime_error("smooth iterations must be between 1 and 10");
      }
      document_.lane().centerline =
          chaikin(document_.lane().centerline, static_cast<std::size_t>(iterations));
      laneChanged = true;
    } else if (name == "attr") {
      if (tokens.size() < 2) {
        throw std::runtime_error(
            "usage: :attr stop|gate|berth_wait|lane_change_start|lane_change_end|"
            "unload|charge|clear|list");
      }
      const std::string key = normalizePointAttribute(tokens[1]);
      if (key == "list") {
        message_ = "attributes: stop gate berth_wait lane_change_start "
                   "lane_change_end unload charge";
        return;
      }
      if (selection_.empty()) throw std::runtime_error("select points first");
      const bool clear = key == "clear";
      if (!clear && !isKnownPointAttribute(key)) {
        throw std::runtime_error("unknown attribute: " + key);
      }
      std::size_t changed = 0;
      if (clear) {
        for (const int index : selection_) {
          if (index < 0 ||
              static_cast<std::size_t>(index) >= document_.lane().centerline.size()) {
            continue;
          }
          GeoPoint& point = document_.lane().centerline[static_cast<std::size_t>(index)];
          if (!point.attributes.empty()) {
            point.attributes.clear();
            ++changed;
          }
        }
      } else {
        bool allHave = true;
        for (const int index : selection_) {
          if (index < 0 ||
              static_cast<std::size_t>(index) >= document_.lane().centerline.size()) {
            continue;
          }
          if (!hasPointAttribute(document_.lane().centerline[static_cast<std::size_t>(index)],
                                 key)) {
            allHave = false;
            break;
          }
        }
        for (const int index : selection_) {
          if (index < 0 ||
              static_cast<std::size_t>(index) >= document_.lane().centerline.size()) {
            continue;
          }
          setPointAttribute(document_.lane().centerline[static_cast<std::size_t>(index)], key,
                            !allHave);
          ++changed;
        }
      }
      laneChanged = true;
      message_ = std::to_string(changed) + " point(s) updated";
    } else if (name == "point") {
      if (selection_.empty()) throw std::runtime_error("select points first");
      const std::size_t count = document_.lane().guidance.size();
      if (tokens.size() < 2) {
        std::ostringstream current;
        current.setf(std::ios::fixed);
        current.precision(2);
        for (const int index : selection_) {
          if (index < 0 || static_cast<std::size_t>(index) >= count) continue;
          const PointGuidance& guidance = document_.lane().guidance[
              static_cast<std::size_t>(index)];
          current << '#' << index << " origin ";
          if (guidance.hasSourceLimit) {
            current << guidance.sourceLimitKph;
          } else {
            current << '-';
          }
          current << " kph | max " << guidance.maxSpeedKph << " kph"
                  << (guidance.hasMaxOverride ? " (point)" : " (track)")
                  << " | effective " << guidance.speedLimitKph << " kph\n";
        }
        message_ = current.str();
        return;
      }
      std::size_t changed = 0;
      for (std::size_t i = 1; i < tokens.size(); ++i) {
        const std::string key = lowercase(tokens[i].substr(0, tokens[i].find('=')));
        const std::string value = valueOf(tokens[i]);
        if (key != "origin" && key != "max") {
          throw std::runtime_error("usage: :point origin=<kph|clear> max=<kph|clear>");
        }
        const bool clear = lowercase(value) == "clear";
        double numeric = 0.0;
        if (!clear && (!parseNumber(value, numeric) || numeric < 0.0)) {
          throw std::runtime_error(key + " must be a non-negative number or clear");
        }
        for (const int index : selection_) {
          if (index < 0 || static_cast<std::size_t>(index) >= count) continue;
          PointGuidance& guidance =
              document_.lane().guidance[static_cast<std::size_t>(index)];
          if (key == "origin") {
            guidance.hasSourceLimit = !clear;
            guidance.sourceLimitKph = clear ? 0.0 : numeric;
          } else {
            guidance.hasMaxOverride = !clear;
            if (clear) {
              guidance.maxSpeedKph = document_.lane().speedLimitKph;
            } else {
              guidance.maxSpeedKph = numeric;
            }
          }
          ++changed;
        }
      }
      laneChanged = true;
      message_ = std::to_string(changed) + " limit(s) updated";
    } else if (name == "route") {
      if (tokens.size() < 2) {
        throw std::runtime_error("usage: :route <index>|list|name <text>|kind <text>|delete <index>");
      }
      const std::string action = lowercase(tokens[1]);
      if (action == "list") {
        message_ = routeText();
        return;
      }
      if (action == "name" || action == "kind") {
        const std::string value = joinTokens(2);
        if (value.empty()) throw std::runtime_error("route " + action + " needs a value");
        if (action == "name") {
          document_.lane().name = value;
        } else {
          document_.lane().kind = value;
        }
        laneChanged = true;
      } else if (action == "delete") {
        if (tokens.size() < 3) throw std::runtime_error("usage: :route delete <index>");
        const int index = std::stoi(tokens[2]) - 1;
        if (index < 0 || index >= static_cast<int>(document_.routes.size())) {
          throw std::runtime_error("route index out of range");
        }
        if (document_.routes.size() <= 1) {
          throw std::runtime_error("cannot delete the last route");
        }
        document_.routes.erase(document_.routes.begin() + index);
        if (document_.activeRoute >= static_cast<int>(document_.routes.size())) {
          document_.activeRoute = static_cast<int>(document_.routes.size()) - 1;
        } else if (document_.activeRoute > index) {
          --document_.activeRoute;
        }
        recomputeDerived(document_);
        resetHistory();
        clearSelection();
        message_ = "route " + std::to_string(index + 1) + " deleted";
        error_.clear();
        return;
      } else {
        const int index = std::stoi(action) - 1;
        if (index < 0 || index >= static_cast<int>(document_.routes.size())) {
          throw std::runtime_error("route index out of range");
        }
        document_.activeRoute = index;
        resetHistory();
        clearSelection();
        message_ = "active route " + std::to_string(index + 1) + ": " +
                   document_.lane().name;
        error_.clear();
        return;
      }
    } else if (name == "merge") {
      if (tokens.size() < 2) throw std::runtime_error("usage: :merge <route index>");
      mergeRoute(std::stoi(tokens[1]) - 1);
      return;
    } else if (name == "stitch") {
      stitchAllRoutes();
      return;
    } else if (name == "import") {
      const std::string importTarget = joinTokens(1);
      if (importTarget.empty()) throw std::runtime_error("usage: :import <path>");
      importPath(importTarget);
      return;
    } else if (name == "lane") {
      if (tokens.size() < 2) throw std::runtime_error("usage: :lane <lanelet id>");
      if (document_.filePath.empty()) throw std::runtime_error("no OSM file is open");
      openPath(document_.filePath.string(), std::stoll(tokens[1]));
      return;
    } else if (name == "track") {
      message_ = trackText();
      return;
    } else if (name == "hil") {
      // :hil start <port>          — start UDP listener for HiL compare mode
      // :hil stop                  — stop the listener
      // :hil status                — show packet count + deviation metrics
      // :hil threshold <m>         — set lateral PASS/FAIL threshold (meters)
      // :hil publish-map <ip> [p]  — broadcast MAP_META (scene_id+checksum) so
      //                              Orin/gateway verify they loaded the same map
      if (tokens.size() < 2) {
        throw std::runtime_error(
            "usage: :hil start <port> | :hil stop | :hil status | :hil threshold <m> | "
            ":hil publish-map <ip> [port]");
      }
      const std::string sub = lowercase(tokens[1]);
      if (sub == "publish-map") {
        if (tokens.size() < 3) {
          throw std::runtime_error("usage: :hil publish-map <target_ip> [port]");
        }
        if (document_.checksum.empty()) {
          throw std::runtime_error(
              "current map has no checksum; open a .hdmap file (format hil_map_v1) first");
        }
        const std::string target_ip = tokens[2];
        uint16_t port = (tokens.size() >= 4)
                            ? static_cast<uint16_t>(std::stoi(tokens[3]))
                            : static_cast<uint16_t>(5500);
        MapMetaSender sender;
        if (!sender.sendOnce(target_ip, port, document_.sceneId, document_.checksum)) {
          throw std::runtime_error("MAP_META send failed: " + sender.lastError());
        }
        std::ostringstream oss;
        oss << "MAP_META sent to " << target_ip << ":" << port
            << " | scene_id: " << document_.sceneId
            << " | checksum: " << document_.checksum;
        message_ = oss.str();
      } else if (sub == "start") {
        if (tokens.size() < 3) {
          throw std::runtime_error("usage: :hil start <port>  (starts VEHICLE_STATE listener on <port>, MapRequestServer on <port+1>)");
        }
        uint16_t port = static_cast<uint16_t>(std::stoi(tokens[2]));
        hilClient_ = std::make_unique<HilClient>();
        compareMode_ = std::make_unique<CompareMode>();
        // Set reference from current lane
        compareMode_->setReferenceFromLane(document_.lane());
        if (!hilClient_->start(port, [this](const HilVehicleState& state) {
              compareMode_->pushState(state);
            })) {
          throw std::runtime_error("HilClient start failed: " + hilClient_->lastError());
        }
        showCompare_ = true;

        // Also start MapRequestServer on port+1 to respond to Orin's MAP_REQUEST
        // with GLOBAL_TRAJ + MAP_META.
        uint16_t map_port = static_cast<uint16_t>(port + 1);
        mapRequestServer_ = std::make_unique<MapRequestServer>();
        if (!mapRequestServer_->start(map_port,
            [this](const std::string& requester_ip, uint16_t requester_port,
                   uint32_t request_id) -> bool {
              return sendGlobalTrajAndMapMeta(requester_ip, requester_port);
            })) {
          // Non-fatal: HilClient is already running. Warn but don't abort.
          mapRequestServer_.reset();
          message_ = "HiL UDP listener on port " + std::to_string(port) +
                     "; WARNING: MapRequestServer on port " + std::to_string(map_port) +
                     " failed: (Orin MAP_REQUEST will not be answered)";
          return;
        }

        {
          std::ostringstream oss;
          oss << "HiL started: VEHICLE_STATE on port " << port
              << ", MapRequestServer on port " << map_port;
          message_ = oss.str();
        }
      } else if (sub == "stop") {
        if (hilClient_) {
          hilClient_->stop();
          hilClient_.reset();
          if (mapRequestServer_) {
            mapRequestServer_->stop();
            mapRequestServer_.reset();
          }
          message_ = "HiL UDP listener + MapRequestServer stopped";
        } else {
          message_ = "HiL listener not running";
        }
      } else if (sub == "threshold") {
        if (tokens.size() < 3) {
          throw std::runtime_error("usage: :hil threshold <meters>");
        }
        double th = 0.0;
        try {
          th = std::stod(tokens[2]);
        } catch (const std::exception&) {
          throw std::runtime_error("invalid threshold: " + tokens[2]);
        }
        if (th <= 0.0 || th > 100.0) {
          throw std::runtime_error("threshold must be in (0, 100] meters");
        }
        if (!compareMode_) {
          throw std::runtime_error("HiL not started; run :hil start <port> first");
        }
        compareMode_->setThreshold(th);
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(3);
        oss << "HiL lateral threshold set to " << th << " m";
        if (compareMode_->hasStates()) {
          const auto metrics = compareMode_->computeMetrics();
          oss << " (current RMS " << metrics.lateral_rms << " m -> "
              << (metrics.pass ? "PASS" : "FAIL") << ")";
        }
        message_ = oss.str();
      } else if (sub == "status") {
        if (hilClient_ && hilClient_->isRunning()) {
          std::ostringstream oss;
          oss << "HiL: " << hilClient_->receivedCount() << " packets, last seq "
              << hilClient_->lastSeq();
          if (compareMode_ && compareMode_->hasStates()) {
            const auto states = compareMode_->getRecentStates(2000);
            double minX = states.front().x;
            double maxX = states.front().x;
            double minY = states.front().y;
            double maxY = states.front().y;
            for (const auto& state : states) {
              minX = std::min(minX, state.x);
              maxX = std::max(maxX, state.x);
              minY = std::min(minY, state.y);
              maxY = std::max(maxY, state.y);
            }
            oss << " | states " << states.size();
            oss << " ENU x[" << minX << "," << maxX << "] y[" << minY << "," << maxY << "]";
            auto metrics = compareMode_->computeMetrics();
            oss << std::fixed << std::setprecision(3);
            oss << " | lat RMS " << metrics.lateral_rms
                << " max " << metrics.lateral_max
                << " | hdg RMS " << metrics.heading_rms_rad << " rad"
                << " | thr " << metrics.threshold_m << " m";
            oss << (metrics.pass ? " PASS" : " FAIL");
          }
          message_ = oss.str();
        } else {
          message_ = "HiL listener not running; use :hil start <port>";
        }
        // Append MapRequestServer stats if running.
        if (mapRequestServer_ && mapRequestServer_->isRunning()) {
          std::ostringstream oss2;
          oss2 << " | MapReqServer: " << mapRequestServer_->requestCount() << " requests";
          if (message_.empty()) {
            message_ = oss2.str();
          } else {
            message_ += oss2.str();
          }
        }
      } else {
        throw std::runtime_error("unknown :hil subcommand: " + sub);
      }
      return;
    } else if (name == "map") {
      // :map fingerprint — show .hdmap metadata (scene_id, checksum, format)
      if (tokens.size() < 2 || tokens[1] != "fingerprint") {
        throw std::runtime_error("usage: :map fingerprint");
      }
      std::ostringstream oss;
      oss << "map: " << (document_.filePath.empty() ? "(unsaved)" : document_.filePath.string());
      oss << " | format: "
          << (document_.checksum.empty() ? "legacy yaml" : "hil_map_v1");
      if (!document_.sceneId.empty()) {
        oss << " | scene_id: " << document_.sceneId;
      }
      if (!document_.checksum.empty()) {
        oss << " | checksum: " << document_.checksum;
      }
      oss << " | routes: " << document_.routes.size();
      std::size_t totalPoints = 0;
      for (const auto& route : document_.routes) totalPoints += route.centerline.size();
      oss << " | points: " << totalPoints;
      message_ = oss.str();
      return;
    } else if (name == "help") {
      showHelp_ = true;
      return;
    } else {
      throw std::runtime_error("unknown command: " + name);
    }
  } catch (const std::exception& exception) {
    document_.lane() = before;
    document_.guidanceOptions = optionsBefore;
    error_ = exception.what();
    return;
  }

  // Track data changed: this also refreshes the guidance with any new options.
  if (laneChanged) {
    recomputeDerived(document_);
    markLaneEdited();
    history_.push(document_.lane());
    if (name != "attr" && name != "point") clearSelection();
    message_ = "command applied: " + command;
    error_.clear();
    return;
  }

  // Only the guidance tuning changed: refresh derived values but leave the
  // track status, undo history and selection untouched.
  if (recomputeOnly) {
    recomputeDerived(document_);
    std::ostringstream applied;
    applied.setf(std::ios::fixed);
    applied.precision(2);
    applied << "guidance params: lookahead " << document_.guidanceOptions.lookaheadM
            << " m | curve span " << document_.guidanceOptions.curvatureHalfSpanM
            << " m | lat acc " << document_.guidanceOptions.maxLateralAccelerationMps2
            << " m/s2";
    message_ = applied.str();
    error_.clear();
  }
}

void Application::handleMouseButton(int button, int action, int mods) {
  if (inputMode_ != InputMode::None) return;
  const render::Vec2 screen = mouseToScreen(cursorX_, cursorY_);
  (void)mods;

  if (button == GLFW_MOUSE_BUTTON_RIGHT) {
    panning_ = action == GLFW_PRESS;
    return;
  }
  if (button != GLFW_MOUSE_BUTTON_LEFT) return;

  if (alignStage_ != AlignStage::None) {
    if (action == GLFW_PRESS) handleAlignmentClick(screen);
    return;
  }

  if (action == GLFW_PRESS) {
    const double now = glfwGetTime();
    std::size_t segment = 0;
    const bool nearSegment = segmentAt(screen, segment);
    const bool doubleClick = now - lastClickTime_ < kDoubleClickSeconds &&
                             std::hypot(screen.x - lastClickX_, screen.y - lastClickY_) < 8.0;
    lastClickTime_ = now;
    lastClickX_ = screen.x;
    lastClickY_ = screen.y;

    if (doubleClick && nearSegment) {
      insertPointAt(segment, screen);
      return;
    }

    const int node = nodeAt(screen);
    if (node >= 0) {
      selectSingle(node);
      draggedNode_ = node;
      draggingNode_ = true;
      movedDuringDrag_ = false;
    } else {
      boxSelecting_ = true;
      boxStart_ = screen;
    }
    return;
  }

  if (action == GLFW_RELEASE) {
    if (draggingNode_) {
      draggingNode_ = false;
      if (movedDuringDrag_) {
        markLaneEdited();
        history_.push(document_.lane());
        movedDuringDrag_ = false;
      }
      draggedNode_ = -1;
    } else if (boxSelecting_) {
      boxSelecting_ = false;
      selection_.clear();
      const double minimumX = std::min(boxStart_.x, screen.x);
      const double maximumX = std::max(boxStart_.x, screen.x);
      const double minimumY = std::min(boxStart_.y, screen.y);
      const double maximumY = std::max(boxStart_.y, screen.y);
      if (maximumX - minimumX > 3.0 && maximumY - minimumY > 3.0) {
        const auto& points = document_.lane().centerline;
        for (std::size_t i = 0; i < points.size(); ++i) {
          const render::Vec2 nodeScreen =
              camera_.worldToScreen(toMercator(points[i]));
          if (nodeScreen.x >= minimumX && nodeScreen.x <= maximumX &&
              nodeScreen.y >= minimumY && nodeScreen.y <= maximumY) {
            selection_.insert(static_cast<int>(i));
          }
        }
        message_ = std::to_string(selection_.size()) + " points selected";
      } else {
        clearSelection();
      }
    }
  }
}

void Application::handleCursor(double x, double y) {
  const render::Vec2 previous = mouseToScreen(cursorX_, cursorY_);
  cursorX_ = x;
  cursorY_ = y;
  const render::Vec2 screen = mouseToScreen(x, y);

  if (draggingNode_ && draggedNode_ >= 0 &&
      static_cast<std::size_t>(draggedNode_) < document_.lane().centerline.size()) {
    const render::Vec2 world = camera_.screenToWorld(screen);
    const GeodeticPoint geodetic = webMercatorToGeodetic({world.x, world.y});
    GeoPoint& point = document_.lane().centerline[static_cast<std::size_t>(draggedNode_)];
    point.latitudeDeg = geodetic.latitudeDeg;
    point.longitudeDeg = geodetic.longitudeDeg;
    recomputeDerived(document_);
    movedDuringDrag_ = true;
  } else if (panning_) {
    camera_.panByScreenDelta({screen.x - previous.x, screen.y - previous.y});
  }
}

void Application::handleScroll(double xOffset, double yOffset) {
  double steps = yOffset;
  if (steps == 0.0) steps = xOffset;
  if (steps == 0.0) return;

  // Read the cursor position at event time; relying on the cached value can be
  // wrong if the pointer moved while the window was not delivering motion events.
  double x = cursorX_;
  double y = cursorY_;
  if (window_ != nullptr) {
    glfwGetCursorPos(window_, &x, &y);
    cursorX_ = x;
    cursorY_ = y;
  }
  camera_.zoomAt(mouseToScreen(x, y), steps);
}

void Application::zoomAtCenter(double wheelSteps) {
  camera_.zoomAt({camera_.viewportWidth * 0.5, camera_.viewportHeight * 0.5}, wheelSteps);
}

int Application::nodeAt(render::Vec2 screen) const {
  int best = -1;
  double bestDistance = kNodePickRadiusPixels;
  const auto& points = document_.lane().centerline;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const render::Vec2 nodeScreen = camera_.worldToScreen(toMercator(points[i]));
    const double distance = std::hypot(nodeScreen.x - screen.x, nodeScreen.y - screen.y);
    if (distance <= bestDistance) {
      bestDistance = distance;
      best = static_cast<int>(i);
    }
  }
  return best;
}

bool Application::segmentAt(render::Vec2 screen, std::size_t& index) const {
  const auto& points = document_.lane().centerline;
  bool found = false;
  double bestDistance = kSegmentPickRadiusPixels;
  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    const render::Vec2 a = camera_.worldToScreen(toMercator(points[i]));
    const render::Vec2 b = camera_.worldToScreen(toMercator(points[i + 1]));
    const double distance = distanceToSegment(screen, a, b);
    if (distance <= bestDistance) {
      bestDistance = distance;
      index = i;
      found = true;
    }
  }
  return found;
}

void Application::selectSingle(int index) {
  selection_.clear();
  selection_.insert(index);
  message_ = "point " + std::to_string(index) + " selected";
}

void Application::clearSelection() { selection_.clear(); }

void Application::deleteSelection() {
  if (selection_.empty() ||
      document_.lane().centerline.size() <= selection_.size()) {
    if (!selection_.empty()) error_ = "cannot delete every point";
    return;
  }
  for (auto iterator = selection_.rbegin(); iterator != selection_.rend(); ++iterator) {
    document_.lane().centerline.erase(document_.lane().centerline.begin() + *iterator);
  }
  recomputeDerived(document_);
  markLaneEdited();
  history_.push(document_.lane());
  selection_.clear();
  message_ = "points deleted";
  error_.clear();
}

void Application::insertPointAt(std::size_t segment, render::Vec2 screen) {
  if (segment + 1 >= document_.lane().centerline.size()) return;
  const render::Vec2 world = camera_.screenToWorld(screen);
  const GeodeticPoint geodetic = webMercatorToGeodetic({world.x, world.y});
  GeoPoint point;
  point.latitudeDeg = geodetic.latitudeDeg;
  point.longitudeDeg = geodetic.longitudeDeg;
  const auto& points = document_.lane().centerline;
  if (points[segment].elevation && points[segment + 1].elevation) {
    point.elevation = (*points[segment].elevation + *points[segment + 1].elevation) / 2.0;
  }
  document_.lane().centerline.insert(document_.lane().centerline.begin() +
                                         static_cast<std::ptrdiff_t>(segment + 1),
                                     point);
  recomputeDerived(document_);
  markLaneEdited();
  history_.push(document_.lane());
  selectSingle(static_cast<int>(segment + 1));
  message_ = "point inserted";
  error_.clear();
}

void Application::startAlignment() {
  if (document_.lane().centerline.empty()) {
    error_ = "align: active track has no points";
    return;
  }
  alignAnchors_.clear();
  alignPreview_.clear();
  alignTransform_ = Similarity{};
  alignTrackNode_ = -1;
  alignPendingTrack_ = GeoPoint{};
  alignStage_ = AlignStage::PickTrackFirst;
  clearSelection();
  message_ = "align: click track point 1";
  error_.clear();
}

void Application::cancelAlignment(bool silent) {
  alignStage_ = AlignStage::None;
  alignAnchors_.clear();
  alignPreview_.clear();
  alignTransform_ = Similarity{};
  alignTrackNode_ = -1;
  alignPendingTrack_ = GeoPoint{};
  if (!silent) message_ = "align cancelled";
}

void Application::handleAlignmentClick(render::Vec2 screen) {
  constexpr double kRadToDeg = 57.29577951308232;
  const Lane& lane = document_.lane();

  if (alignStage_ == AlignStage::PickTrackFirst ||
      alignStage_ == AlignStage::PickTrackSecond ||
      alignStage_ == AlignStage::PickTrackThird) {
    const int node = nodeAt(screen);
    if (node < 0 || static_cast<std::size_t>(node) >= lane.centerline.size()) {
      error_ = "align: click a node of the active track";
      return;
    }
    alignTrackNode_ = node;
    alignPendingTrack_ = lane.centerline[static_cast<std::size_t>(node)];
    // Local-frame tracks have no geodetic coordinates yet; derive them so the
    // anchor still describes a real track position.
    if (alignPendingTrack_.latitudeDeg == 0.0 &&
        alignPendingTrack_.longitudeDeg == 0.0 && document_.origin.valid) {
      const EnuConverter converter(document_.origin);
      const GeodeticPoint geo =
          converter.toGeodetic({alignPendingTrack_.x, alignPendingTrack_.y, 0.0});
      alignPendingTrack_.latitudeDeg = geo.latitudeDeg;
      alignPendingTrack_.longitudeDeg = geo.longitudeDeg;
    }
    switch (alignStage_) {
      case AlignStage::PickTrackFirst: alignStage_ = AlignStage::PickMapFirst; break;
      case AlignStage::PickTrackSecond: alignStage_ = AlignStage::PickMapSecond; break;
      case AlignStage::PickTrackThird: alignStage_ = AlignStage::PickMapThird; break;
      default: break;
    }
    message_ = "align: click the matching map position";
    error_.clear();
    return;
  }

  if (alignStage_ != AlignStage::PickMapFirst &&
      alignStage_ != AlignStage::PickMapSecond && alignStage_ != AlignStage::PickMapThird) {
    return;
  }

  const render::Vec2 world = camera_.screenToWorld(screen);
  const GeodeticPoint geodetic = webMercatorToGeodetic({world.x, world.y});
  AlignAnchor anchor;
  anchor.track = alignPendingTrack_;
  anchor.map.latitudeDeg = geodetic.latitudeDeg;
  anchor.map.longitudeDeg = geodetic.longitudeDeg;
  alignAnchors_.push_back(anchor);
  alignTrackNode_ = -1;

  if (alignAnchors_.size() < 2) {
    alignStage_ = AlignStage::PickTrackSecond;
    message_ = "align: click track point 2";
    error_.clear();
    return;
  }

  const Similarity solved = solveSimilarity(alignAnchors_);
  if (!solved.valid) {
    error_ = "align failed: " + solved.error;
    alignAnchors_.pop_back();
    alignStage_ =
        alignAnchors_.size() >= 2 ? AlignStage::Preview : AlignStage::PickTrackSecond;
    return;
  }

  alignTransform_ = solved;
  updateAlignmentPreview();
  alignStage_ = AlignStage::Preview;

  std::ostringstream text;
  text.setf(std::ios::fixed);
  text.precision(4);
  text << "align preview: scale " << solved.scale << " rotation "
       << solved.rotationRad * kRadToDeg;
  text.precision(3);
  text << " deg residual " << solved.residualM
       << " m | Enter apply | T 3rd point | Esc cancel";
  message_ = text.str();
  error_.clear();
}

void Application::updateAlignmentPreview() {
  alignPreview_.clear();
  if (!alignTransform_.valid) return;
  alignPreview_ = applySimilarity(alignTransform_, document_.lane().centerline);
}

void Application::applyAlignment() {
  constexpr double kRadToDeg = 57.29577951308232;
  if (alignStage_ != AlignStage::Preview || !alignTransform_.valid) {
    error_ = "align: no valid transform to apply";
    return;
  }

  Lane& lane = document_.lane();
  for (GeoPoint& point : lane.centerline) applySimilarity(alignTransform_, point);
  lane.alignment.applied = true;
  lane.alignment.scale = alignTransform_.scale;
  lane.alignment.rotationDeg = alignTransform_.rotationRad * kRadToDeg;
  lane.alignment.residualM = alignTransform_.residualM;
  lane.alignment.appliedAt = nowIso8601();
  lane.alignment.anchors = alignAnchors_;

  recomputeDerived(document_);
  markLaneEdited();
  history_.push(lane);
  clearSelection();

  std::ostringstream text;
  text.setf(std::ios::fixed);
  text.precision(4);
  text << "aligned track: scale " << lane.alignment.scale << " rotation "
       << lane.alignment.rotationDeg;
  text.precision(3);
  text << " deg residual " << lane.alignment.residualM << " m (Ctrl+Z undoes)";
  cancelAlignment(true);
  message_ = text.str();
  error_.clear();
}

void Application::fitView() {
  std::vector<render::Vec2> points;
  for (const Lane& route : document_.routes) {
    for (const GeoPoint& point : route.centerline) points.push_back(toMercator(point));
  }
  camera_.fit(points, 60.0);
}

void Application::applyProjectView() {
  if (!document_.basemap.valid || document_.basemap.zoom <= 0.0) {
    fitView();
    return;
  }
  camera_.center = render::wgs84ToWebMercator(document_.basemap.centerLatitudeDeg,
                                              document_.basemap.centerLongitudeDeg);
  camera_.setPixelsPerMeter(zoomToPixelsPerMeter(document_.basemap.zoom));
}

void Application::prepareProjectForSave(const std::string& path) {
  const std::string stem = std::filesystem::path(path).stem().string();
  if (document_.project.id.empty()) document_.project.id = stem;
  if (document_.project.name.empty()) {
    document_.project.name = document_.name;
    if (document_.project.name.empty() && !document_.routes.empty()) {
      document_.project.name = document_.routes.front().name;
    }
    if (document_.project.name.empty()) document_.project.name = stem;
  }
  if (document_.project.createdAt.empty()) {
    document_.project.createdAt = nowIso8601();
  }

  const bool hasGeometry = !document_.routes.empty();
  if (!hasGeometry && !document_.basemap.valid) return;

  const GeodeticPoint center =
      webMercatorToGeodetic(WebMercatorPoint{camera_.center.x, camera_.center.y});
  document_.basemap.centerLatitudeDeg = center.latitudeDeg;
  document_.basemap.centerLongitudeDeg = center.longitudeDeg;
  document_.basemap.zoom =
      std::clamp(pixelsPerMeterToZoom(camera_.pixelsPerMeter), 0.0, 22.0);
  document_.basemap.valid = true;
  if (document_.basemap.source.empty()) {
    const char* overrideUrl = std::getenv("GME_TILE_URL");
    document_.basemap.source = overrideUrl != nullptr && overrideUrl[0] != '\0'
                                   ? overrideUrl
                                   : "https://tile.openstreetmap.org/{z}/{x}/{y}.png";
  }

  if (hasGeometry) {
    double minimumLatitude = 90.0;
    double minimumLongitude = 180.0;
    double maximumLatitude = -90.0;
    double maximumLongitude = -180.0;
    bool any = false;
    for (const Lane& route : document_.routes) {
      for (const GeoPoint& point : route.centerline) {
        if (point.latitudeDeg == 0.0 && point.longitudeDeg == 0.0) continue;
        minimumLatitude = std::min(minimumLatitude, point.latitudeDeg);
        minimumLongitude = std::min(minimumLongitude, point.longitudeDeg);
        maximumLatitude = std::max(maximumLatitude, point.latitudeDeg);
        maximumLongitude = std::max(maximumLongitude, point.longitudeDeg);
        any = true;
      }
    }
    if (any) {
      document_.basemap.bbox = std::array<double, 4>{
          minimumLongitude, minimumLatitude, maximumLongitude, maximumLatitude};
    }
  }
}

// Any track edit invalidates a previously raw/final track.
void Application::markLaneEdited() {
  Lane& lane = document_.lane();
  if (lane.status != "edited") lane.status = "edited";
}

void Application::switchRoute(int delta) {
  if (document_.routes.size() <= 1) {
    message_ = "only one route loaded";
    return;
  }
  const int count = static_cast<int>(document_.routes.size());
  int index = (document_.activeRoute + delta) % count;
  if (index < 0) index += count;
  document_.activeRoute = index;
  selection_.clear();
  resetHistory();
  message_ = "active route " + std::to_string(index + 1) + ": " + document_.lane().name;
  error_.clear();
}

void Application::toggleAttributeOnSelection(const std::string& key) {
  if (selection_.empty()) {
    error_ = "select points first";
    return;
  }
  Lane& lane = document_.lane();
  bool allHave = true;
  for (const int index : selection_) {
    if (index < 0 || static_cast<std::size_t>(index) >= lane.centerline.size()) continue;
    if (!hasPointAttribute(lane.centerline[static_cast<std::size_t>(index)], key)) {
      allHave = false;
      break;
    }
  }
  std::size_t changed = 0;
  for (const int index : selection_) {
    if (index < 0 || static_cast<std::size_t>(index) >= lane.centerline.size()) continue;
    setPointAttribute(lane.centerline[static_cast<std::size_t>(index)], key, !allHave);
    ++changed;
  }
  markLaneEdited();
  history_.push(lane);
  message_ = std::string(allHave ? "removed " : "added ") + key + " on " +
             std::to_string(changed) + " point(s)";
  error_.clear();
}

void Application::mergeRoute(int index) {
  if (index < 0 || index >= static_cast<int>(document_.routes.size())) {
    error_ = "route index out of range";
    return;
  }
  if (index == document_.activeRoute) {
    error_ = "cannot merge a route with itself";
    return;
  }
  const std::string mergedName = document_.routes[index].name;
  document_.lane().centerline = stitchPolylines(
      document_.lane().centerline, document_.routes[index].centerline);
  document_.routes.erase(document_.routes.begin() + index);
  if (document_.activeRoute > index) --document_.activeRoute;
  recomputeDerived(document_);
  markLaneEdited();
  resetHistory();
  clearSelection();
  message_ = "merged route " + std::to_string(index + 1) + " (" + mergedName + ")";
  error_.clear();
}

void Application::stitchAllRoutes() {
  if (document_.routes.size() < 2) {
    message_ = "nothing to stitch";
    return;
  }
  const std::size_t originalCount = document_.routes.size();
  while (document_.routes.size() > 1) {
    int other = document_.activeRoute + 1;
    if (other >= static_cast<int>(document_.routes.size())) {
      other = document_.activeRoute - 1;
    }
    document_.lane().centerline = stitchPolylines(
        document_.lane().centerline, document_.routes[other].centerline);
    document_.routes.erase(document_.routes.begin() + other);
    if (document_.activeRoute > other) --document_.activeRoute;
  }
  document_.activeRoute = 0;
  recomputeDerived(document_);
  markLaneEdited();
  resetHistory();
  clearSelection();
  message_ = "stitched " + std::to_string(originalCount) + " routes into 1";
  error_.clear();
}

void Application::resetHistory() { history_.reset(document_.lane()); }

bool Application::sendGlobalTrajAndMapMeta(const std::string& target_ip,
                                            uint16_t target_port) {
  const Lane& lane = document_.lane();
  const auto& cl = lane.centerline;
  if (cl.size() < 2) {
    return false;  // not enough points to build a trajectory
  }

  // Compute ENU coordinates relative to document origin.
  // Also compute heading (azimuth) and speed from guidance.
  const LocalOrigin& origin = document_.origin;
  if (!origin.valid) {
    return false;  // no valid origin for ENU conversion
  }

  // Build GLOBAL_TRAJ payload.
  hil_transport::HilGlobalTraj gh{};
  gh.count = static_cast<uint32_t>(cl.size());
  gh.interval_m = 0.0;  // not meaningful for map editor output; Orin computes spacing

  size_t payload_size = sizeof(gh) + cl.size() * sizeof(hil_transport::HilTrajPoint);
  std::vector<uint8_t> payload(payload_size);
  std::memcpy(payload.data(), &gh, sizeof(gh));

  uint8_t* ptr = payload.data() + sizeof(gh);
  double prev_e = 0, prev_n = 0;
  for (size_t i = 0; i < cl.size(); ++i) {
    hil_transport::HilTrajPoint pt{};
    // Convert geodetic -> ENU
    GeodeticPoint geo;
    geo.latitudeDeg = cl[i].latitudeDeg;
    geo.longitudeDeg = cl[i].longitudeDeg;
    EnuPoint enu = geodeticToEnu(geo, origin);
    pt.x = enu.east;
    pt.y = enu.north;
    // theta from guidance heading (degrees clockwise from north -> radians CCW from east)
    if (i < lane.guidance.size()) {
      double heading_deg = lane.guidance[i].headingDeg;
      // Convert compass heading (CW from north) to math angle (CCW from east)
      pt.theta = (90.0 - heading_deg) * M_PI / 180.0;
      // Speed from guidance
      pt.v = lane.guidance[i].speedLimitKph / 3.6;  // kph -> m/s
    } else {
      pt.theta = 0.0;
      pt.v = 0.0;
    }
    pt.delta = 0.0;
    pt.t = 0.0;
    pt.gear_reverse = (lane.direction == LaneDirection::Backward) ? 1 : 0;
    std::memcpy(ptr, &pt, sizeof(pt));
    ptr += sizeof(pt);
    prev_e = enu.east;
    prev_n = enu.north;
  }

  // Send GLOBAL_TRAJ via UDP.
  hil_transport::TransportConfig config;
  config.local_ip = "0.0.0.0";
  config.local_port = 0;  // ephemeral
  config.peer_ip = target_ip;
  config.peer_port = target_port;
  config.source_id = 3;  // map editor
  hil_transport::UdpTransport transport(config);
  if (!transport.is_open()) {
    return false;
  }

  auto now = std::chrono::system_clock::now().time_since_epoch();
  auto ts_us = std::chrono::duration_cast<std::chrono::microseconds>(now).count();

  // Send GLOBAL_TRAJ (msg_type=1)
  auto traj_hdr = hil_transport::make_header(hil_transport::MsgType::GLOBAL_TRAJ, 3, 0, ts_us);
  traj_hdr.payload_len = static_cast<uint16_t>(payload.size());
  if (!transport.send(traj_hdr, payload.data(), payload.size())) {
    transport.close();
    return false;
  }

  // Send MAP_META (msg_type=9)
  if (!document_.checksum.empty()) {
    hil_transport::HilMapMeta meta{};
    meta.scene_id_len = static_cast<uint32_t>(document_.sceneId.size());
    meta.checksum_len = static_cast<uint32_t>(document_.checksum.size());
    meta.timestamp_us = ts_us;

    std::vector<uint8_t> meta_payload(sizeof(meta) + document_.sceneId.size() +
                                       document_.checksum.size());
    std::memcpy(meta_payload.data(), &meta, sizeof(meta));
    std::memcpy(meta_payload.data() + sizeof(meta), document_.sceneId.data(),
                document_.sceneId.size());
    std::memcpy(meta_payload.data() + sizeof(meta) + document_.sceneId.size(),
                document_.checksum.data(), document_.checksum.size());

    auto meta_hdr = hil_transport::make_header(hil_transport::MsgType::MAP_META, 3, 1, ts_us);
    meta_hdr.payload_len = static_cast<uint16_t>(meta_payload.size());
    transport.send(meta_hdr, meta_payload.data(), meta_payload.size());
  }

  transport.close();
  return true;
}

void Application::updateStatus() {
  const render::Vec2 world = camera_.screenToWorld(mouseToScreen(cursorX_, cursorY_));
  const GeodeticPoint cursor = webMercatorToGeodetic({world.x, world.y});
  const Lane& lane = document_.lane();

  std::ostringstream status;
  status.setf(std::ios::fixed);
  status.precision(7);
  status << "cursor " << cursor.latitudeDeg << ", " << cursor.longitudeDeg << '\n';
  status.precision(2);
  status << "routes " << document_.routes.size() << " | active #"
         << document_.activeRoute + 1 << " " << lane.name << " [" << lane.kind << "/"
         << lane.status << "] | " << lane.centerline.size() << " pts | length "
         << polylineLength(lane.centerline) << " m | width " << lane.width
         << " m | speed " << lane.speedLimitKph << " kph | "
         << directionName(lane.direction) << " | zoom " << camera_.pixelsPerMeter
         << " px/m";
  if (!document_.project.id.empty()) {
    status << "\nproject " << document_.project.id << " | pois " << document_.pois.size();
  }
  if (!selection_.empty()) {
    const int index = *selection_.begin();
    if (index >= 0 && static_cast<std::size_t>(index) < lane.centerline.size()) {
      const GeoPoint& point = lane.centerline[static_cast<std::size_t>(index)];
      status << "\nselected #" << index << " x " << point.x << " y " << point.y << " az "
             << point.azimuthDeg << " attrs:";
      if (point.attributes.empty()) {
        status << " none";
      } else {
        for (const std::string& attribute : point.attributes) status << ' ' << attribute;
      }
      if (static_cast<std::size_t>(index) < lane.guidance.size()) {
        const PointGuidance& guidance = lane.guidance[static_cast<std::size_t>(index)];
        status.precision(3);
        status << "\nheading " << guidance.headingDeg << " deg"
               << (guidance.reverse ? " (reverse)" : "")
               << " | role " << pointRoleText(guidance.role)
               << " | lookahead " << guidance.lookaheadDistanceM << " m";
        status.precision(6);
        status << "\ncurvature ";
        if (guidance.curvatureValid) {
          status << guidance.curvature1pm << " 1/m span " << guidance.curvatureSpanM << " m";
        } else {
          status << "n/a (too close to a track end)";
        }
        status.precision(2);
        status << " | v_curv ";
        if (guidance.hasCurvatureSpeed) {
          status << guidance.curvatureSpeedKph;
        } else {
          status << "n/a";
        }
        status << " kph | limit " << guidance.speedLimitKph << " / max "
               << guidance.maxSpeedKph << " kph";
        if (guidance.hasMaxOverride) status << " (point)";
        if (guidance.hasSourceLimit) {
          status << " | origin " << guidance.sourceLimitKph << " kph";
        }
        status.precision(2);
      }
    }
  }
  if (alignStage_ != AlignStage::None) {
    status << "\nalign: ";
    switch (alignStage_) {
      case AlignStage::PickTrackFirst: status << "click track point 1"; break;
      case AlignStage::PickMapFirst: status << "click map position 1"; break;
      case AlignStage::PickTrackSecond: status << "click track point 2"; break;
      case AlignStage::PickMapSecond: status << "click map position 2"; break;
      case AlignStage::Preview: status << "preview (Enter apply / T 3rd / Esc)"; break;
      case AlignStage::PickTrackThird: status << "click track point 3"; break;
      case AlignStage::PickMapThird: status << "click map position 3"; break;
      case AlignStage::None: break;
    }
    status << " | anchors " << alignAnchors_.size();
    if (alignTransform_.valid) {
      status.setf(std::ios::fixed);
      status.precision(3);
      status << " | scale " << alignTransform_.scale << " rot "
             << alignTransform_.rotationRad * 57.29577951308232 << " deg residual "
             << alignTransform_.residualM << " m";
      status.precision(2);
    }
  }
  if (!message_.empty()) status << "\n" << message_;
  if (!error_.empty()) status << "\nerror: " << error_;

  const ValidationResult validation = validateDocument(document_);
  if (!validation.valid) status << "\nvalidation: " << validation.errors.front();
  statusText_ = status.str();
}

std::string Application::helpText() const {
  return "F1 help | Ctrl+O open | Ctrl+Shift+O import route | Ctrl+S save map | "
         "Ctrl+Shift+S save as | Ctrl+E export lanelet2 | Ctrl+Shift+E export csv\n"
         "left click select node | drag node to move | drag empty space to box-select | "
         "double-click line to insert | Delete remove | right drag pan | wheel zoom\n"
         "[ ] switch route | Ctrl+M stitch all routes | R show other routes | "
         "F fit | B basemap | Ctrl+Z undo | Ctrl+Y redo\n"
         "G guidance overlay (heading arrows + 10 m lookahead) | "
         "K speed profile (curvature / limit colours)\n"
         "C HiL compare mode: :hil start <port> | :hil stop | :hil status | :hil threshold <m> | "
         ":hil publish-map <ip> [port]\n"
         "A two-point align: click track node, then matching map position, twice; "
         "Enter apply | T add 3rd point | Esc cancel\n"
         "1 stop | 2 gate | 3 berth-wait | 4 lc-start | 5 lc-end | 6 unload | 7 charge "
         "(toggles attribute on selected points)\n"
         ":attr <name|clear|list> | :route <index|list|name x|kind x|delete i> | "
         ":merge <index> | :stitch | :import <path> | :track\n"
         ":set width=3.5 speed=30 direction=forward | "
         ":set lookahead=10 curve_span=4 lat_acc=1.0 (blank :set shows values) | "
         ":point origin=<kph|clear> max=<kph|clear> (blank :point shows values) | "
         ":dedup distance=0.05 | :resample spacing=1.0 | :smooth iterations=2 | "
         ":lane <id> | :hil start <port> | :hil stop | :hil status | :hil threshold <m> | "
         ":hil publish-map <ip> [port] | "
         ":map fingerprint";
}

std::string Application::shortcutText() const {
  return "1 stop  2 gate  3 berth-wait  4 lc-start  5 lc-end  6 unload  7 charge\n"
         "[ ] route prev/next | Ctrl+Shift+O import | Ctrl+M stitch | R other routes\n"
         "G heading+lookahead | K speed profile | C HiL compare | B basemap | A align\n"
         "mouse wheel zoom | +/- zoom | right-drag pan | F fit | F1 help\n"
         "Ctrl+O open | Ctrl+S save | Ctrl+Shift+S save as | Ctrl+Z/Y undo/redo\n"
         "Del remove | : command line";
}

std::string Application::routeText() const {
  std::ostringstream output;
  output << "routes (" << document_.routes.size() << ") active #"
         << document_.activeRoute + 1;
  const std::size_t limit = std::min<std::size_t>(document_.routes.size(), 9);
  for (std::size_t i = 0; i < limit; ++i) {
    const Lane& route = document_.routes[i];
    output << '\n' << (i + 1) << (static_cast<int>(i) == document_.activeRoute ? " * " : "   ")
           << route.name << " [" << route.kind << '/' << route.status << "] "
           << route.centerline.size() << "pt";
  }
  if (document_.routes.size() > limit) output << "\n...";
  return output.str();
}

std::string Application::trackText() const {
  const Lane& lane = document_.lane();
  std::size_t shared = 0;
  std::size_t trackPrivate = 0;
  for (const Poi& poi : document_.pois) {
    if (poi.scope == "track") {
      ++trackPrivate;
    } else {
      ++shared;
    }
  }
  std::ostringstream output;
  output << "project " << (document_.project.id.empty() ? "-" : document_.project.id);
  if (!document_.project.name.empty()) output << " \"" << document_.project.name << "\"";
  output << " | tracks " << document_.routes.size() << " | pois " << document_.pois.size()
         << " shared " << shared << " track-private " << trackPrivate;
  output << "\n#" << document_.activeRoute + 1 << " " << lane.name << " kind " << lane.kind
         << " status " << lane.status;
  if (!lane.sourcePath.empty() || !lane.sourceFormat.empty()) {
    output << " <- " << lane.sourcePath;
    if (!lane.sourceFormat.empty()) output << " (" << lane.sourceFormat << ")";
  }
  if (!lane.importedAt.empty()) output << " @ " << lane.importedAt;
  if (lane.alignment.applied) {
    output << "\nalignment scale " << lane.alignment.scale << " rot "
           << lane.alignment.rotationDeg << " deg residual " << lane.alignment.residualM
           << " m anchors " << lane.alignment.anchors.size();
  }
  return output.str();
}

}  // namespace gme::app
