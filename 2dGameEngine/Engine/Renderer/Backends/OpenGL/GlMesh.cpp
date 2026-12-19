    #include <glad/glad.h>
#include <cassert>
#include <memory>
#include <span>

#include "GlMesh.h"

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

  assert(false && " VertexFormat");
  return 0;
}

bool IsIntegerFormat(Atr::Layout::VertexFormat format) {
  switch (format) {
    case Atr::Layout::VertexFormat::UInt:
    case Atr::Layout::VertexFormat::UInt2:
    case Atr::Layout::VertexFormat::UInt3:
    case Atr::Layout::VertexFormat::UInt4:
      return true;
    case Atr::Layout::VertexFormat::Float:
    case Atr::Layout::VertexFormat::Float2:
    case Atr::Layout::VertexFormat::Float3:
    case Atr::Layout::VertexFormat::Float4:
      return false;
  }

  assert(false && "Invalid Atr::Layout:: VertexFormat");
  return false;
}}  // namespace
}  // namespace Eng

std::optional<GLMesh> GLMesh::Create(const MeshDesc& desc) {
  assert(!desc.vertices.empty());
  assert(!desc.attributes.empty());
  assert(desc.stride > 0);
  assert(desc.vertices.size() % desc.stride == 0);

  std::unique_ptr<GLMesh> mesh(new GLMesh());
  //Vao
  glGenVertexArrays(1, &mesh->m_vao);
  glBindVertexArray(mesh->m_vao);
  //Vbo
  glGenBuffers(1, &mesh->m_vbo);
  glBindBuffer(GL_ARRAY_BUFFER, mesh->m_vbo);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(desc.vertices.size()),
               desc.vertices.data(),
               GL_STATIC_DRAW);

  for (std::size_t i = 0; i < desc.attributes.size(); ++i) {
    const Atr::Layout::Attribute& attribute = desc.attributes[i];

    glEnableVertexAttribArray(attribute.slot);

    const void* offset = reinterpret_cast<const void*>(
        static_cast<std::uintptr_t>(attribute.offset));

    if (Eng::IsIntegerFormat(attribute.format)) {
      glVertexAttribIPointer(attribute.slot, Eng::ComponentCount(attribute.format),
                             GL_UNSIGNED_INT,
                             static_cast<GLsizei>(desc.stride),
                             offset);
    } else {
      glVertexAttribPointer(attribute.slot,
                            Eng::ComponentCount(attribute.format),
                            GL_FLOAT,
                            GL_FALSE,
                            static_cast<GLsizei>(desc.stride),
                            offset);
    }
  }

  mesh->m_vertexCount =
      static_cast<Eng::U32>(desc.vertices.size() / desc.stride);
  mesh->m_indexCount = 0;

  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);

  if (glGetError() != GL_NO_ERROR) {
    mesh->Release();
    return std::nullopt;
  }

  return std::optional<GLMesh>{std::move(*mesh)};
}

GLMesh::GLMesh(GLMesh&& other) noexcept
    : m_vao(other.m_vao),
      m_vbo(other.m_vbo),
      m_ebo(other.m_ebo),
      m_vertexCount(other.m_vertexCount),
      m_indexCount(other.m_indexCount) {
  other.m_vao = 0;
  other.m_vbo = 0;
  other.m_ebo = 0;
  other.m_vertexCount = 0;
  other.m_indexCount = 0;
}

GLMesh& GLMesh::operator=(GLMesh&& other) noexcept {
  if (this != &other) {
    Release();
    m_vao = other.m_vao;
    m_vbo = other.m_vbo;
    m_ebo = other.m_ebo;
    m_vertexCount = other.m_vertexCount;
    m_indexCount = other.m_indexCount;
    other.m_vao = 0;
    other.m_vbo = 0;
    other.m_ebo = 0;
    other.m_vertexCount = 0;
    other.m_indexCount = 0;
  }
  return *this;
}

GLMesh::~GLMesh() {
  Release();
}

void GLMesh::Bind() const {
  if (m_vao != 0) glBindVertexArray(m_vao);
}

void GLMesh::Unbind() const {
  glBindVertexArray(0);
}

void GLMesh::Draw() const {
  if (m_vao == 0 || m_vertexCount == 0) return;

  Bind();
  glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_vertexCount));
}

void GLMesh::Release() {
  if (m_ebo != 0) {
    glDeleteBuffers(1, &m_ebo);
    m_ebo = 0;
  }

  if (m_vbo != 0) {
    glDeleteBuffers(1, &m_vbo);
    m_vbo = 0;
  }

  if (m_vao != 0) {
    glDeleteVertexArrays(1, &m_vao);
    m_vao = 0;
  }

  m_vertexCount = 0;
  m_indexCount = 0;
}

Eng::U32 GLMesh::GetId() const { return m_vao; }

Eng::U32 GLMesh::GetVertexCount() const {
  return m_vertexCount;
}

Eng::U32 GLMesh::GetIndexCount() const {
  return m_indexCount;
}
