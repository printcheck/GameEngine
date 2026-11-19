// SDL3 + OpenGL 4.5 core harness for Texture.
//
//   Stage 1: readback tests (no drawing): verify what the GPU actually stored.
//   Stage 2: draw a checkerboard on a fullscreen triangle.
//
// Keys:  N = toggle NEAREST / LINEAR magnification,  Esc = quit.

#include <SDL3/SDL.h>
#include <glad/glad.h>  // glad1; for glad2 see the comment in InitGL()

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

#include "../2dGameEngine/Engine/Renderer/GpuResources/Texture/Texture.h"

// ---------------------------------------------------------------------------
// Tiny test macro (assert() vanishes in release builds, this doesn't)
// ---------------------------------------------------------------------------
static int g_failures = 0;
#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                        \
    }                                                                      \
  } while (0)

// ---------------------------------------------------------------------------
// GL debug output: far more useful than polling glGetError.
// Because of GL_DEBUG_OUTPUT_SYNCHRONOUS, a breakpoint in here has the
// offending gl* call on the stack.
// ---------------------------------------------------------------------------
static void APIENTRY GlDebugCallback(GLenum, GLenum, GLuint, GLenum severity,
                                     GLsizei length, const GLchar* message,
                                     const void*) {
  if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;
  std::fprintf(stderr, "GL: %.*s\n", static_cast<int>(length), message);
}

// ---------------------------------------------------------------------------
// Shaders
// ---------------------------------------------------------------------------
static const char* kVertSrc = R"(#version 450 core
out vec2 uv;
void main() {
  // Fullscreen triangle from gl_VertexID: (0,0) (2,0) (0,2).
  // Oversized on purpose; the part outside the screen is clipped and the
  // visible part maps to uv 0..1. No vertex buffer needed.
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  uv = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

static const char* kFragSrc = R"(#version 450 core
in vec2 uv;
out vec4 color;
// binding = 0 ties this sampler to texture unit 0. glBindTextureUnit(0, id)
// on the CPU side is the link between your Texture object and this shader.
layout(binding = 0) uniform sampler2D tex;
void main() { color = texture(tex, uv); }
)";

static GLuint CompileShader(GLenum type, const char* src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[1024];
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    std::fprintf(stderr, "Shader compile error:\n%s\n", log);
    glDeleteShader(s);
    return 0;
  }
  return s;
}

static GLuint LinkProgram(const char* vs, const char* fs) {
  GLuint v = CompileShader(GL_VERTEX_SHADER, vs);
  GLuint f = CompileShader(GL_FRAGMENT_SHADER, fs);
  if (!v || !f) return 0;
  GLuint p = glCreateProgram();
  glAttachShader(p, v);
  glAttachShader(p, f);
  glLinkProgram(p);
  glDeleteShader(v);  // flagged for deletion; freed once the program is gone
  glDeleteShader(f);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[1024];
    glGetProgramInfoLog(p, sizeof log, nullptr, log);
    std::fprintf(stderr, "Program link error:\n%s\n", log);
    glDeleteProgram(p);
    return 0;
  }
  return p;
}

// ---------------------------------------------------------------------------
// Stage 1: readback tests
// ---------------------------------------------------------------------------
static void TestRGBA8RoundTrip() {
  const uint8_t px[] = {255, 0, 0,   255, 0,   255, 0,   255,   // red, green
                        0,   0, 255, 255, 255, 255, 255, 255};  // blue, white
  TextureDesc d{2, 2, 1, 1, TextureFormat::RGBA8};
  TextureSource s{&px,2, 2, 1, TextureFormat::RGBA8};
  auto t = Texture::Create(d, &s);
  

  uint8_t out[16] = {};
  glGetTextureImage(t->id(), 0, GL_RGBA, GL_UNSIGNED_BYTE, sizeof out, out);
  CHECK(std::memcmp(px, out, sizeof px) == 0);
}

