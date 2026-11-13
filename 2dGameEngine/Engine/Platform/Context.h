#pragma once
#include <string>
 #include"ConfigSetup.h"

class Context {
 public:
  ~Context() { shutdown(); }
  void start();
  void shutdown();
  std::string getAppName() const { return appName; }

 private:
   std::string appName;
};