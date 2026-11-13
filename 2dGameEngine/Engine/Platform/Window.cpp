
#include<glad/glad.h>
#include "Window.h"
#include <SDL3/sdl.h>
#include <iostream>




bool Window::Create() {
  
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

  m_window = SDL_CreateWindow(AppConfig::Title,800,600,
                                  SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
  if (!m_window) {
    std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << '\n';
    return false;
  }

  std::cout << "Window Created: " << AppConfig::Title << '\n';
  return true;
}
/*
bool Window::Create(const WindowConfig& config) {
  m_window.reset
  (SDL_CreateWindow(
                config.WindowTitle, config.width,
                config.height, config.CreateFlags())
      );
  if (m_window == nullptr) {
    std::cout << "Failed To Create Window \n ";
    return false;
  }
  std::cout << "Window Created:" << config.WindowTitle << '\n'; 
  return m_window != nullptr;
}
*/