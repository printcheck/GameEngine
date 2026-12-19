#pragma once
#include <memory>
#include <optional>
#include <string>
#include "Engine/Renderer/Types/RenderingTypes.h"
#include "utilities/EngTypes.h"
#include <Engine/Scene/AssetManager/Assets/AssetBase.h>
#include "../Shader/Shader.h"
#include "../Texture/Texture.h"
#include "../Mesh/Mesh.h"



namespace Eng {

template <typename Tag>
struct Handle {
  static constexpr U32 IndexBits{16};
  static constexpr U32 IndexMask{(U32{1} << IndexBits) - 1};
  static constexpr U32 GenerationMask{0xFFFFu};

  U32 bits{0};

  static constexpr Handle Make(U32 index, U32 generation) {
    return Handle{((generation & GenerationMask) << IndexBits) |
                  (index & IndexMask)};
  }

  constexpr U32 Index() const { return bits & IndexMask; }
  constexpr U32 Generation() const { return bits >> IndexBits; }
  constexpr bool IsValid() const { return Generation() != 0; }
  friend constexpr bool operator==(Handle, Handle) = default;
};

using BufferHandle = Handle<struct BufferAsset>;
using TextureHandle = Handle<struct TextureAsset>;
using SamplerHandle = Handle<struct SamplerAsset>;
using ShaderHandle = Handle<struct ShaderAsset>;
using PipelineHandle = Handle<struct PipelineAsset>;
using BindGroupLayoutHandle = Handle<struct BindGroupLayoutAsset>;
using BindGroupHandle = Handle<struct BindGroupAsset>;

} 



