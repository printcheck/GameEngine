#pragma once			
#include  "Core/Math.hpp"

struct Camera2D 
{
 float zoom = 1.0f;
 float rotation = 0.0f; 
 Eng::vec2 position{0, 0};
 Eng::mat4 ViewProjection() const;
 Eng::vec2 ScreenToWorld(Eng::vec2 screen) const; 
 Eng::vec2 WorldToScreen(Eng::vec2 world) const;
};