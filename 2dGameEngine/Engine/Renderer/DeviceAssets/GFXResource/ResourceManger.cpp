#include "Engine/Renderer/DeviceAssets/GFXResource/ResourceHandle.h"
#include "Engine/Renderer/Backends/OpenGL/GLTexture.h"
#include "Engine/Renderer/Backends/OpenGL/GlMesh.h"
#include "Engine/Renderer/Backends/OpenGL/GlShader.h"
#include "Engine/Renderer/Types/RenderingTypes.h"
 /*
 
std::optional<std::unique_ptr<ITexture>> ResourceManger::CreateTexture(
    const TextureDesc& desc, const TextureSource* source,
    std::string* errorLog) {
  if (m_backend != Eng::RenderBackend::OpenGL) {
    if (errorLog) {
      *errorLog = "Texture backend is not implemented";
    }
    return std::nullopt;
  }

  auto texture = GLTexture::Create(desc, source);
  if (!texture) {
    if (errorLog) {
      *errorLog = "Failed to create GL texture";
    }
    return std::nullopt;
  }

  return std::unique_ptr<ITexture>(
      std::make_unique<GLTexture>(std::move(*texture)));
}

std::optional<std::unique_ptr<IShader>> ResourceManger::CreateShader(
    const ShaderDesc& desc, std::string* errorLog) {
  if (m_backend != Eng::RenderBackend::OpenGL) {
    if (errorLog) {
      *errorLog = "Shader backend is not implemented";
    }
    return std::nullopt;
  }

  auto shader = GLShader::Create(desc, errorLog);
  if (!shader) {
    if (errorLog && errorLog->empty()) {
      *errorLog = "Failed to create GL shader";
    }
    return std::nullopt;
  }
  return std::unique_ptr<IShader>(shader->release());
}

*/