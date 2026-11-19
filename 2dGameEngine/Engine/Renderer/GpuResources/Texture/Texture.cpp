#include <glad/glad.h>
#include "texture.h"

#include <algorithm>
#include <cstdio>
#include <utility>


static inline GLenum ToGl(TextureFormat format) {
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

static inline GLenum ToGlUploadFormat(TextureFormat format) {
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

static inline GLenum ToGlUploadType(TextureFormat format) {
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

static inline bool IsDepthFormat(TextureFormat format) {
  return format == TextureFormat::Depth24Stencil8;
}

// Number of mip levels in a full chain: floor(log2(maxDim)) + 1.
static inline uint32_t MaxMipLevels(uint32_t w, uint32_t h, uint32_t d) {
  uint32_t m = std::max({w, h, d});
  uint32_t levels = 1;
  while (m > 1) {
    m >>= 1;
    ++levels;
  }
  return levels;
}



std::optional<Texture> Texture::Create(const TextureDesc& desc,
                                       const TextureSource* src) {
  std::printf("Creating Texture\n");
  if (desc.width == 0 || desc.height == 0 || desc.depth == 0) {
    std::fprintf(stderr, "Texture::Create: zero-sized dimension\n");
    return std::nullopt;
  }

  const GLenum internalFormat = ToGl(desc.format);
  if (internalFormat == GL_NONE) {
    std::fprintf(stderr, "Texture::Create: unsupported TextureFormat\n");
    return std::nullopt;
  }

  
  if (src != nullptr) {
    if (desc.width != src->width || desc.height != src->height ||
        desc.depth != src->depth || desc.format != src->format) {
      std::fprintf(stderr, "Texture::Create: desc and source mismatch\n");
      return std::nullopt;
    }
    if (src->data == nullptr) {
      std::fprintf(stderr, "Texture::Create: source has null data\n");
      return std::nullopt;
    }
  }
    if (IsDepthFormat(desc.format)) {
      std::fprintf(stderr,
                   "Texture::Create: depth formats cannot be uploaded\n");
      return std::nullopt;
    }
  

  // Clamp mip count to [1, full chain].
  const uint32_t maxLevels =
      MaxMipLevels(desc.width, desc.height, desc.depth > 1 ? desc.depth : 1);
  const uint32_t levels = std::clamp(desc.mipLevels, 1u, maxLevels);

  const bool is3D = desc.depth > 1;

  Texture T;
  T.m_desc = desc;
 GLenum target =   is3D ? GL_TEXTURE_3D : GL_TEXTURE_2D;

  // --- 1. Create the name (DSA binds the target at creation time) ---------
  glCreateTextures(target,1,&T.m_id);
  if (T.m_id == 0) {
    std::fprintf(stderr, "Texture::Create: glCreateTextures failed\n");
    return std::nullopt;
  }

  // --- 2. Allocate immutable storage --------------------------------------
  if (is3D) {
    glTextureStorage3D(T.m_id, static_cast<GLsizei>(levels), internalFormat,
                       static_cast<GLsizei>(desc.width),
                       static_cast<GLsizei>(desc.height),
                       static_cast<GLsizei>(desc.depth));
  } else {
    glTextureStorage2D(T.m_id, static_cast<GLsizei>(levels), internalFormat,
                       static_cast<GLsizei>(desc.width),
                       static_cast<GLsizei>(desc.height));
  }

  // --- 3. Upload pixels into level 0 --------------------------------------
  if (src != nullptr) {
    // Rows of R8/RG8 data with odd widths are not 4-byte aligned, and the
    // default unpack alignment is 4. Force tight packing, then restore.
    GLint prevAlignment = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlignment);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    const GLenum upFormat = ToGlUploadFormat(desc.format);
    const GLenum upType = ToGlUploadType(desc.format);

    if (is3D) {
      glTextureSubImage3D(T.m_id, 0, 0, 0, 0, static_cast<GLsizei>(desc.width),
                          static_cast<GLsizei>(desc.height),
                          static_cast<GLsizei>(desc.depth), upFormat, upType,
                          src->data);
    } else {
      glTextureSubImage2D(T.m_id, 0, 0, 0, static_cast<GLsizei>(desc.width),
                          static_cast<GLsizei>(desc.height), upFormat, upType,
                          src->data);
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlignment);
  }

  // --- 4. Sampler state and mips ------------------------------------------
  // The default min filter is NEAREST_MIPMAP_LINEAR. With only level 0
  // populated that makes the texture incomplete (samples as black), so the
  // filter must match whether we actually have mips.
  const bool depthFormat = IsDepthFormat(desc.format);
  const GLint magFilter = depthFormat ? GL_NEAREST : GL_LINEAR;
  GLint minFilter = magFilter;
  if (levels > 1 && src != nullptr) {
    minFilter = GL_LINEAR_MIPMAP_LINEAR;
  }

  glTextureParameteri(T.m_id, GL_TEXTURE_MIN_FILTER, minFilter);
  glTextureParameteri(T.m_id, GL_TEXTURE_MAG_FILTER, magFilter);
  glTextureParameteri(T.m_id, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTextureParameteri(T.m_id, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  if (is3D) {
    glTextureParameteri(T.m_id, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
  }

  // Only generate mips if there is data to downsample.
  if (levels > 1 && src != nullptr) {
    glGenerateTextureMipmap(T.m_id);
  } else if (levels > 1) {
    // Storage has mips but they are empty (e.g. render target). Restrict
    // sampling to level 0 so the texture stays complete.
    minFilter = magFilter;
    glTextureParameteri(T.m_id, GL_TEXTURE_MIN_FILTER, minFilter);
  }

  if (glGetError() != GL_NO_ERROR) {
    std::fprintf(stderr, "Texture::Create: GL error during creation\n");
    return std::nullopt;  // T's destructor deletes the half-built texture.
  }

  return T;
}

Texture::~Texture() { Reset(); }

Texture::Texture(Texture&& other) noexcept
    : m_id(std::exchange(other.m_id, 0)),m_desc(other.m_desc) {}

Texture& Texture::operator=(Texture&& other) noexcept {
  if (this != &other) {
    Reset();
    m_id = std::exchange(other.m_id, 0);
    m_desc = other.m_desc;
  }
  return *this;
}

void Texture::Reset() {
  if (this->m_id != 0) {
    glDeleteTextures(1, &m_id);
    m_id = 0;
  }
}