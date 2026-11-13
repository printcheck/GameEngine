#pragma once
#include <string>
#include <memory> 
#include "ConfigSetup.h"
#include<SDL3/Sdl.h>
#include<iostream>

using winptr = SDL_Window*;


class Window {

 public:
 
  ~Window() { shutdown(); }
   bool Create();
  SDL_Window* Get() const { return m_window; }

  private:
  winptr m_window{nullptr};
   void shutdown() {
      std::cout << "Window Destroyed"; SDL_DestroyWindow(m_window);
   };
};
