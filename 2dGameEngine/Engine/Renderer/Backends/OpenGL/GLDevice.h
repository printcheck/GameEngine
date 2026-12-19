#pragma once

#include <string>

#include <SDL3/SDL.h>

#include "..//GfxDevice.h"
#include "Engine/Renderer/Device/Viewport/Viewport.h"

namespace Eng {
class  GlDevice : public GfxDevice {
 public:
  bool Setup() override;
  void BeginFrame() override;
  void EndFrame() override;
  void Resize(int width, int height) override;
  void CreateDescriptionSets(const Atr::VertexLayout& layout) override;
  void CreateDescriptionSets(const std::vector<Atr::VertexLayout>& layouts) override;

 private:
  void DrainGLErrors();
  bool CheckGLError(const char* what, std::string* errorLog);
  Viewport m_viewport{800, 600};
  SDL_GLContext m_context{};
  SDL_Renderer* m_renderer{};
  SDL_Window* m_window{};
};
}
