#include "app/application.hpp"

#include "core/geo.hpp"
#include "core/geometry.hpp"
#include "io/document_io.hpp"

#include <GL/glew.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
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
    renderState_.selectedNodes.assign(selection_.begin(), selection_.end());
    renderState_.selectedNode = selection_.empty() ? -1 : *selection_.begin();
    renderState_.boxSelecting = boxSelecting_;
    renderState_.boxX0 = static_cast<float>(boxStart_.x);
    renderState_.boxY0 = static_cast<float>(boxStart_.y);
    renderState_.boxX1 = static_cast<float>(mouseToScreen(cursorX_, cursorY_).x);
    renderState_.boxY1 = static_cast<float>(mouseToScreen(cursorX_, cursorY_).y);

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
    fitView();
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
    const int firstNew = static_cast<int>(document_.routes.size());
    for (Lane& lane : imported.routes) {
      lane.id = ++nextId;
      if (lane.name.empty() || lane.name == "route") lane.name = stem;
      document_.routes.push_back(std::move(lane));
    }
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
  const std::string name = lowercase(tokens[0]);
  const Lane before = document_.lane();
  bool laneChanged = false;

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
    } else if (name == "help") {
      showHelp_ = true;
      return;
    } else {
      throw std::runtime_error("unknown command: " + name);
    }
  } catch (const std::exception& exception) {
    document_.lane() = before;
    error_ = exception.what();
    return;
  }

  if (laneChanged) {
    recomputeDerived(document_);
    history_.push(document_.lane());
    if (name != "attr") clearSelection();
    message_ = "command applied: " + command;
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
  history_.push(document_.lane());
  selectSingle(static_cast<int>(segment + 1));
  message_ = "point inserted";
  error_.clear();
}

void Application::fitView() {
  std::vector<render::Vec2> points;
  for (const Lane& route : document_.routes) {
    for (const GeoPoint& point : route.centerline) points.push_back(toMercator(point));
  }
  camera_.fit(points, 60.0);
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
  resetHistory();
  clearSelection();
  message_ = "stitched " + std::to_string(originalCount) + " routes into 1";
  error_.clear();
}

void Application::resetHistory() { history_.reset(document_.lane()); }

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
         << document_.activeRoute + 1 << " " << lane.name << " [" << lane.kind << "] | "
         << lane.centerline.size() << " pts | length "
         << polylineLength(lane.centerline) << " m | width " << lane.width
         << " m | speed " << lane.speedLimitKph << " kph | "
         << directionName(lane.direction) << " | zoom " << camera_.pixelsPerMeter
         << " px/m";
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
         "1 stop | 2 gate | 3 berth-wait | 4 lc-start | 5 lc-end | 6 unload | 7 charge "
         "(toggles attribute on selected points)\n"
         ":attr <name|clear|list> | :route <index|list|name x|kind x|delete i> | "
         ":merge <index> | :stitch | :import <path>\n"
         ":set width=3.5 speed=30 direction=forward | :dedup distance=0.05 | "
         ":resample spacing=1.0 | :smooth iterations=2 | :lane <id>";
}

std::string Application::shortcutText() const {
  return "1 stop  2 gate  3 berth-wait  4 lc-start  5 lc-end  6 unload  7 charge\n"
         "[ ] route prev/next | Ctrl+Shift+O import | Ctrl+M stitch | R other routes\n"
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
           << route.name << " [" << route.kind << "] " << route.centerline.size() << "pt";
  }
  if (document_.routes.size() > limit) output << "\n...";
  return output.str();
}

}  // namespace gme::app
