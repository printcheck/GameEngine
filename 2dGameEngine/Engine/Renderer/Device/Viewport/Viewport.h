#pragma once
 #include"Core/math.hpp"


struct Viewport {
  int x{};
  int y{};
  int width{};
  int height{};


  float aspect() {  return static_cast<float>(width / height); }
  bool dirty{true};


 
};