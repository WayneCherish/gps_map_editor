#pragma once

#include "camera.hpp"

#include <GL/glew.h>
#include <stb/stb_truetype.h>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace gme::render {

class TextRenderer {
 public:
  TextRenderer();
  ~TextRenderer();

  TextRenderer(const TextRenderer&) = delete;
  TextRenderer& operator=(const TextRenderer&) = delete;

  bool hasVectorFont() const { return fontPacked_; }
  void shutdown();

  // x/y denote the top-left corner. Sizes and viewport are framebuffer pixels.
  Vec2 measureText(const std::string& text, float pixelHeight) const;
  void drawText(const std::string& text, float x, float y, float pixelHeight,
                const std::array<float, 4>& color, int viewportWidth, int viewportHeight);

 private:
  struct Vertex {
    float x;
    float y;
    float u;
    float v;
  };

  void initializeFont();
  void initializeGraphics();
  void drawVertices(const std::vector<Vertex>& vertices, GLuint texture,
                    const std::array<float, 4>& color, int viewportWidth,
                    int viewportHeight);

  static constexpr int kFirstCharacter = 32;
  static constexpr int kCharacterCount = 95;
  static constexpr int kAtlasWidth = 512;
  static constexpr int kAtlasHeight = 256;
  static constexpr float kAtlasFontHeight = 24.0F;

  bool fontPacked_ = false;
  bool graphicsReady_ = false;
  stbtt_packedchar packedCharacters_[kCharacterCount]{};
  std::vector<unsigned char> atlasBitmap_;
  GLuint atlasTexture_ = 0;
  GLuint whiteTexture_ = 0;
  GLuint shaderProgram_ = 0;
  GLuint vertexArray_ = 0;
  GLuint vertexBuffer_ = 0;
  int viewportUniform_ = -1;
  int colorUniform_ = -1;
  int textureUniform_ = -1;
};

}  // namespace gme::render
