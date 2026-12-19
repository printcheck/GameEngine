#pragma once
 #include"utilities/EngTypes.h"
#include"Renderer/DeviceAssets/VertexAttribute/Vertexdesc.h"
#include<span>

enum class ShaderFormat : Eng::U8 { None = 0, GLSLSource, SPIRV };
enum class ShaderStage : Eng::U8 { None = 0, Vertex, Fragment, Compute };

struct ShaderDesc {
  std::span<const std::byte> source;
  ShaderFormat format = ShaderFormat::None;
  ShaderStage stage = ShaderStage::None;
};



enum class TextureUsage : Eng::U32 {
  None = 0,
  ShaderResource,
  RenderTarget,
  DepthStencil
};

enum class TextureFormat : Eng::U32 {
  R8,
  RG8,
  RGBA8,
  SRGBA8,
  RGBA16F,
  RGBA32F,
  Depth24Stencil8
};

struct TextureDesc {
  Eng::U32 width = 0;
  Eng::U32 height = 0;
  Eng::U32 depth = 1;
  Eng::U32 mipLevels = 1;
  TextureFormat format = TextureFormat::RGBA8;
  TextureUsage usage = TextureUsage::ShaderResource;
};
 


struct TextureSource {
  const void* data = nullptr;
  Eng::U32 width = 0;
  Eng::U32 height = 0;
  Eng::U32 depth = 1;
  TextureFormat format = TextureFormat::RGBA8;
  Eng::U32 rowPitch = 0;
};  


struct MeshDesc {
  std::span<const std::byte> vertices;
  std::span<const Eng::U32> indices;
  std::vector<Atr::Layout::Attribute> attributes;
  Eng::U32 stride = 0;
};



enum class BufferUsage : Eng::U32 {
  None = 0,
  Vertex = 1u << 0,
  Index = 1u << 1,
  Indirect = 1u << 2,     // draw / dispatch arguments
  Constant = 1u << 3,     // uniform block (UBO / VkUniformBuffer)
  ShaderRead = 1u << 4,   // read-only storage (SSBO / structured buffer)
  ShaderWrite = 1u << 5,  // read-write storage
  CopySrc = 1u << 6,
  CopyDst = 1u << 7,
};

enum class MemoryType : uint8_t {
  DeviceLocal,  // GPU-preferred, CPU cannot map
  Upload,       // CPU writes sequentially, GPU reads; persistently mapped
  Readback,     // GPU writes, CPU reads; persistently mapped
};

struct BufferDesc {
  uint64_t size{0};
  BufferUsage usage{BufferUsage::None};
  MemoryType memory{MemoryType::DeviceLocal};
  Eng::U32 structStride{0};
  const char* debugName{nullptr};
};

