#pragma once 
#include<cstdint>
#include<cstdio>
#include<optional>
enum class TextureUsage : uint32_t {

};

enum class TextureFormat {
  R8,
  RG8,
  RGBA8,
  SRGBA8,
  RGBA16F,
  RGBA32F,
  Depth24Stencil8
};

struct TextureDesc {
  

  uint32_t width;
  uint32_t height;
  uint32_t depth;

  uint32_t mipLevels;
  uint32_t arrayLayers;
  TextureFormat format;

   TextureUsage usage;  
 
};





struct TextureSource {
 const void* data = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t depth = 1;
  TextureFormat format;
  uint64_t size = 0;
};



class Texture {
   using Tag = uint32_t;
 public:
  static std::optional<Texture> Create(const TextureDesc& desc,
                        const TextureSource* src = nullptr);
  Texture() = default; 
  Texture(Texture&&) noexcept;  // steals the id, zeroes the source
  Texture& operator=(Texture&&) noexcept;
  Texture(const Texture&) = delete;
  Texture& operator=(const Texture&) = delete;
  ~Texture();  // glDeleteTextures if id != 0

  uint32_t id;
  TextureDesc desc() const { return m_desc; }

  void Upload(const TextureSource& src, uint32_t x = 0, uint32_t y = 0,
              uint32_t level = 0);
  void GenerateMips();

 private:
  void Reset();
     TextureDesc m_desc;
  uint32_t m_id;
};
