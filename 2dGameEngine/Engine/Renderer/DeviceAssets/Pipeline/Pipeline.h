#pragma once
#pragma once
#include<cstdio>
#include<cstdint>
#include<vector>
#include <memory>
#include <optional>
#include <string>
#include "../GFXResource/ResourceHandle.h"

#include "../GpuResource.h"

struct PipelineDesc {
  Eng::ShaderHandle vertexShader{};
  Eng::ShaderHandle fragmentShader{};
       
  std::string_view debugName;
};