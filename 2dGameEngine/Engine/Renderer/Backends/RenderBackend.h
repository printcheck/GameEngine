#pragma once

#include <memory>

#include "Engine/Renderer/Types/RenderingTypes.h"
#include "Engine/Renderer/Device/GfxDevice.h"

namespace Eng {
std::unique_ptr<GfxDevice> CreateRenderDevice(RenderBackend backend);
}

