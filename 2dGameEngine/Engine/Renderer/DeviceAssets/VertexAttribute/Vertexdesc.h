#pragma once
#include <cstdint>
#include <vector>
#include<cstddef>
#include<type_traits>
  #include <span>
#include <utility>
#include <vector>
#include <cstdio>
#include "Core/Math.hpp"
#include"utilities/EngTypes.h"
 
namespace Atr
{
inline constexpr Eng::U32 Position = 0;
inline constexpr Eng::U32 Normal = 1;
inline constexpr Eng::U32 Color = 2;
inline constexpr Eng::U32 UV = 3;
 namespace Layout {
enum class VertexFormat {

  Float,
  Float2,
  Float3,
  Float4,

  UInt,
  UInt2,
  UInt3,
  UInt4,

  Int,
  Int2,
  Int3,
  Int4
};

constexpr VertexFormat Position{VertexFormat::Float3};
constexpr VertexFormat Normal{VertexFormat::Float3};
constexpr VertexFormat Color{VertexFormat::Float4};
constexpr VertexFormat UV{VertexFormat::Float2};

constexpr Eng::U32 FormatSize(VertexFormat f) {
  switch (f) {
    case VertexFormat::Float:
    case VertexFormat::UInt:
    case VertexFormat::Int:
      return 4;

    case VertexFormat::Float2:
    case VertexFormat::UInt2:
    case VertexFormat::Int2:
      return 8;

    case VertexFormat::Float3:
    case VertexFormat::UInt3:
    case VertexFormat::Int3:
      return 12;
    case VertexFormat::Float4:
    case VertexFormat::UInt4:
    case VertexFormat::Int4:
      return 16;
  }
  return 0;
};

struct Attribute {
  const Eng::U32 slot;
  VertexFormat format;
  Eng::U32 offset;
};
}
class VertexLayout {
 public:
  VertexLayout(std::vector<Atr::Layout::Attribute> attributes)
      : m_attributes(std::move(attributes)) {
    Eng::U32 offset = 0;

    for (auto& attribute : m_attributes) {
      attribute.offset = offset;
      offset += FormatSize(attribute.format);
    }

    m_stride = offset;
  }

  [[nodiscard]]
  Eng::U32 GetStride() const {
    return m_stride;
  }

  [[nodiscard]]
   std::vector<Atr::Layout::Attribute> GetAttributes() const {
    return m_attributes;
  }

 private:
  std::vector<Atr::Layout::Attribute> m_attributes;
  Eng::U32 m_stride = 0;
};
} 