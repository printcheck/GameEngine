#pragma once
#include <string>
#include <SDL3/sdl.h>
#include <vector>



struct AppConfig 
{
 static constexpr const char* Title = "2D Game Engine";
};

enum class WindowFlags : Uint64 {
  none = 0,
  FULLSCREEN = 1 << 0,
  OPENGL = 1 << 1,
  OCCLUDED = 1 << 2,
  HIDDEN = 1 << 3,
  BORDERLESS = 1 << 4,
  RESIZABLE = 1 << 5,
  MINIMIZED = 1 << 6,
  MAXIMIZED = 1 << 7,
  MOUSE_GRABBED = 1 << 8,
  INPUT_FOCUS = 1 << 9,
  MOUSE_FOCUS = 1 << 10,
  EXTERNAL = 1 << 11,
  MODAL = 1 << 12,
  HIGH_PIXEL_DENSITY = 1 << 13,
  MOUSE_CAPTURE = 1 << 14,
  MOUSE_RELATIVE_MODE = 1 << 15,
  ALWAYS_ON_TOP = 1 << 16,
  UTILITY = 1 << 17,
  TOOLTIP = 1 << 18,
  POPUP_MENU = 1 << 19,
  KEYBOARD_GRABBED = 1 << 20,
  FILL_DOCUMENT = 1 << 21,
  VULKAN = 1 << 22,
  METAL = 1 << 23,
  TRANSPARENT = 1 << 24,
  NOT_FOCUSABLE = 1 << 25
};


inline WindowFlags operator|(WindowFlags lhs, WindowFlags rhs) {
  return static_cast<WindowFlags>(static_cast<Uint64>(lhs) |
                                  static_cast<Uint64>(rhs));
}

inline WindowFlags& operator|=(WindowFlags& lhs, WindowFlags rhs) {
  lhs = lhs | rhs;
  return lhs;
}


struct WindowConfig {
  int width = 800;
  int height = 600;
  
  const char* WindowTitle  {AppConfig::Title};
  Uint64 CreateFlags() const;
  WindowFlags Flags{WindowFlags::RESIZABLE | WindowFlags::OPENGL};
  
};


