
#include <glad/glad.h>
#include "Shader.h"
#include <iostream>
#include<filehelpers.h>






  static GLenum ToGLStage(ShaderStage stage) {
    switch (stage) {
      case ShaderStage::Vertex:
        return GL_VERTEX_SHADER;
      case ShaderStage::Fragment:
        return GL_FRAGMENT_SHADER;
      case ShaderStage::Compute:
        return GL_COMPUTE_SHADER;
      default:
        return 0;
    }
  }

  std::optional<Shader> Shader::Create(const ShaderDesc& desc,
                                       std::string* errorLog) {
    if (desc.format != ShaderFormat::GLSLSource) return std::nullopt;

    const GLenum type = ToGLStage(desc.stage);
    if (type == 0) return std::nullopt;

    const GLuint id = glCreateShader(type);
    if (id == 0) return std::nullopt;

 
    const GLchar* src = reinterpret_cast<const GLchar*>(desc.source.data());
    const GLint len = static_cast<GLint>(desc.source.size());
    glShaderSource(id, 1, &src, &len);
    glCompileShader(id);

    GLint ok = GL_FALSE;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
      if (errorLog) {
        GLint n = 0;
        glGetShaderiv(id, GL_INFO_LOG_LENGTH, &n);
        std::string log(static_cast<size_t>(n), '\0');
        glGetShaderInfoLog(id, n, nullptr, log.data());
        *errorLog = std::move(log);
      }
      glDeleteShader(id);  
      return std::nullopt;
    }

    return Shader(id, desc.stage);
  }