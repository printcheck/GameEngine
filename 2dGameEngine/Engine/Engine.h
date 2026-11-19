#pragma once
#include<glad/glad.h>

#include"Renderer/Device/GfxDevice.h"
 

class Engine {
 public:
  Engine() = default;
  ~Engine() { shutdown(); }
  void start();
  void update();
  void shutdown();

 private:
  bool m_running = false;
  GfxDevice m_GfxDevice;
};