#include "Window.h"
#include <SDL3/sdl.h>
#include <iostream>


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
