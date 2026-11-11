#pragma once
#include <filesystem>
#include <cstdint>


   #pragma once

#include <iostream>
#include "Shaderdesc.h"




class Shader  {

public:

 static Shader* Create(ShaderDesc& description);
  ~Shader()= default;
  Shader& operator=(const Shader&) = delete;
  int GetId() const {return id;}

 private:
  int id;
};