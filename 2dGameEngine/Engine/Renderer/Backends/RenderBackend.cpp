#include "Engine/Renderer/Device/RenderBackend.h"

#include "Engine/Renderer/Backends/OpenGL/GLDevice.h"

namespace Eng {

std::unique_ptr<GfxDevice> CreateRenderDevice(RenderBackend backend) {
  switch (backend) {
	case RenderBackend::OpenGL:
	  return std::make_unique<GlDevice>();
	case RenderBackend::Vulkan:
	  return nullptr;
  }
  return nullptr;
}

}
