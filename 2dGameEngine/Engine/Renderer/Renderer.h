#pragma once
#include"Device/GfxDevice.h"

#include "DeviceAssets/GFXResource/ResourceHandle.h"

class Renderer {
 public:
  Renderer(GfxDevice& device) : m_device(device) {};
  void Update();
  
 private:

  GfxDevice& m_device;
  


};