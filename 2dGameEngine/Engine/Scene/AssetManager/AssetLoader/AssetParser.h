#pragma once
struct GLBImportSettings {
  bool importMeshes = true;
  bool importMaterials = true;
  bool importTextures = true;
  bool importSkeleton = true;
  bool importAnimations = true;

  bool generateTangents = false;
  bool generateBounds = true;
  bool mergePrimitives = false;
  bool flipTexcoordV = false;

  float scale = 1.0f;
};


struct SourceFingerprint {
  std::uint64_t fileSize = 0;
  std::uint64_t contentHash = 0;
};