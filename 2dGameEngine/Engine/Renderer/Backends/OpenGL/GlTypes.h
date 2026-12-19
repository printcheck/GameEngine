 #pragma once
#include <optional>
#include "Engine/Renderer/DeviceAssets/Texture/Texture.h"
#include "Engine/AssetDescriptions.h"
#include "utilities/EngTypes.h"
#include <string>
struct GLBufferHot
{   
  Eng::U32 GLname{0};

};
struct Buffer {
  Eng::U32 size{0};
  Eng::U16 usage{0};
  Eng::U8 memory{0};
  Eng::U8 flags{0};
};

struct GLShader
{
  const ShaderDesc& desc;
}; 
struct ShaderHot 
{
  Eng::U32 shaderid{0};
};

struct GlTextureHot 
{
  Eng::U32 m_GLTextureID = 0;
};

struct texturecold
{
  TextureDesc m_desc;
}			   time ar
iel camew in was at 2:26