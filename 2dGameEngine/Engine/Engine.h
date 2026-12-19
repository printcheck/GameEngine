#pragma once

#include <memory>
#include"Renderer/Device/GfxDevice.h"
#include "Engine/Renderer/Renderer.h"
#include "Engine/Renderer/Device/GfxDevice.h"
#include "Engine/Renderer/Device/RenderBackend.h"
#include "Engine/Renderer/Types/RenderingTypes.h"

class Engine {
 public:
  Engine();
  ~Engine() { shutdown(); }

  void start();
  void update();
  void shutdown();

  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

 private:
  bool m_running{false};
  std::unique_ptr<GfxDevice> m_gfxDevice;
  Renderer m_renderer;
};
