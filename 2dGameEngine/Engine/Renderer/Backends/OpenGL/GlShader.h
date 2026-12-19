#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include "Engine/AssetDescriptions.h"
#include "Engine/Renderer/DeviceAssets/Shader/Shader.h"
   struct shaderhot 
   {
  Eng::U32 m_GlShaderID = 0;
};


class GLShader {
 
public:
  static std::optional<std::unique_ptr<GLShader>> Create(
      const ShaderDesc& desc, std::string* errorLog = nullptr);

  void Bind() const ;
  void Unbind() const;
  void Release();
  ShaderStage GetStage() const{ return m_stage; }

  GLShader(const GLShader&) = delete;
  GLShader& operator=(const GLShader&) = delete;
  GLShader(GLShader&&) noexcept = delete;
  GLShader& operator=(GLShader&&) noexcept = delete;
  ~GLShader() override;

 private:
  GLShader(Eng::U32 id, ShaderStage stage)
      : m_GlShaderID(id), m_stage(stage) {}

  Eng::U32 m_GlShaderID = 0;
  ShaderStage m_stage = ShaderStage::None;
};