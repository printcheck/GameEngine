#include "Engine.h"
#include <Renderer/Device/GfxDevice.h>




void Engine::start() {m_running = m_GfxDevice.Create();
  return;
} 

void Engine::update() {
  while (m_running) {
    m_GfxDevice.BeginFrame();
    m_GfxDevice.EndFrame();
  }
}

void Engine::shutdown() { return; }
