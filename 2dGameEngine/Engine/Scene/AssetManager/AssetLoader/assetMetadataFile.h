#pragma once


#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
#include"../Assets/AssetBase.h"
#include"AssetParser.h"




struct SubassetMetadata {
  std::string stableKey;
  AssetID id;
  AssetType type = AssetType::Unknown;
};

struct AssetMetadata {
  std::uint32_t metaVersion = 1;
  AssetID id;
  AssetType type = AssetType::Unknown;
  std::filesystem::path sourcePath;
  std::string importerName;
  SourceFingerprint source;
  GLBImportSettings settings;
  std::vector<SubassetMetadata> subassets;
};

class MetaFile {
 public:
  static bool Exists(const std::filesystem::path& sourcePath);
  static AssetMetadata Load(const std::filesystem::path& sourcePath);
  static void Save(const AssetMetadata& metadata);

 private:
  static std::filesystem::path GetMetaPath
                           (const std::filesystem::path& sourcePath);
};