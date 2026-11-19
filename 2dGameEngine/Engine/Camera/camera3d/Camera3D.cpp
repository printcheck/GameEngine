#include "Camera3D.h"
#include<Math.h>

Eng::mat4 Camera3D::ViewMatrix() const {
  return  lookat();
}

CameraController::CameraController(Camera3D& cam) : m_cam(cam) {}
