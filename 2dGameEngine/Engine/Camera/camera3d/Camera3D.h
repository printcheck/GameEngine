#pragma once
#include "Math.h"
#include<Renderer/Device/Viewport/Viewport.h>
// CPU-side Data
struct CameraState {
  Eng::vec3 position{0.0f, 0.0f, 3.0f};
  float yaw = 0.0f;
  float pitch = 0.0f;
  float fovY = Eng::radians(60.0f);
  float zNear = 0.1f;
  float zFar = 100.0f;

  Eng::vec3 m_forward;
  Eng::vec3 m_right;
  Eng::vec3 m_up;












};


class Camera3D {
 public:
  explicit Camera3D(Viewport& viewport);

  void SetPosition(const Eng::vec3& p);
  void SetYawPitch(float yaw, float pitch); 
  void SetPerspective(float fovY, float zNear, float zFar);
  

  const Eng::vec3& Position() const;
  const Eng::vec3& Forward() const;
  const Eng::vec3& Right() const;
  const Eng::vec3& Up() const;
		
  Eng::mat4 ViewMatrix() const;
  Eng::mat4 ProjectionMatrix() const;
  Eng::mat4 ViewProjMatrix() const;
  CameraData GetGPUData() const;

  Eng::vec2 WorldToScreen(Eng::vec3 world) const;

 private:
  void UpdateBasis();

  CameraState m_state;
  Viewport& m_viewport;

};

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