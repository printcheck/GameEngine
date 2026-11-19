#pragma once
#include <memory>
#include <SDL3/sdl.h>
#include "Viewport/Viewport.h"

enum class BackendType { OpenGL, Vulkan, DirectX12, Metal }; 

class GfxDevice {
 public:
   
   bool Create();
   void BeginFrame();
   void EndFrame();
   void Resize(int width, int height);
   BackendType& GetBackendType() const { return *m_backendType; }
 
 private:
   BackendType* m_backendType{nullptr};
   SDL_GLContext m_context{};
   SDL_Renderer* m_renderer{};
   SDL_Window* m_window{};
   Viewport m_viewport{.width{800}, .height{600}};
   };
		   