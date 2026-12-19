#include<glad/glad.h>
#include<memory>
#include "GlBuffer.h"
#include "AssetDescriptions.h"

		  

namespace {
GLenum BufferType(BufferUsage usage) {
  switch (usage) {
    case BufferUsage::None:
      return 0;

    case BufferUsage::Vertex:
      return GL_ARRAY_BUFFER;

    case BufferUsage::Index:
      return GL_ELEMENT_ARRAY_BUFFER;

    case BufferUsage::Indirect:
      return GL_DRAW_INDIRECT_BUFFER;

    case BufferUsage::Constant:
      return GL_UNIFORM_BUFFER;

    case BufferUsage::ShaderRead:
    case BufferUsage::ShaderWrite:
    return GL_SHADER_STORAGE_BUFFER;
  
    case BufferUsage::CopySrc:
    case BufferUsage::CopyDst:
      break;
  }

  return 0;
}
}  // namespace
GlBuffer GlBuffer::Create(const BufferDesc& desc) {
  GLenum target = BufferType(desc.usage);
  if (target == 0 || desc.size == 0) return GlBuffer{};

  GlBuffer buffer;
  buffer.m_target = target;
  buffer.m_size = static_cast<Eng::U32>(desc.size);

  glCreateBuffers(1, &buffer.m_id);
  if (buffer.m_id == 0) return GlBuffer{};

  glNamedBufferData(buffer.m_id,
                    static_cast<GLsizeiptr>(desc.size),
                    nullptr,
                    GL_DYNAMIC_DRAW);
  if (glGetError() != GL_NO_ERROR) {
    buffer.Release();
  }

  return buffer;
}

GlBuffer::~GlBuffer() { Release(); }

void GlBuffer::Upload(const void* data) {
  if (m_id == 0 || data == nullptr || m_size == 0) return;
  glBindBuffer(m_target, m_id);
  glBufferSubData(m_target, 0, static_cast<GLsizeiptr>(m_size), data);
}

Eng::U32 GlBuffer::GetId() const { return m_id; }

void GlBuffer::Bind() const {
  if (m_target != 0 && m_id != 0) glBindBuffer(m_target, m_id);
}

void GlBuffer::Unbind() const {
  if (m_target != 0) glBindBuffer(m_target, 0);
}

void GlBuffer::Release() {
  if (m_id != 0) {
    glDeleteBuffers(1, &m_id);
    m_id = 0;
  }
}
