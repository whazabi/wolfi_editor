#pragma once

#include "scripting/PythonEnvironment.h"

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace wolfi::scripting {

// One piece of script output, in the order it was written.
struct ScriptOutput {
  enum class Stream { Stdout, Stderr };
  Stream stream = Stream::Stdout;
  std::string text;
};

struct ScriptResult {
  bool success = false;
  std::vector<ScriptOutput> output;
  double seconds = 0.0;
};

enum class VenvState {
  Unavailable,  // Python failed to start
  Creating,     // the default venv is being created in the background
  Ready,        // venv site-packages are on sys.path
  Failed,       // the configured venv is invalid or could not be created; scripts run without it
};

// The editor's embedded CPython interpreter.
//
// Python runs isolated from any system installation: PYTHONHOME/PYTHONPATH and the user site directory are
// ignored, the standard library comes from the bundled runtime and packages from one virtual environment
// (the editor's default venv, created on first start, or a venv chosen by the user). USD's pxr package is
// bundled and always shadows any pxr a venv might contain, so scripts use the same USD as the editor.
//
// Scripts run synchronously on the calling (main) thread. No editor-specific module is exposed: scripts use
// the standard pxr API. The open stage is in UsdUtils.StageCache.
class PythonHost {
 public:
  [[nodiscard]] static PythonHost& Get();

  // Starts the interpreter. Call once on the main thread before any USD stage is opened.
  void Initialize();
  // Waits for background work. The interpreter itself is not finalized (see Shutdown in the .cpp).
  void Shutdown();

  [[nodiscard]] bool IsInitialized() const { return _initialized; }
  // Why the interpreter could not start; empty when it runs.
  [[nodiscard]] const std::string& GetInitError() const { return _initError; }

  [[nodiscard]] VenvState GetVenvState() const { return _venvState.load(); }
  // The venv in use (or being created), and a status/error message for the UI.
  [[nodiscard]] std::filesystem::path GetVenvDirectory() const;
  [[nodiscard]] std::string GetVenvMessage() const;

  // Compiles and runs `source` as __main__ with __file__ = filename. stdout and stderr are captured.
  [[nodiscard]] ScriptResult Run(const std::string& source, const std::string& filename);

 private:
  PythonHost() = default;

  void _ActivateConfiguredVenv();
  // Creates the default venv, or with `upgrade` re-links an existing one to the current interpreter.
  void _CreateDefaultVenvAsync(const std::filesystem::path& root, bool upgrade);
  // Puts the venv on sys.path. Takes the GIL.
  [[nodiscard]] bool _ActivateVenv(const VenvInfo& venv, std::string& error);
  void _SetVenvStatus(VenvState state, std::filesystem::path directory, std::string message);

  bool _initialized = false;
  std::string _initError;
  // Thread state of the main thread while it does not hold the GIL.
  void* _mainThreadState = nullptr;
  // The bootstrap namespace (a dict) holding the private _run/_activate helpers. Owned reference.
  void* _bootstrap = nullptr;

  std::atomic<VenvState> _venvState{VenvState::Unavailable};
  mutable std::mutex _venvMutex;
  std::filesystem::path _venvDirectory;
  std::string _venvMessage;
  std::thread _venvThread;
};

}  // namespace wolfi::scripting
