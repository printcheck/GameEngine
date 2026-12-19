#pragma once
#include<cstdio>
#include<cstdint>
#include<vector>
#include <memory>
#include <optional>
#include <string>
#include "AssetDescriptions.h"
#include<optional>
#include "../GpuResource.h"
 
struct GLBufferHot {
  Eng::U32 id;
  Eng::U32 size;
  Eng::U8 usage;
  Eng::U8 memory;
  Eng::U16 pad;
}; 




struct BufferInfo {
  BufferDesc desc;
  std::string debugName;
  void* mapped{nullptr};
};
 
