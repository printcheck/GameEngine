#pragma once
#include"utilities/EngTypes.h"
#include"Assets/AssetBase.h"



template <>
struct std::hash<AssetID> {
  size_t operator()(AssetID id) const noexcept {
    return std::hash<uint64_t>{}(id.bits);
  }
};

