#include<Core/Math.hpp>


//GPU-side data for the UBO
//Built By Camera3d class
struct CameraData
{
  Eng::mat4 view;
  Eng::mat4 proj;
  Eng::mat4 viewProj;
  Eng::vec4 position;  // vec4 for stb140  convention W wont be used strictly for packing
 };