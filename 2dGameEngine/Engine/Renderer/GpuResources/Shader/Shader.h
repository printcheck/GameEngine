#pragma once
#include <filesystem>
#include <cstdint>


   #pragma once

#include <iostream>
#include "Shaderdesc.h"


 #include <optional>
#include <string>
#include <utility>
#include <glad/glad.h>

class Shader {
 public:
  static std::optional<Shader> Create(const ShaderDesc& desc,
                                      std::string* errorLog = nullptr);
  ~Shader() { if (id_ != 0) glDeleteShader(id_);}
  Shader(Shader&& other) noexcept: id_(std::exchange(other.id_, 0)), stage_(other.stage_) {}
  Shader(const Shader&) = delete;
  
  Shader& operator=(const Shader&) = delete;
  Shader& operator=(Shader&& other) noexcept {
    if (this != &other) {
      if (id_ != 0) glDeleteShader(id_);
      id_ = std::exchange(other.id_, 0);
      stage_ = other.stage_;
    }
    return *this;
  }

  GLuint GetId() const { return id_; }
  ShaderStage GetStage() const { return stage_; }

 private:
  Shader(GLuint id, ShaderStage stage) : id_(id), stage_(stage) {}

  uint32_t id_ = 0;
  ShaderStage stage_ = ShaderStage::None;
};