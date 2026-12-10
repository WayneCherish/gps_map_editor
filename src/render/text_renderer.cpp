#include "render/text_renderer.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace gme::render {
namespace {

constexpr const char* kTextVertexShader = R"(#version 330 core
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texCoord;
uniform vec2 viewport;
out vec2 uv;
void main() {
  uv = texCoord;
  vec2 ndc = vec2((position.x / viewport.x) * 2.0 - 1.0,
                  1.0 - (position.y / viewport.y) * 2.0);
  gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

constexpr const char* kTextFragmentShader = R"(#version 330 core
in vec2 uv;
uniform sampler2D atlas;
uniform vec4 color;
out vec4 fragmentColor;
void main() {
  float alpha = texture(atlas, uv).r;
  fragmentColor = vec4(color.rgb, color.a * alpha);
}
)";

GLuint compile(GLenum type, const char* source) {
  const GLuint shader = glCreateShader(type);
  glShaderSource(shader, 1, &source, nullptr);
  glCompileShader(shader);
  GLint status = GL_FALSE;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
  if (status != GL_TRUE) {
    glDeleteShader(shader);
    return 0;
  }
  return shader;
}

std::vector<unsigned char> readFile(const char* path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  return std::vector<unsigned char>(std::istreambuf_iterator<char>(input),
                                    std::istreambuf_iterator<char>());
}

std::vector<unsigned char> loadFirstAvailableFont() {
  static const char* candidates[] = {
      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
      "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
      "/usr/share/fonts/TTF/DejaVuSans.ttf",
      "/usr/share/fonts/dejavu/DejaVuSans.ttf",
  };
  for (const char* path : candidates) {
    auto bytes = readFile(path);
    if (!bytes.empty()) return bytes;
  }
  return {};
}

}  // namespace

TextRenderer::TextRenderer() { initializeFont(); }

TextRenderer::~TextRenderer() { shutdown(); }

void TextRenderer::shutdown() {
  if (atlasTexture_ != 0) glDeleteTextures(1, &atlasTexture_);
  if (whiteTexture_ != 0) glDeleteTextures(1, &whiteTexture_);
  if (vertexBuffer_ != 0) glDeleteBuffers(1, &vertexBuffer_);
  if (vertexArray_ != 0) glDeleteVertexArrays(1, &vertexArray_);
  if (shaderProgram_ != 0) glDeleteProgram(shaderProgram_);
  atlasTexture_ = 0;
  whiteTexture_ = 0;
  vertexBuffer_ = 0;
  vertexArray_ = 0;
  shaderProgram_ = 0;
  graphicsReady_ = false;
}

void TextRenderer::initializeFont() {
  const std::vector<unsigned char> fontBytes = loadFirstAvailableFont();
  if (fontBytes.empty()) return;

  stbtt_fontinfo font{};
  if (!stbtt_InitFont(&font, fontBytes.data(),
                      stbtt_GetFontOffsetForIndex(fontBytes.data(), 0))) {
    return;
  }

  atlasBitmap_.assign(static_cast<std::size_t>(kAtlasWidth) * kAtlasHeight, 0);
  stbtt_pack_context packContext{};
  if (!stbtt_PackBegin(&packContext, atlasBitmap_.data(), kAtlasWidth, kAtlasHeight, 0, 1,
                       nullptr)) {
    return;
  }
  stbtt_PackSetOversampling(&packContext, 1, 1);
  if (!stbtt_PackFontRange(&packContext, fontBytes.data(), 0, kAtlasFontHeight,
                           kFirstCharacter, kCharacterCount, packedCharacters_)) {
    stbtt_PackEnd(&packContext);
    atlasBitmap_.clear();
    return;
  }
  stbtt_PackEnd(&packContext);
  fontPacked_ = true;
}

