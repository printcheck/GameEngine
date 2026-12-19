#pragma once
#include <string>
#include <span>
#include "Utilities/EngTypes.h"
#include "AssetBase.h"
#include "AssetDescriptions.h"


class ShaderAsset : public AssetBase {
 public:
  ShaderAsset(AssetType type, AssetID id, const std::string& path, 
              const std::string& metadata,
              ShaderStage stage, ShaderFormat format,
              std::span<const std::byte> source)
      : AssetBase(type, id, path, metadata),
        m_stage(stage), m_format(format), m_source(source) {}
  
  ~ShaderAsset() override = default;
  
  ShaderStage GetStage() const { return m_stage; }
  ShaderFormat GetFormat() const { return m_format; }
  std::span<const std::byte> GetSource() const { return m_source; }

  ShaderDesc ToShaderDesc() const {
    return {m_source, m_format, m_stage};
  }

  const ShaderDesc GetDescription() const {
    return ToShaderDesc();
  }

 private:
  ShaderStage m_stage = ShaderStage::None;
  ShaderFormat m_format = ShaderFormat::None;
  std::span<const std::byte> m_source;
  
  ShaderAsset(const ShaderAsset&) = delete;
  ShaderAsset& operator=(const ShaderAsset&) = delete;
};
