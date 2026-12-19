#pragma once
#include<Renderer/DeviceAssets/VertexAttribute/Vertexdesc.h>

class GfxDevice {
 public:
  virtual ~GfxDevice() = default;
  virtual bool Setup() = 0;
  virtual void BeginFrame() = 0;
  virtual void EndFrame() = 0;
  virtual void Resize(int width, int height) = 0;
  virtual void CreateDescriptionSets(const Atr::VertexLayout& layout) = 0;
  virtual void CreateDescriptionSets(const std::vector<Atr::VertexLayout>& layouts) = 0;

 protected:
  GfxDevice() = default;
  GfxDevice(const GfxDevice&) = delete;
  GfxDevice& operator=(const GfxDevice&) = delete;
};

class RenderingDevice : public GfxDevice {};

		   