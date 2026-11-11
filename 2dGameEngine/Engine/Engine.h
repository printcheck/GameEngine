#pragma once
#include<glm/glm.hpp>
#include<iostream>
#include"Platform/Context.h"
#include"Platform/Window.h"
#include"Platform/ConfigSetup.h"
#include"Renderer/GfxDevice.h"

class Engine {
 public:
  Engine() = default;
  ~Engine() { shutdown(); }
  void start();
  void start(const AppConfig& config, const WindowConfig& winconfig);
  void update();
  void shutdown();

 private:
  bool m_running = false;
  AppConfig m_appConfig;
  WindowConfig m_windowConfig;

  Context m_context;
  Window m_window;
  GfxDevice m_GfxDevice;
};