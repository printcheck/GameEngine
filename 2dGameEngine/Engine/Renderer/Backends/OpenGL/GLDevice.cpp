
#include <glad/glad.h>
#include "Engine/Renderer/Backends/OpenGL/GLDevice.h"
#include "Engine/Platform/Window.h"
#include <cstdio>
#include <string>

namespace Eng {

void GlDevice::DrainGLErrors() {}
bool GlDevice::CheckGLError(const char* what, std::string* errorLog) { return true; }


#include <iostream>

#include <SDL3/sdl.h>
 
static int g_failures = 0;
#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                        \
    }                                                                      \
  } while (0)




static void APIENTRY GlDebugCallback(GLenum, GLenum, GLuint, GLenum severity,
                                     GLsizei length, const GLchar* message,
                                     const void*) {
  if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;
  std::fprintf(stderr, "GL: %.*s\n", static_cast<int>(length), message);
}


  
bool GlDevice::Setup() {
  if (!SDL_Init(SDL_INIT_VIDEO)) {  // SDL3: returns true on success
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }

  // Attributes must be set BEFORE creating the window.
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);

  // SDL3: no x/y arguments, flags are 64-bit.
   m_window = SDL_CreateWindow(
      "test", 800, 600, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
  if (!m_window) {
    std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
    return 1;
  }

   m_context = SDL_GL_CreateContext(m_window);
  if (!m_context) {
    std::fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError());
    return false;
  }
  SDL_GL_MakeCurrent(m_window, m_context);
  SDL_GL_SetSwapInterval(1);  // vsync
  if (!gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)) {
    std::fprintf(stderr, "Failed to load OpenGL functions\n");
    return false;
  }
  if (!GLAD_GL_VERSION_4_6) {
    std::fprintf(stderr, "OpenGL 4.6 is required (DSA)\n");
    return false;
  }
  return true;
}

void GlDevice::BeginFrame()
{
  const double now = ((double)SDL_GetTicks()) / SDL_MS_PER_SECOND;
  const float red = (float)(0.5 + 0.5 * SDL_sin(now));
  const float green = (float)(0.5 + 0.5 * SDL_sin(now + SDL_PI_D * 2 / 3));
  const float blue = (float)(0.5 + 0.5 * SDL_sin(now + SDL_PI_D * 4 / 3));
  glClearColor(red, green, blue, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
 }

void GlDevice::EndFrame() { SDL_GL_SwapWindow(m_window); }

void GlDevice::Resize(int width, int height) {
  m_viewport.dirty = true;
  m_viewport.width = width;
  m_viewport.height = height;
}

void GlDevice::CreateDescriptionSets(const Atr::VertexLayout& layout) {}

}
