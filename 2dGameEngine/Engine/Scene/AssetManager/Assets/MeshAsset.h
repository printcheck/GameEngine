#pragma once
#include<cstdint>
#include<cstdio>
#include<cstddef>
#include<span>
#include<vector>
#include"utilities/EngTypes.h"
#include<Renderer/DeviceAssets/VertexAttribute/Vertexdesc.h>
#include<Renderer/DeviceAssets/VertexAttribute/AttributeDescriptionSets.h>
#include"AssetBase.h"
#include"AssetDescriptions.h"


class MeshAsset : public AssetBase
{
 public:
  MeshAsset(AssetType type, AssetID id, const std::string path, const std::string metadata,
            const std::vector<float>& vertices, const std::vector<Eng::U32>& indices,
            const std::vector<Atr::Layout::VertexAttribute>& attributes)
      : AssetBase(type, id, path, metadata), 
        Vertices(vertices), 
        indices(indices), 
        Attributes(attributes) {}

  ~MeshAsset() override = default;

  const std::vector<float> Vertices;
  const std::vector<Eng::U32> indices;
  const std::vector<Atr::Layout::VertexAttribute> Attributes;

  Eng::U32 GetVertexCount() const { return static_cast<Eng::U32>(Vertices.size()); }
  Eng::U32 GetIndexCount() const { return static_cast<Eng::U32>(indices.size()); }
  Eng::U32 GetAttributeCount() const { return static_cast<Eng::U32>(Attributes.size()); }

  MeshDesc ToMeshDesc() const {
    Eng::U32 stride = 0;
    for (const Atr::Layout::VertexAttribute& attribute : Attributes) {
      stride += Eng::FormatSize(attribute.format);
    }

    const std::byte* vertexBytes = Vertices.empty()
        ? nullptr
        : reinterpret_cast<const std::byte*>(Vertices.data());

    return {
        std::span<const std::byte>(vertexBytes,
                                   Vertices.size() * sizeof(float)),
        std::span<const Eng::U32>(indices.data(), indices.size()),
        std::span<const Atr::Layout::Attribute>(Attributes.data(), Attributes.size()),
        stride
    };
  }

 private:
  MeshAsset(const MeshAsset&) = delete;
  MeshAsset& operator=(const MeshAsset&) = delete;
};