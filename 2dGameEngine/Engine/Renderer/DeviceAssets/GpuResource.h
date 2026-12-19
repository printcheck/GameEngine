#pragma once
#include "utilities/EngTypes.h"

class IGpuResource {
 public:
  virtual ~IGpuResource() = default;

  virtual Eng::U32 GetId() const = 0;
  virtual void Bind() const = 0;
  virtual void Unbind() const = 0;
  virtual void Release() = 0;

 protected:
  IGpuResource() = default;
};
