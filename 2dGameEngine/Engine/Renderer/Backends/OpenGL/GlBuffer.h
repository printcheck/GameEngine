#pragma once
#include<cstdint>
#include"utilities/EngTypes.h"
#include "Engine/Renderer/DeviceAssets/Buffer/Buffer.h"
#include "Engine/AssetDescriptions.h"
#include <cstddef>
#include <string>
  

/*
















class GlBuffer 
{
 public:
  static GlBuffer Create(const BufferDesc& desc);

  ~GlBuffer();
  void Upload(const void* data) ;
  Eng::U32 GetId() const ;
  void Bind() const;
  void Unbind() const;
  void Release();

 private:
  GlBuffer() = default;

  Eng::U32 m_id = 0;
  Eng::U32 m_size = 0;
  GLenum m_target = 0;
};		*/