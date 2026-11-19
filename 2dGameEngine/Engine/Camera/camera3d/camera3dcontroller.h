#pragma once
#include"Camera3D.h"

class CameraController {
 public:
  explicit CameraController(Camera3D& cam);

  void OnMouseMotion(float xrel, float yrel);
  void Update(const bool* keys, float dt);

 private:
  bool ismaxspeed() const { return speed >= m_maxspeed; }
  bool ismaxaccel() const { return accel >= m_maxacell; }
  float accel{0.0};
  float sensitivity{0.0025f};
  float speed{0.0f};

  float rotationspeed{0.0};

  const float m_maxacell{1.0};
  const float m_maxspeed{10.0f};
  Camera3D& m_cam;
};