void TextRenderer::initializeGraphics() {
  if (graphicsReady_) return;
  if (shaderProgram_ == 0) {
    const GLuint vertex = compile(GL_VERTEX_SHADER, kTextVertexShader);
    const GLuint fragment = compile(GL_FRAGMENT_SHADER, kTextFragmentShader);
    if (vertex == 0 || fragment == 0) {
      if (vertex != 0) glDeleteShader(vertex);
      if (fragment != 0) glDeleteShader(fragment);
      return;
    }
    shaderProgram_ = glCreateProgram();
    glAttachShader(shaderProgram_, vertex);
    glAttachShader(shaderProgram_, fragment);
    glLinkProgram(shaderProgram_);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint status = GL_FALSE;
    glGetProgramiv(shaderProgram_, GL_LINK_STATUS, &status);
    if (status != GL_TRUE) {
      glDeleteProgram(shaderProgram_);
      shaderProgram_ = 0;
      return;
    }
    viewportUniform_ = glGetUniformLocation(shaderProgram_, "viewport");
    colorUniform_ = glGetUniformLocation(shaderProgram_, "color");
    textureUniform_ = glGetUniformLocation(shaderProgram_, "atlas");

    glGenVertexArrays(1, &vertexArray_);
    glGenBuffers(1, &vertexBuffer_);
    glBindVertexArray(vertexArray_);
    glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<const void*>(sizeof(float) * 2));
    glBindVertexArray(0);
  }

  if (atlasTexture_ == 0 && !atlasBitmap_.empty()) {
    glGenTextures(1, &atlasTexture_);
    glBindTexture(GL_TEXTURE_2D, atlasTexture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RED, kAtlasWidth, kAtlasHeight, 0, GL_RED,
                 GL_UNSIGNED_BYTE, atlasBitmap_.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  }
  graphicsReady_ = true;
}

Vec2 TextRenderer::measureText(const std::string& text, float pixelHeight) const {
  const float scale = pixelHeight / kAtlasFontHeight;
  double width = 0.0;
  for (const unsigned char character : text) {
    if (character < kFirstCharacter || character >= kFirstCharacter + kCharacterCount) {
      width += 0.5 * kAtlasFontHeight * scale;
      continue;
    }
    const stbtt_packedchar& packed = packedCharacters_[character - kFirstCharacter];
    width += packed.xadvance * scale;
  }
  return {width, pixelHeight};
}

void TextRenderer::drawText(const std::string& text, float x, float y, float pixelHeight,
                            const std::array<float, 4>& color, int viewportWidth,
                            int viewportHeight) {
  if (!fontPacked_) return;
  initializeGraphics();
  if (shaderProgram_ == 0 || atlasTexture_ == 0) return;

  const float scale = pixelHeight / kAtlasFontHeight;
  std::vector<Vertex> vertices;
  vertices.reserve(text.size() * 6);
  float cursorX = x;
  const float baselineY = y + pixelHeight * 0.8F;

  for (const unsigned char character : text) {
    if (character < kFirstCharacter || character >= kFirstCharacter + kCharacterCount) {
      cursorX += 0.5F * pixelHeight;
      continue;
    }
    const stbtt_packedchar& packed = packedCharacters_[character - kFirstCharacter];
    const float x0 = cursorX + packed.xoff * scale;
    const float y0 = baselineY + packed.yoff * scale;
    const float x1 = x0 + (packed.x1 - packed.x0) * scale;
    const float y1 = y0 + (packed.y1 - packed.y0) * scale;
    const float u0 = packed.x0 / static_cast<float>(kAtlasWidth);
    const float v0 = packed.y0 / static_cast<float>(kAtlasHeight);
    const float u1 = packed.x1 / static_cast<float>(kAtlasWidth);
    const float v1 = packed.y1 / static_cast<float>(kAtlasHeight);

    vertices.push_back({x0, y0, u0, v0});
    vertices.push_back({x1, y0, u1, v0});
    vertices.push_back({x1, y1, u1, v1});
    vertices.push_back({x0, y0, u0, v0});
    vertices.push_back({x1, y1, u1, v1});
    vertices.push_back({x0, y1, u0, v1});
    cursorX += packed.xadvance * scale;
  }
  if (vertices.empty()) return;

  glUseProgram(shaderProgram_);
  glUniform2f(viewportUniform_, static_cast<float>(viewportWidth),
              static_cast<float>(viewportHeight));
  glUniform4f(colorUniform_, color[0], color[1], color[2], color[3]);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, atlasTexture_);
  glUniform1i(textureUniform_, 0);
  glBindVertexArray(vertexArray_);
  glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer_);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)), vertices.data(),
               GL_DYNAMIC_DRAW);
  glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
  glBindVertexArray(0);
}

}  // namespace gme::render
