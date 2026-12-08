#include "app/BuildInfo.h"
#include "app/EditorApplication.h"
#include "logging/Logger.h"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

int main(int argc, char* argv[])
{
  using wolfi::app::kEditorName;
  using wolfi::app::kEditorVersion;

  if (argc == 2 && std::string_view(argv[1]) == "--version") {
    std::cout << kEditorName << ' ' << kEditorVersion << '\n';
    return EXIT_SUCCESS;
  }

  try {
    wolfi::logging::Logger::Log(std::string("===== ") + kEditorName + ' ' + kEditorVersion + " startup =====");
    wolfi::app::EditorApplication app;
    return app.Run();
  }
  catch (const std::exception& exception) {
    wolfi::logging::Logger::Error(std::string(kEditorName) + " failed: " + exception.what());
    std::cerr << kEditorName << " failed: " << exception.what() << '\n';
  }
  catch (...) {
    wolfi::logging::Logger::Error(std::string(kEditorName) + " failed with an unknown error");
    std::cerr << kEditorName << " failed with an unknown error\n";
  }

  return EXIT_FAILURE;
}
