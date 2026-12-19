#pragma once
#include<memory>
#include<optional>
#include<string>
#include "utilities/EngTypes.h"
#include "AssetDescriptions.h"
#include "../GpuResource.h"

class ITexture : public IGpuResource {
 public:
  virtual ~ITexture() = default;
  virtual Eng::U32 id() const = 0;
  virtual TextureDesc desc() const = 0;
  virtual void Upload(const TextureSource& src,
                      Eng::U32 x = 0,
                      Eng::U32 y = 0,
                      Eng::U32 level = 0) = 0;
  virtual void GenerateMips() = 0;
};


class TextureCore {
 public:
  static std::optional<std::unique_ptr<ITexture>> Create(
      const TextureDesc& desc, const TextureSource* source = nullptr,
      std::string* errorLog = nullptr);
};