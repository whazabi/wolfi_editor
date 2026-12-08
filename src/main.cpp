#include "app/BuildVersion.h"
#include "app/EditorApplication.h"
#include "logging/Logger.h"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

int main(int argc, char* argv[])
{
  if (argc == 2 && std::string_view(argv[1]) == "--version") {
    std::cout << "wolfi-editor " << wolfi::app::kEditorVersion << '\n';
    return EXIT_SUCCESS;
  }

  try {
    wolfi::logging::Logger::Log(std::string("===== WolfiKano ") + wolfi::app::kEditorVersion + " startup =====");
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
