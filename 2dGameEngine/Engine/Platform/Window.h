#pragma once
#include <string>
#include <memory> 
#include "ConfigSetup.h"

struct SDL_Window;
using winptr = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;


class Window {

 public:
  Window() : m_window(nullptr, &SDL_DestroyWindow) {};
   bool Create(const WindowConfig& config);
   SDL_Window* Get() const { return m_window.get(); }

  private:
    winptr m_window;

};
