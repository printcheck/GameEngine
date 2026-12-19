#include <glad/glad.h>
#include <algorithm>
#include <cstdio>
#include <utility>

#include "GLTexture.h"

namespace  {
GLenum ToGL(TextureFormat format) {
  switch (format) {
    case TextureFormat::R8:
      return GL_R8;
    case TextureFormat::RG8:
      return GL_RG8;
    case TextureFormat::RGBA8:
      return GL_RGBA8;
    case TextureFormat::SRGBA8:
      return GL_SRGB8_ALPHA8;
    case TextureFormat::RGBA16F:
      return GL_RGBA16F;
    case TextureFormat::RGBA32F:
      return GL_RGBA32F;
    case TextureFormat::Depth24Stencil8:
      return GL_DEPTH24_STENCIL8;
  }
  return GL_NONE;
}

GLenum ToGLUploadFormat(TextureFormat format) {
  switch (format) {
    case TextureFormat::R8:
      return GL_RED;
    case TextureFormat::RG8:
      return GL_RG;
    case TextureFormat::RGBA8:
    case TextureFormat::SRGBA8:
    case TextureFormat::RGBA16F:
    case TextureFormat::RGBA32F:
      return GL_RGBA;
    case TextureFormat::Depth24Stencil8:
      return GL_DEPTH_STENCIL;
  }
  return GL_NONE;
}

GLenum ToGLUploadType(TextureFormat format) {
  switch (format) {
    case TextureFormat::R8:
    case TextureFormat::RG8:
    case TextureFormat::RGBA8:
    case TextureFormat::SRGBA8:
      return GL_UNSIGNED_BYTE;
    case TextureFormat::RGBA16F:
      return GL_HALF_FLOAT;
    case TextureFormat::RGBA32F:
      return GL_FLOAT;
    case TextureFormat::Depth24Stencil8:
      return GL_UNSIGNED_INT_24_8;
  }
  return GL_NONE;
}

bool IsDepthFormat(TextureFormat format) {
  return format == TextureFormat::Depth24Stencil8;
}

Eng::U32 MaxMipLevels(Eng::U32 w, Eng::U32 h, Eng::U32 d) {
  Eng::U32 m = std::max({w, h, d});
  Eng::U32 levels = 1;
  while (m > 1) {
    m >>= 1;
    ++levels;
  }
  return levels;
};
}  // namespace

