     #include<glad/glad.h>
       
      
#include <SDL3/SDL.h>
#include "Engine/engine.h"

#define SDL_MAIN_HANDLED


int main() {
  Engine engine;
  engine.start();
  engine.update();
  return 1;
}
 
/*
while (running) {
  SDL_Event event{};
  SDL_PollEvent(&event);
  if (event.type == SDL_EVENT_QUIT) {
    return SDL_APP_SUCCESS;
  }
  if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) {
    return SDL_APP_SUCCESS;
  }

  {
    
  }
};
return 1;
}

 */
/*

template <typename T>
class linkedlist
{
  std ::vector<node*> nodes;

  node* head;
  node* tail;

  node* start() const  {
      return head
  }
	struct node {
    T Data;
    node* next;

    node* prev;
	};


};*/