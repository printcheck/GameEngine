#include "Engine.h"
#include <Renderer/Device/GfxDevice.h>
 #include<glm/glm.hpp>
#include<iostream>
#include"Platform/Context.h"
#include"Platform/Window.h"
#include"Platform/ConfigSetup.h"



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
