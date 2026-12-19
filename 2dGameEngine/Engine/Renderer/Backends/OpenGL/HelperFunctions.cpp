#pragma once
#include <glad/glad.h>
#include <cstdint>
#include <vector>

#include <Renderer/DeviceAssets/VertexAttribute/Vertexdesc.h>
#include <Renderer/DeviceAssets/VertexAttribute/AttributeDescriptionSets.h>
#include <Engine/AssetDescriptions.h>

namespace Eng {
namespace {

GLint ComponentCount(Atr::Layout::VertexFormat format) {
  switch (format) {
    case Atr::Layout::VertexFormat::Float:
    case Atr::Layout::VertexFormat::UInt:
    case Atr::Layout::VertexFormat::Int:
      return 1;

    case Atr::Layout::VertexFormat::Float2:
    case Atr::Layout::VertexFormat::UInt2:
    case Atr::Layout::VertexFormat::Int2:
      return 2;

    case Atr::Layout::VertexFormat::Float3:
    case Atr::Layout::VertexFormat::UInt3:
    case Atr::Layout::VertexFormat::Int3:
      return 3;

    case Atr::Layout::VertexFormat::Float4:
    case Atr::Layout::VertexFormat::UInt4:
    case Atr::Layout::VertexFormat::Int4:
      return 4;
  }

  return 0;
}

}  // namespace

U32 MakeVAO(const Atr::VertexLayout& layout) {
  GLuint vao = 0;
  glGenVertexArrays(1, &vao);
  glBindVertexArray(vao);

  const std::vector<Atr::Layout::Attribute> attributes = layout.GetAttributes();
  const GLsizei stride = static_cast<GLsizei>(layout.GetStride());

  for (const Atr::Layout::Attribute& attr : attributes) {
    glEnableVertexAttribArray(attr.slot);

    const void* offset = reinterpret_cast<const void*>(
        static_cast<std::uintptr_t>(attr.offset));

    glVertexAttribPointer(attr.slot,
                          ComponentCount(attr.format),
                          GL_FLOAT,
                          GL_FALSE,
                          stride,
                          offset);
  }

  glBindVertexArray(0);
  return vao;
}
}
