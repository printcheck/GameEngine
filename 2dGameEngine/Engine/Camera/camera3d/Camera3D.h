#pragma once
#include "Core/Math.hpp"
#include<Renderer/Device/Viewport/Viewport.h>
#include"Scene/Transform.h"
// CPU-side Data

class Camera3D {
 public:
  explicit Camera3D( Viewport& viewport,  Transform& Transform);

  void SetPosition(const Eng::vec3&& p) { m_transform.position += p; }
  void SetRotaion(float yaw, float pitch) { m_transform.rotation += Eng::vec3{yaw, pitch, 0.0f};} 
  void SetFov(float radians) { fovY = radians; }

  Eng::mat4 ProjectionMatrix() const;
  Eng::mat4 ViewMatrix() const;
 // Eng::vec2 WorldToScreen() const;

 private:
  float fovY{Eng::Radians(60.0f)};
  float zNear{0.1f};
  float zFar{ 100.0f };
  float m_aspect { m_viewport.aspect()};

  void UpdateBasis();
  Transform& m_transform;
  Viewport& m_viewport;
};
