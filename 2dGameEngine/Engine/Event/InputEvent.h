#pragma once
#include<SDL3/SDL.h>
#include<optional>




struct KeyEvent {
   bool pressed;
   char key;
};

struct MouseXY 
{
  int x;
  int y;
};

/*struct WindowEvent {
  bool active;
  std::optional<;
  
};*/