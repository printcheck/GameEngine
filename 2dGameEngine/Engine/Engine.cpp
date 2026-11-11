#include "Engine.h"
#include "..//GpuResources/Shader/ShaderBase.h"



void Engine::start() { start(m_appConfig, m_windowConfig); }

void Engine::start(const AppConfig& config, const WindowConfig& winconfig) {
  m_context.start(config);
  m_window.Create(winconfig);
  m_GfxDevice.Create(m_window);

  m_running = true;
} 

void Engine::update() {while(m_running) m_GfxDevice.BeginFrame(); m_GfxDevice.EndFrame();
}

void Engine::shutdown() { return; }
