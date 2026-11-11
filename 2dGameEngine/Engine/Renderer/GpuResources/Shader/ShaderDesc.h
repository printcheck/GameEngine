#include<cstdint>
#include<span>
#include<string>  
#include<filesystem>
#include<algorithm>
#include<cctype>



enum class ShaderStage : uint8_t {None = 0, Vertex, Fragment, Compute };
enum class ShaderFormat : uint8_t { GLSLSource, SPIRV };

struct ShaderDesc {
  ShaderStage stage;
  ShaderFormat format;
  std::span<const std::byte> source;  // source text or SPIR-V; backend copies/consumes during Create
  const char* entryPoint = "main";
  const char* debugName = nullptr;
};

struct ShaderSource
{
  std::string text;
  ShaderStage stage;

  ShaderDesc description() const
  {
    ShaderDesc d;
    d.stage = stage;
    d.format = ShaderFormat::GLSLSource;
    d.source = std::as_bytes(std::span(text));
      return d;
  }

  inline ShaderStage StageFromPath(const std::filesystem::path& file) {
    std::string ext = file.extension().string();  // ".vert"
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    if (ext == ".vert") return ShaderStage::Vertex;
    if (ext == ".frag") return ShaderStage::Fragment;
    if (ext == ".comp") return ShaderStage::Compute;
    return ShaderStage::None; 
  }

};