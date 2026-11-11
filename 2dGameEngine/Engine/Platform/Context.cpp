#include "Context.h"
#include <iostream>
#include<SDL3/SDL.h>
#define SDL_MAIN_HANDLED

void Context::start(const AppConfig& config) {
  SDL_SetAppMetadata(config.Title, nullptr, nullptr);
 
   if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS)) 
       {
        std::cout  << "Failed to Create Sdl Context\n";
        return; }

         std::cout << "Created SDL Context: "
                   << SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING)
                   << '\n';
}

void Context::shutdown() {
  SDL_Quit();
}

