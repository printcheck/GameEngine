#pragma once
#include <memory>
#include <SDL3/sdl.h>
#include "Viewport/Viewport.h"
class Window;
enum class BackendType { OpenGL, Vulkan, DirectX12, Metal }; 

class GfxDevice {
 public:
   
   bool Create(Window& window);
   void BeginFrame();
   void EndFrame();
   void Resize(int width, int height);
   BackendType& GetBackendType() const { return *m_backendType; }
 private:
   BackendType* m_backendType{nullptr};
   SDL_GLContext m_context{};
   Viewport m_viewport;
   Window* m_window{nullptr};
};

