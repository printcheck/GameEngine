
#include <glad/glad.h>
#include "Shader.h"
#include <iostream>
#include<filehelpers.h>





static int checkShaderCompileStatus(GLuint shaderId, const std::string& name) {
  GLint status = GL_FALSE;
  glGetShaderiv(shaderId, GL_COMPILE_STATUS, &status);
  if (status == GL_TRUE) return 0;

  GLint logLength = 0;
  glGetShaderiv(shaderId, GL_INFO_LOG_LENGTH, &logLength);

  std::string log(logLength > 0 ? logLength : 1, '\0');
  glGetShaderInfoLog(shaderId, static_cast<GLsizei>(log.size()), nullptr,
                     log.data());

  std::cout << "Shader compile error in '" << name << "':\n" << log << "\n";
  return -1;
}
  [[nodiscard]]
static bool CompileShader(ShaderDesc& desc) {
  GLenum glType = 0;

  switch (desc.stage) {
    case ShaderStage::Vertex:
      glType = GL_VERTEX_SHADER;
      break;

    case ShaderStage::Fragment:
      glType = GL_FRAGMENT_SHADER;
      break;

    case ShaderStage::None:
    default:
      std::cout << "Invalid shader type\n";
      return false;
  }

  auto source = Utils::File::ReadTextFile(source;

  if (!source) {
    std::cout << "Failed to read shader: ";

    return false;
  }

  const char* src = source->c_str();
  const GLint length = static_cast<GLint>(source->size());

  desc.m_id = glCreateShader(glType);

  glShaderSource(desc.m_id, 1, &src, &length);

  glCompileShader(desc.m_id);

  if (checkShaderCompileStatus(desc.m_id, desc.path.string()) != 0) {
    glDeleteShader(desc.m_id);
    desc.m_id = 0;

    return false;
  }

  return true;
}


 
  Shader* Shader::Create(ShaderDesc& vertex, ShaderDesc& fragment) {
  if (vertex.m_id == 0 || fragment.m_id == 0) {
    std::cout << "Shaders must be compiled first\n";
    return {};
  }

  GLuint program = glCreateProgram();

  glAttachShader(program, vertex.m_id);
  glAttachShader(program, fragment.m_id);

  glLinkProgram(program);


  this->m_ShaderID = program;

  return this;
  }
  void Shader::bind() { glad_glAttachShader(m_ShaderID, m_ShaderID); }
  void Shader::unbind() { return; }


Shader::~Shader() {
   glad_glDeleteShader( this->m_ShaderID);
}

   