#include "app/EditorApplication.h"
#include "logging/Logger.h"

#include <cstdlib>
#include <exception>
#include <iostream>

int main()
{
  try {
    wolfi::logging::Logger::Log("===== WolfiKano startup =====");
    wolfi::app::EditorApplication app;
    return app.Run();
  }
  catch (const std::exception& exception) {
    wolfi::logging::Logger::Error(std::string("WolfiKano failed: ") + exception.what());
    std::cerr << "WolfiKano failed: " << exception.what() << '\n';
  }
  catch (...) {
    wolfi::logging::Logger::Error("WolfiKano failed with an unknown error");
    std::cerr << "WolfiKano failed with an unknown error\n";
  }

  return EXIT_FAILURE;
}