std::optional<GLTexture> GLTexture::Create(const TextureDesc& desc,
										   const TextureSource* source) {
  if (desc.width == 0 || desc.height == 0 || desc.depth == 0) return std::nullopt;

  if (source != nullptr) {
	if (desc.width != source->width || desc.height != source->height ||
		desc.depth != source->depth || desc.format != source->format ||
		source->data == nullptr) {
	  return std::nullopt;
	}
	if (IsDepthFormat(desc.format)) return std::nullopt;
  }

  const GLenum internalFormat = ToGL(desc.format);
  if (internalFormat == GL_NONE) return std::nullopt;

  const Eng::U32 maxLevels =
	  MaxMipLevels(desc.width, desc.height, desc.depth > 1 ? desc.depth : 1);
  const Eng::U32 levels = std::clamp(desc.mipLevels, 1u, maxLevels);
  const bool is3D = desc.depth > 1;

  GLTexture texture;
  texture.m_desc = desc;

  glCreateTextures(is3D ? GL_TEXTURE_3D : GL_TEXTURE_2D,
				   1, &texture.m_GLTextureID);
  if (texture.m_GLTextureID == 0) return std::nullopt;

  if (is3D) {
	glTextureStorage3D(texture.m_GLTextureID, static_cast<GLsizei>(levels),
					   internalFormat, static_cast<GLsizei>(desc.width),
					   static_cast<GLsizei>(desc.height),
					   static_cast<GLsizei>(desc.depth));
  } else {
	glTextureStorage2D(texture.m_GLTextureID, static_cast<GLsizei>(levels),
					   internalFormat, static_cast<GLsizei>(desc.width),
					   static_cast<GLsizei>(desc.height));
  }

  if (source != nullptr) {
	GLint previousAlignment = 4;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

	const GLenum uploadFormat = ToGLUploadFormat(desc.format);
	const GLenum uploadType = ToGLUploadType(desc.format);

	if (is3D) {
	  glTextureSubImage3D(texture.m_GLTextureID, 0, 0, 0, 0,
						  static_cast<GLsizei>(desc.width),
						  static_cast<GLsizei>(desc.height),
						  static_cast<GLsizei>(desc.depth),
						  uploadFormat, uploadType, source->data);
	} else {
	  glTextureSubImage2D(texture.m_GLTextureID, 0, 0, 0,
						  static_cast<GLsizei>(desc.width),
						  static_cast<GLsizei>(desc.height),
						  uploadFormat, uploadType, source->data);
	}

	glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
  }

  const bool depthFormat = IsDepthFormat(desc.format);
  const GLint magFilter = depthFormat ? GL_NEAREST : GL_LINEAR;
  GLint minFilter = magFilter;
  if (levels > 1 && source != nullptr) minFilter = GL_LINEAR_MIPMAP_LINEAR;

  glTextureParameteri(texture.m_GLTextureID, GL_TEXTURE_MIN_FILTER, minFilter);
  glTextureParameteri(texture.m_GLTextureID, GL_TEXTURE_MAG_FILTER, magFilter);
  glTextureParameteri(texture.m_GLTextureID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTextureParameteri(texture.m_GLTextureID, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  if (is3D) glTextureParameteri(texture.m_GLTextureID, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

  if (levels > 1 && source != nullptr)
	glGenerateTextureMipmap(texture.m_GLTextureID);

  if (glGetError() != GL_NO_ERROR) {
	texture.Release();
	return std::nullopt;
  }

  return texture;
}

GLTexture::~GLTexture() { Release(); }

GLTexture::GLTexture(GLTexture&& other) noexcept
	: m_desc(other.m_desc),
	  m_GLTextureID(std::exchange(other.m_GLTextureID, 0)) {}

GLTexture& GLTexture::operator=(GLTexture&& other) noexcept {
  if (this != &other) {
	Release();
	m_desc = other.m_desc;
	m_GLTextureID = std::exchange(other.m_GLTextureID, 0);
  }
  return *this;
}

Eng::U32 GLTexture::GetId() const { return m_GLTextureID; }
Eng::U32 GLTexture::id() const { return m_GLTextureID; }
TextureDesc GLTexture::desc() const { return m_desc; }

void GLTexture::Bind() const {
  if (m_GLTextureID == 0) return;
  glBindTexture(m_desc.depth > 1 ? GL_TEXTURE_3D : GL_TEXTURE_2D,
                m_GLTextureID);
}

void GLTexture::Unbind() const {
  glBindTexture(m_desc.depth > 1 ? GL_TEXTURE_3D : GL_TEXTURE_2D, 0);
}

void GLTexture::Upload(const TextureSource& src,
					   Eng::U32 x, Eng::U32 y, Eng::U32 level) {
  if (m_GLTextureID == 0 || src.data == nullptr || IsDepthFormat(m_desc.format)) return;

  const GLenum uploadFormat = ToGLUploadFormat(m_desc.format);
  const GLenum uploadType = ToGLUploadType(m_desc.format);

  if (m_desc.depth > 1) {
	glTextureSubImage3D(m_GLTextureID, static_cast<GLint>(level),
						static_cast<GLint>(x), static_cast<GLint>(y), 0,
						static_cast<GLsizei>(src.width),
						static_cast<GLsizei>(src.height),
						static_cast<GLsizei>(src.depth),
						uploadFormat, uploadType, src.data);
  } else {
	glTextureSubImage2D(m_GLTextureID, static_cast<GLint>(level),
						static_cast<GLint>(x), static_cast<GLint>(y),
						static_cast<GLsizei>(src.width),
						static_cast<GLsizei>(src.height),
						uploadFormat, uploadType, src.data);
  }
}

void GLTexture::GenerateMips() {
  if (m_GLTextureID != 0) glGenerateTextureMipmap(m_GLTextureID);
}

void GLTexture::Release() {
  if (m_GLTextureID != 0) {
	glDeleteTextures(1, &m_GLTextureID);
	m_GLTextureID = 0;
  }
}
