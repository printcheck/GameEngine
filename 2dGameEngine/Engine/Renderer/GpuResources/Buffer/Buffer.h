#pragma once
#include<cstdio>
#include<cstdint>
#include<vector>
#include"BufferDesc.h"
 
   
class Buffer {
  public:
    Buffer() = default;
    ~Buffer();
   
    void Create(const BufferDesc& description, const void* data = nullptr);
    void Destroy();
    void Upload(const void* data);

  private:  
    uint32_t m_id = 0;
    std::size_t m_size = 0;
    const BufferDesc m_descrption;
 };

 
        
/*
#include <cassert>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace Renderer {
enum class BufferUsage : uint32_t {
  None = 0,
  Vertex = 1 << 0,
  Index = 1 << 1,
  Uniform = 1 << 2,
  Storage = 1 << 3,
  TransferSrc = 1 << 4,
  TransferDst = 1 << 5
};

[[nodiscard]]
constexpr BufferUsage operator|(BufferUsage left, BufferUsage right) noexcept {
  return static_cast<BufferUsage>(static_cast<uint32_t>(left) |
                                  static_cast<uint32_t>(right));
}

[[nodiscard]]
constexpr BufferUsage operator&(BufferUsage left, BufferUsage right) noexcept {
  return static_cast<BufferUsage>(static_cast<uint32_t>(left) &
                                  static_cast<uint32_t>(right));
}

constexpr BufferUsage& operator|=(BufferUsage& left,
                                  BufferUsage right) noexcept {
  left = left | right;
  return left;
}

[[nodiscard]]
constexpr bool HasFlag(BufferUsage value, BufferUsage flag) noexcept {
  return (value & flag) != BufferUsage::None;
}

enum class MemoryUsage : uint8_t { GPUOnly, CPUToGPU, GPUToCPU };

struct BufferDesc {
  std::size_t size = 0;

  BufferUsage usage = BufferUsage::None;
  MemoryUsage memoryUsage = MemoryUsage::GPUOnly;

  const void* initialData = nullptr;
  const char* debugName = nullptr;
};

template <typename T>
concept BufferElement =
    std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>;

class Buffer {
 public:
  Buffer() = default;

  explicit Buffer(const BufferDesc& desc) { Create(desc); }

  ~Buffer() { Destroy(); }

  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;

  Buffer(Buffer&& other) noexcept { MoveFrom(other); }

  Buffer& operator=(Buffer&& other) noexcept {
    if (this == &other) {
      return *this;
    }

    Destroy();
    MoveFrom(other);

    return *this;
  }

  void Create(const BufferDesc& desc);

  void Destroy() noexcept;

  void UploadBytes(const void* data, std::size_t byteSize,
                   std::size_t byteOffset = 0);

  template <BufferElement T>
  void Upload(std::span<const T> data, std::size_t elementOffset = 0) {
    const std::size_t byteOffset = elementOffset * sizeof(T);

    UploadBytes(data.data(), data.size_bytes(), byteOffset);
  }

  template <BufferElement T>
  void Upload(const T& value, std::size_t byteOffset = 0) {
    UploadBytes(&value, sizeof(T), byteOffset);
  }

  template <BufferElement T, std::size_t Size>
  void Upload(const T (&data)[Size], std::size_t elementOffset = 0) {
    Upload(std::span<const T>{data, Size}, elementOffset);
  }

  [[nodiscard]]
  bool IsValid() const noexcept {
    return m_nativeHandle != 0;
  }

  [[nodiscard]]
  std::size_t GetSize() const noexcept {
    return m_size;
  }

  [[nodiscard]]
  BufferUsage GetUsage() const noexcept {
    return m_usage;
  }

  [[nodiscard]]
  MemoryUsage GetMemoryUsage() const noexcept {
    return m_memoryUsage;
  }

  [[nodiscard]]
  uint32_t GetNativeHandle() const noexcept {
    return m_nativeHandle;
  }

 private:
  void MoveFrom(Buffer& other) noexcept {
    m_nativeHandle = other.m_nativeHandle;
    m_size = other.m_size;
    m_usage = other.m_usage;
    m_memoryUsage = other.m_memoryUsage;

    other.m_nativeHandle = 0;
    other.m_size = 0;
    other.m_usage = BufferUsage::None;
    other.m_memoryUsage = MemoryUsage::GPUOnly;
  }

 private:
  uint32_t m_nativeHandle = 0;

  std::size_t m_size = 0;

  BufferUsage m_usage = BufferUsage::None;
  MemoryUsage m_memoryUsage = MemoryUsage::GPUOnly;
};
} */