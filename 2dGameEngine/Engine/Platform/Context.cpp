
#include<glad/glad.h>
#include "Context.h"
#include <iostream>
#include<SDL3/SDL.h>
#define SDL_MAIN_HANDLED

void Context::start() {
  SDL_SetAppMetadata(AppConfig::Title, nullptr, nullptr);
 
   if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS)) 
       {
        std::cout  << "Failed to Create Sdl Context\n";
        SDL_Quit();
        return; }

         std::cout << "Created SDL Context: "
                   << SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING)
                   << '\n';
}

void Context::shutdown() {
  std::cout << "Context Destroyed\n";
  SDL_Quit();
}

