#pragma once
#include<cstdint>

enum class BufferUsage : uint32_t {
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
  uint64_t size = 0;
  BufferUsage usage = BufferUsage::None;  // None = validation error
  MemoryType memory = MemoryType::DeviceLocal;
  uint32_t structStride = 0;  // 0 = raw bytes
  const char* debugName =
      nullptr;  // copied by the backend (glObjectLabel / VK debug utils)
};