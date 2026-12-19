#pragma once
#include <memory>
#include <optional>

#include "Engine/Renderer/DeviceAssets/Mesh/Mesh.h"
#include "Engine/AssetDescriptions.h"
#include "utilities/EngTypes.h"

class GLMesh{
 public:
  static std::optional<GLMesh> Create(const MeshDesc& desc);

  ~GLMesh();
  GLMesh(GLMesh&&) noexcept;
  GLMesh& operator=(GLMesh&&) noexcept;
  GLMesh(const GLMesh&) = delete;
  GLMesh& operator=(const GLMesh&) = delete;

  void Bind() const;
  void Unbind() const;
  void Draw() const;
  void Release();
  Eng::U32 GetId() const;
  Eng::U32 GetVertexCount() const;
  Eng::U32 GetIndexCount() const;

 private:
  GLMesh() = default;

  Eng::U32 m_vao{0};
  Eng::U32 m_vbo{0};
  Eng::U32 m_ebo{0};
  Eng::U32 m_vertexCount{0};
  Eng::U32 m_indexCount{0};
};