// 3 pixels wide: each row is 3 bytes, which is NOT 4-byte aligned. Without
// the GL_UNPACK_ALIGNMENT fix in Create this comes back skewed.
static void TestR8OddWidth() {
  const uint8_t px[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
  TextureDesc d{3, 3, 1, 1, TextureFormat::R8};
  TextureSource s{px,3, 3, 1, TextureFormat::R8,1};
  auto t = Texture::Create(d, &s);
 
  uint8_t out[9] = {};
  glPixelStorei(GL_PACK_ALIGNMENT, 1);  // otherwise the readback is skewed
  glGetTextureImage(t->id(), 0, GL_RED, GL_UNSIGNED_BYTE, sizeof out, out);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  CHECK(std::memcmp(px, out, sizeof px) == 0);
}

// Values above 1.0 must survive in a float format (no clamping).
static void TestRGBA32FRoundTrip() {
  const float px[] = {2.5f, -1.0f, 0.25f, 100.0f};
  TextureDesc d{1, 1, 1, 1, TextureFormat::RGBA32F};
  TextureSource s{px,1, 1, 1, TextureFormat::RGBA32F};
  auto t = Texture::Create(d, &s);
 

  float out[4] = {};
  glGetTextureImage(t->id(), 0, GL_RGBA, GL_FLOAT, sizeof out, out);
  CHECK(std::memcmp(px, out, sizeof px) == 0);
}

static void TestMipClamp() {
  std::vector<uint8_t> px(64 * 64 * 4, 128);
  TextureDesc d{64, 64, 1, 99, TextureFormat::RGBA8};
  TextureSource s{px.data(),64, 64, 1, TextureFormat::RGBA8};
  auto t = Texture::Create(d, &s);
 

  GLint levels = 0;
  glGetTextureParameteriv(t->id(), GL_TEXTURE_IMMUTABLE_LEVELS, &levels);
  CHECK(levels == 7);  // 64 -> 32 -> 16 -> 8 -> 4 -> 2 -> 1 = 7 levels
}

static void TestRejections() {
  uint8_t px[16] = {};
  {  // size mismatch between desc and source
    TextureDesc d{2, 2, 1, 1, TextureFormat::RGBA8};
    TextureSource s{px,4, 4, 1, TextureFormat::RGBA8};
    CHECK(!Texture::Create(d, &s).has_value());
  }
  {  // zero width
    TextureDesc d{0, 2, 1, 1, TextureFormat::RGBA8};
    CHECK(!Texture::Create(d, nullptr).has_value());
  }
  {  // depth formats cannot be uploaded
    TextureDesc d{2, 2, 1, 1, TextureFormat::Depth24Stencil8};
    TextureSource s{nullptr,2, 2, 1, TextureFormat::Depth24Stencil8};
    CHECK(!Texture::Create(d, &s).has_value());
  }
  {  // but a depth texture with no source is fine
    TextureDesc d{2, 2, 1, 1, TextureFormat::Depth24Stencil8};
    auto t = Texture::Create(d, nullptr);
   
  }
}

static void TestOwnership() {
  uint8_t px[4] = {1, 2, 3, 4};
  TextureDesc d{1, 1, 1, 1, TextureFormat::RGBA8};
  TextureSource s{px,1, 1, 1, TextureFormat::RGBA8};
  auto o = Texture::Create(d, &s);
  

  Texture a = std::move(*o);
  const GLuint oldId = a.id();
  CHECK(glIsTexture(oldId));

  Texture b = std::move(a);   // move construct
  CHECK(a.id() == 0);         // source emptied
  CHECK(b.id() == oldId);     // destination took over the name
  CHECK(glIsTexture(oldId));  // still alive, nothing deleted it

 
}   

static void RunTests() {
  std::printf("Running texture tests...\n");
  TestRGBA8RoundTrip();
  TestR8OddWidth();
  TestRGBA32FRoundTrip();
  TestMipClamp();
  TestRejections();
  TestOwnership();
  std::printf(g_failures == 0 ? "All tests passed.\n" : "%d check(s) FAILED.\n",
              g_failures);
}
 
// ---------------------------------------------------------------------------
// Stage 2: visual test image
// ---------------------------------------------------------------------------
static std::vector<uint8_t> MakeCheckerboard(uint32_t size, uint32_t cell) {
  std::vector<uint8_t> px(size * size * 4);
  for (uint32_t y = 0; y < size; ++y) {
    for (uint32_t x = 0; x < size; ++x) {
      const bool on = ((x / cell) + (y / cell)) % 2 == 0;
      uint8_t* p = &px[(y * size + x) * 4];
      p[0] = on ? 240 : 30;  // R
      p[1] = on ? 200 : 60;  // G
      p[2] = on ? 40 : 160;  // B
      p[3] = 255;            // A
    }
  }
  // A red pixel in the first row (bottom-left in GL's convention) so you can
  // tell at a glance whether the image is flipped.
  px[0] = 255;
  px[1] = 0;
  px[2] = 0;
  return px;
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
static bool InitGL() {
  // glad1. For glad2 use:
  //   gladLoadGL((GLADloadfunc)SDL_GL_GetProcAddress)
  // SDL3 returns SDL_FunctionPointer, so the cast is required either way.
  if (!gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)) {
    std::fprintf(stderr, "Failed to load OpenGL functions\n");
    return false;
  }
  if (!GLAD_GL_VERSION_4_5) {
    std::fprintf(stderr, "OpenGL 4.5 is required (DSA)\n");
    return false;
  }
  return true;
}

int main(int, char**) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {  // SDL3: returns true on success
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }

  // Attributes must be set BEFORE creating the window.
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);

  // SDL3: no x/y arguments, flags are 64-bit.
  SDL_Window* window = SDL_CreateWindow(
      "texture test", 800, 600, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
  if (!window) {
    std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
    return 1;
  }

  SDL_GLContext ctx = SDL_GL_CreateContext(window);
  if (!ctx) {
    std::fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError());
    return 1;
  }
  SDL_GL_MakeCurrent(window, ctx);
  SDL_GL_SetSwapInterval(1);  // vsync

  if (!InitGL()) return 1;

  glEnable(GL_DEBUG_OUTPUT);
  glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
  glDebugMessageCallback(GlDebugCallback, nullptr);

  std::printf("GL %s | %s\n", glGetString(GL_VERSION),
              glGetString(GL_RENDERER));

  RunTests();

  // --- Draw setup ---------------------------------------------------------
  GLuint program = LinkProgram(kVertSrc, kFragSrc);
  if (!program) return 1;

  GLuint vao = 0;  // core profile requires a bound VAO even with no attributes
  glCreateVertexArrays(1, &vao);

  const auto board = MakeCheckerboard(8, 1);  // 8x8, one-pixel cells
  TextureDesc desc{8, 8, 1, 4, TextureFormat::RGBA8};
  TextureSource src{board.data(),8, 8, 1, TextureFormat::RGBA8};
  auto tex = Texture::Create(desc, &src);
  if (!tex) {
    std::fprintf(stderr, "Texture::Create failed\n");
    return 1;
  }

  bool nearest = false;

  // --- Main loop ----------------------------------------------------------
  bool running = true;
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      if (e.type == SDL_EVENT_KEY_DOWN) {  // SDL3: e.key.key, not keysym.sym
        if (e.key.key == SDLK_ESCAPE) running = false;
        if (e.key.key == SDLK_N) {
          nearest = !nearest;
          glTextureParameteri(tex->id(), GL_TEXTURE_MAG_FILTER,
                              nearest ? GL_NEAREST : GL_LINEAR);
          std::printf("mag filter: %s\n", nearest ? "NEAREST" : "LINEAR");
        }
      }
    }

    
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    glViewport(0, 0, w, h);

    glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(program);
    glBindTextureUnit(0, tex->id()); 
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);


SDL_GL_SwapWindow(window);
  }

 
  tex.reset();  
  glDeleteVertexArrays(1, &vao);
  glDeleteProgram(program);

  SDL_GL_DestroyContext(ctx); 
  SDL_DestroyWindow(window);
  SDL_Quit();
  return g_failures == 0 ? 0 : 2;
}