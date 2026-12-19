#pragma once

#include<string>
#include<filesystem>
#include<vector>
#include <cstdint>
#include <functional>
#include <compare>
#include"Utilities/EngTypes.h"
#include"Core/Math.hpp"


struct AssetID 
{
   uint64_t bits = 0;  
   constexpr bool IsValid() const { return bits != 0; }
   constexpr  bool operator == (const AssetID& a) { return bits == a.bits; }
   auto operator<=>(const AssetID& rhs) const { bits <=> rhs.bits; }
 };	  


enum class AssetType : std::uint8_t {
   Unknown,
   Model,
   Mesh,
   Material,
   Texture,
   Skeleton,
   Animation
 };


class AssetBase
{
 public:
  virtual ~AssetBase() = 0;
  AssetBase(AssetType type, AssetID id, const std::string path, const std::string metadata = "")
      : m_type(type), m_ID(id), m_path(path), m_metadata(metadata) {};
  AssetID GetId()  const { return m_ID; }
 

 private:
  std::string
      m_metadata;
  const std::string m_path; 
  AssetType m_type;
  Eng::U32 m_Refrences{0}; 
  std::vector<AssetID> m_Dependencies;
  AssetID m_ID;
};

        /*
enum class AsssetType : uint8_t
{
 Renderable = 0 >> 0,
 RenderableSub	= 1 >> 0,
 Audio = 1 >> 2,
 AudioSub = 1 >> 3
};

struct AssetHeader
{
uint32_t magic;
uint16_t formatVersion;
uint16_t type;
uint16_t flags;
uint16_t hardDepCount;
uint16_t softDepCount;
uint16_t reserved;
uint32_t depOffset;
uint32_t dataOffset;
uint32_t dataSize;
};
*/
// AssetID.h
