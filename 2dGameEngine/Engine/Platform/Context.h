#pragma once
#include <string>
 #include"ConfigSetup.h"

class Context {
 public:
  Context() = default;
  ~Context() { shutdown(); }

  void start(const AppConfig& config);
  void shutdown();
  std::string getAppName() const { return appName; }

 private:
   std::string appName;
};