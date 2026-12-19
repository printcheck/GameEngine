#include "Engine.h"
#include <Renderer/Device/GfxDevice.h>
 #include<glm/glm.hpp>
#include<iostream>
#include"Platform/Context.h"
#include"Platform/Window.h"
#include"Platform/ConfigSetup.h"




Engine::Engine()
    : m_gfxDevice(Eng::CreateRenderDevice(Eng::RenderBackend::OpenGL)),
      m_renderer(*m_gfxDevice.get()) {};

void Engine::start() {
  m_running = m_gfxDevice && m_gfxDevice->Setup();
}

void Engine::update() {
  while (m_running) {
    m_renderer.Update();
  }
}

void Engine::shutdown() { return; }
