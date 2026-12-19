#pragma once
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <memory>
#include "utilities/EngTypes.h"
#include "../VertexAttribute/Vertexdesc.h"
#include "AssetDescriptions.h" 
#include <string>
#include "Engine/Renderer/DeviceAssets/GpuResource.h"
#include "utilities/EngTypes.h"
#include <string>
#include <cstdint>
#include <vector>
#include <span>
   



	enum class IndexType {
		None,
		Lines,
		Triangles
};

struct Mesh {
  Eng::BufferHandle vertexBuffer{0};
  Eng::BufferHandle indexBuffer{0};
  std::uint32_t vertexCount{0};
  std::uint32_t indexCount{0};
  IndexType indexType{IndexType::Triangles};
  std::string debugName;
  
};
