#pragma once
#include "Core/Math.hpp"
#include "Utilities/EngTypes.h"
#include "AssetBase.h"
#include "AssetDescriptions.h" 




class TextureAsset : public AssetBase
{	public:
  TextureAsset(AssetType type, AssetID id, const std::string& path,
               const std::string& metadata, const TextureDesc& description,
               const TextureSource* source = nullptr)
      : AssetBase(type, id, path, metadata),
        m_desc(description),
        m_source(source != nullptr
                     ? *source
                     : TextureSource{nullptr, description.width,
                                     description.height, description.depth,
                                     description.format, 0}) {}

  ~TextureAsset() override = default;
  const TextureDesc& getdescription() const { return m_desc; }
  const TextureDesc& GetDescription() const { return m_desc; }
  TextureDesc ToTextureDesc() const { return m_desc; }
  TextureSource ToTextureSource() const { return m_source; }

 private:

  const TextureDesc m_desc;
  const TextureSource m_source;
  TextureAsset(const TextureAsset&) = delete;
  TextureAsset& operator=(const TextureAsset&) = delete;

};

