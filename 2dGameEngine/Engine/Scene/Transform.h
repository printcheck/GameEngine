#pragma once
 #include<Core/Math.hpp>

  struct Transform 
  {
  Eng::vec3 position{0.0f, 0.0f, 0.0f};

    // Radians. Applied in the order yaw, pitch, roll;.
    //   x = pitch  (about Right)
    //   y = yaw    (about Up)
    //   z = roll   (about Forward)
    Eng::vec3 rotation = {0.0f, 0.0f, 0.0f};

    Eng::vec3 scale{1.0f, 1.0f, 1.0f};
  };
