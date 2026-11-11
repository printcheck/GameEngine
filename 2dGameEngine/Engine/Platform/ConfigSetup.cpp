#include "ConfigSetup.h"
#include <SDL3/sdl.h>
	inline bool HasFlag(WindowFlags flags, WindowFlags flag) {
  return (static_cast<uint64_t>(flags) & static_cast<uint64_t>(flag)) != 0;
}
 Uint64 WindowConfig::CreateFlags() const { Uint64 flags = 0;
   if (HasFlag(Flags, WindowFlags::FULLSCREEN)) {
     flags |= SDL_WINDOW_FULLSCREEN;
   }
   if (HasFlag(Flags, WindowFlags::OPENGL)) {
     flags |= SDL_WINDOW_OPENGL;
   }
   if (HasFlag(Flags, WindowFlags::OCCLUDED)) {
     flags |= SDL_WINDOW_OCCLUDED;
   }
   if (HasFlag(Flags, WindowFlags::HIDDEN)) {
     flags |= SDL_WINDOW_HIDDEN;
   }
   if (HasFlag(Flags, WindowFlags::RESIZABLE)) {
     flags |= SDL_WINDOW_RESIZABLE;
   }

   if (HasFlag(Flags, WindowFlags::MAXIMIZED)) {
     flags |= SDL_WINDOW_MAXIMIZED;
   }
   if (HasFlag(Flags, WindowFlags::MOUSE_GRABBED)) {
     flags |= SDL_WINDOW_MOUSE_GRABBED;
   }
   if (HasFlag(Flags, WindowFlags::INPUT_FOCUS)) {
     flags |= SDL_WINDOW_INPUT_FOCUS;
   }
   return flags;
 }
