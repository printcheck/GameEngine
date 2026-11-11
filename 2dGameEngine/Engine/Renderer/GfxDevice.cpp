#include "GfxDevice.h"
#include "..//Platform/Window.h"
#include <iostream>
#include<glad/glad.h>
#include <SDL3/sdl.h>

bool GfxDevice::Create(Window& window) {
  m_window = &window; 
  int height;
  int width;
  SDL_GetWindowSizeInPixels(window.Get(), &width, &height);
  m_viewport.height = height;
  m_viewport.width = width;
 
  m_viewport.dirty = true;
  m_context = SDL_GL_CreateContext(window.Get());
  if (!m_context) {
    std::cout << "GL Context Error: " << SDL_GetError() << "\n";
    SDL_GL_DestroyContext(m_context);
    return false;
  }


  if (!gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)) {
    std::cout << "Failed to initialize GLAD\n";
    return false;
  }
  std::cout << "Renderer Backend Setup\n";
  
  std::cout << "Viewport Set \n"
            << "Size\n"
            << "Height:"
            << m_viewport.height 
            << '\n'
            << "Width:"
            << m_viewport.width 
            << '\n';
 return true;
}

void GfxDevice::BeginFrame()
{
  if (m_viewport.dirty) {
    glViewport(0, 0, m_viewport.width, m_viewport.height);
    m_viewport.dirty = false;
  }
 
  glClearColor(0.1f, 0.1f, 0.1f, 1.0f);  
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                                                     
}

void GfxDevice::EndFrame() { SDL_GL_SwapWindow(m_window->Get()); }

void GfxDevice::Resize(int width, int height) {
  m_viewport.dirty = true;
  m_viewport.width = width;
  m_viewport.height = height;
}
