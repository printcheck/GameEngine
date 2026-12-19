#include "Renderer.h"

void Renderer::Update() {
	m_device.BeginFrame();
  m_device.EndFrame();
}
