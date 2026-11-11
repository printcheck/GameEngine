#pragma once
#include <cstdint>
#include <vector>


enum class VertexFormat {
  Float,
  Float2,
  Float3,
  Float4,

  UInt,
  UInt2,
  UInt3,
  UInt4
};

struct VertexAttribute {
  uint32_t location;
  VertexFormat format;
  uint32_t offset;
};

struct VertexLayout {
  uint32_t stride;

  std::vector<VertexAttribute> attributes;
};
