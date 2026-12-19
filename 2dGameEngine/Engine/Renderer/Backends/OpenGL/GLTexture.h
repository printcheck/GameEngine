#pragma once
#include <optional>

#include "Engine/Renderer/DeviceAssets/Texture/Texture.h"
#include "Engine/AssetDescriptions.h"
#include "utilities/EngTypes.h"
#include <string>



class GLTexture {
 public:
  static std::optional<GLTexture> Create(
	  const TextureDesc& desc,
	  const TextureSource* source = nullptr);

  Eng::U32 GetId() const;
  Eng::U32 id() const;
  TextureDesc desc() const;
  void Bind() const ;
  void Unbind() const ;
  void Release();
  void Upload(const TextureSource& src,
			  Eng::U32 x = 0,
			  Eng::U32 y = 0,
			  Eng::U32 level = 0);
  void GenerateMips();



 private:
  

