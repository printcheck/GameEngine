
#include<glad/glad.h>
#include "GfxDevice.h"
#include <Platform/Window.h>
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


  
bool GfxDevice::Create() {

     SDL_SetAppMetadata("GLAD SDL3 example", "1.0", "sh.glad.gen.sdl3.callbacks");

  if (!SDL_Init(SDL_INIT_VIDEO))
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

  if (!SDL_CreateWindowAndRenderer("[glad] GL with SDL3 callback main",
                                   m_viewport.width, m_viewport.height,
                                   SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL,
                                   &m_window, &m_renderer)) {
    SDL_Log("Couldn't create window/renderer: %s", SDL_GetError());
    return SDL_APP_FAILURE;
  }

  m_context = SDL_GL_CreateContext(m_window);

  gladLoadGL();
  return true;
}

void GfxDevice::BeginFrame()
{
  const double now = ((double)SDL_GetTicks()) / SDL_MS_PER_SECOND;
  const float red = (float)(0.5 + 0.5 * SDL_sin(now));
  const float green = (float)(0.5 + 0.5 * SDL_sin(now + SDL_PI_D * 2 / 3));
  const float blue = (float)(0.5 + 0.5 * SDL_sin(now + SDL_PI_D * 4 / 3));
  glClearColor(red, green, blue, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
 
                           }

void GfxDevice::EndFrame() { SDL_GL_SwapWindow(m_window); }

void GfxDevice::Resize(int width, int height) {
  m_viewport.dirty = true;
  m_viewport.width = width;
  m_viewport.height = height;
}
