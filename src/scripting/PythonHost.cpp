// Python.h must come first: it sets feature macros that change system headers.
#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include "scripting/PythonHost.h"

#include "app/BuildInfo.h"
#include "app/RuntimePaths.h"
#include "logging/Logger.h"

#include <chrono>
#include <fstream>
#include <initializer_list>
#include <system_error>
#include <utility>

namespace wolfi::scripting {
namespace {

// Private helpers, executed in their own namespace dict: nothing here is importable by scripts.
constexpr const char* kBootstrapFileName = "<wolfi-bootstrap>";
// Written into the default venv once it was created completely.
constexpr const char* kVenvCompleteMarker = ".wolfi-venv-complete";
constexpr const char* kBootstrapSource = R"PY(
import io, os, sys, traceback, types

def _setup(pxr_dir):
    # Subprocesses (pip, venv) must not pick up a system Python configuration either.
    for name in ("PYTHONHOME", "PYTHONPATH"):
        os.environ.pop(name, None)
    # USD's bindings come first so a pxr package inside a venv (e.g. usd-core) never shadows the
    # USD the editor runs on.
    if pxr_dir and pxr_dir not in sys.path:
        sys.path.insert(0, pxr_dir)
    sys.argv = [""]

def _activate(venv_root, site_packages, executable, bin_dir):
    import site
    # Like a venv without system site packages: the runtime's own site-packages are not used.
    for base_site in site.getsitepackages([sys.base_prefix]):
        while base_site in sys.path:
            sys.path.remove(base_site)
    site.addsitedir(site_packages)
    sys.prefix = sys.exec_prefix = venv_root
    sys.executable = executable
    os.environ["VIRTUAL_ENV"] = venv_root
    path = os.environ.get("PATH", "")
    os.environ["PATH"] = bin_dir + (os.pathsep + path if path else "")

def _create_venv(root, upgrade):
    import venv
    symlinks = os.name != "nt"
    if upgrade == "1":
        # Re-points the venv's interpreter at the current runtime; installed packages stay.
        venv.EnvBuilder(symlinks=symlinks, upgrade=True).create(root)
        return ""
    try:
        venv.EnvBuilder(with_pip=True, symlinks=symlinks, clear=True).create(root)
        return ""
    except Exception as error:
        reason = f"{type(error).__name__}: {error}"
    venv.EnvBuilder(with_pip=False, symlinks=symlinks, clear=True).create(root)
    return "created without pip (" + reason + ")"

class _Sink(io.TextIOBase):
    def __init__(self, chunks, is_error):
        self._chunks = chunks
        self._is_error = is_error

    def writable(self):
        return True

    def write(self, text):
        text = str(text)
        if text:
            self._chunks.append((self._is_error, text))
        return len(text)

def _strip_bootstrap_frames(tb):
    while tb is not None and tb.tb_frame.f_code.co_filename == __file__:
        tb = tb.tb_next
    return tb

def _run(source, filename):
    chunks = []
    stdout, stderr = _Sink(chunks, False), _Sink(chunks, True)
    saved_streams = sys.stdout, sys.stderr
    saved_main = sys.modules.get("__main__")
    saved_argv = sys.argv
    script_dir = os.path.dirname(os.path.abspath(filename)) if os.path.isfile(filename) else ""
    sys.stdout, sys.stderr = stdout, stderr
    ok = True
    try:
        # Like `python script.py`: a fresh __main__ and the script's directory first on sys.path.
        module = types.ModuleType("__main__")
        module.__file__ = filename
        module.__builtins__ = __builtins__
        sys.modules["__main__"] = module
        sys.argv = [filename]
        if script_dir:
            sys.path.insert(0, script_dir)
        try:
            exec(compile(source, filename, "exec"), module.__dict__)
        finally:
            if script_dir and script_dir in sys.path:
                sys.path.remove(script_dir)
    except SystemExit as error:
        if error.code not in (None, 0):
            ok = False
            stderr.write(f"SystemExit: {error.code}\n")
    except BaseException as error:
        ok = False
        tb = _strip_bootstrap_frames(error.__traceback__)
        stderr.write("".join(traceback.format_exception(type(error), error, tb)))
    finally:
        sys.stdout, sys.stderr = saved_streams
        sys.argv = saved_argv
        if saved_main is not None:
            sys.modules["__main__"] = saved_main
    return ok, chunks
)PY";

std::wstring ToWide(const std::filesystem::path& path)
{
  return path.wstring();
}

std::string PathString(const std::filesystem::path& path)
{
  const std::u8string utf8 = path.u8string();
  return std::string(utf8.begin(), utf8.end());
}

std::string Utf8(PyObject* object)
{
  if (object == nullptr) {
    return {};
  }
  Py_ssize_t size = 0;
  const char* data = PyUnicode_AsUTF8AndSize(object, &size);
  if (data == nullptr) {
    PyErr_Clear();
    return {};
  }
  return std::string(data, static_cast<size_t>(size));
}

// Formats and clears the pending Python exception. Needs the GIL.
std::string TakePythonError()
{
  PyObject* exception = PyErr_GetRaisedException();
  if (exception == nullptr) {
    return "unknown Python error";
  }
  std::string message;
  if (PyObject* text = PyObject_Str(exception); text != nullptr) {
    message = std::string(Py_TYPE(exception)->tp_name) + ": " + Utf8(text);
    Py_DECREF(text);
  }
  else {
    PyErr_Clear();
    message = Py_TYPE(exception)->tp_name;
  }
  Py_DECREF(exception);
  return message;
}

// Calls bootstrap[name](*args), where args are strings. Returns a new reference or nullptr with `error` set.
PyObject* CallBootstrap(PyObject* bootstrap,
                        const char* name,
                        std::initializer_list<std::string> args,
                        std::string& error)
{
  PyObject* function = PyDict_GetItemString(bootstrap, name);  // borrowed
  if (function == nullptr) {
    error = std::string("bootstrap function ") + name + " is missing";
    return nullptr;
  }
  PyObject* tuple = PyTuple_New(static_cast<Py_ssize_t>(args.size()));
  Py_ssize_t index = 0;
  for (const std::string& arg : args) {
    PyObject* value = PyUnicode_DecodeUTF8(arg.data(), static_cast<Py_ssize_t>(arg.size()), "surrogateescape");
    if (value == nullptr) {
      Py_DECREF(tuple);
      error = TakePythonError();
      return nullptr;
    }
    PyTuple_SET_ITEM(tuple, index++, value);  // steals value
  }
  PyObject* result = PyObject_CallObject(function, tuple);
  Py_DECREF(tuple);
  if (result == nullptr) {
    error = TakePythonError();
  }
  return result;
}

// True when the venv's pyvenv.cfg "home" is the directory of the bundled interpreter.
bool VenvMatchesRuntime(const std::filesystem::path& root)
{
  std::ifstream file(root / "pyvenv.cfg");
  std::string line;
  while (std::getline(file, line)) {
    const size_t separator = line.find('=');
    if (separator == std::string::npos) {
      continue;
    }
    std::string key = line.substr(0, separator);
    std::string value = line.substr(separator + 1);
    key.erase(key.find_last_not_of(" \t\r") + 1);
    value.erase(0, value.find_first_not_of(" \t"));
    value.erase(value.find_last_not_of(" \t\r") + 1);
    if (key == "home") {
      std::error_code error;
      return std::filesystem::equivalent(std::filesystem::path(std::u8string(value.begin(), value.end())),
                                         app::PythonExecutable().parent_path(),
                                         error);
    }
  }
  return false;
}

class GilLock {
 public:
  GilLock() : _state(PyGILState_Ensure()) {}
  ~GilLock() { PyGILState_Release(_state); }
  GilLock(const GilLock&) = delete;
  GilLock& operator=(const GilLock&) = delete;

 private:
  PyGILState_STATE _state;
};

}  // namespace

PythonHost& PythonHost::Get()
{
  static PythonHost host;
  return host;
}

void PythonHost::Initialize()
{
  if (_initialized || Py_IsInitialized()) {
    return;
  }

  const std::filesystem::path home = app::PythonHomeDirectory();
  const std::filesystem::path executable = app::PythonExecutable();

  PyConfig config;
  // Isolated: ignores PYTHON* environment variables, the user site directory and the current directory.
  PyConfig_InitIsolatedConfig(&config);
  config.install_signal_handlers = 0;  // keep the editor's SIGINT handling
  config.parse_argv = 0;
  config.site_import = 1;

  PyStatus status = PyConfig_SetString(&config, &config.home, ToWide(home).c_str());
  if (!PyStatus_Exception(status)) {
    // The bundled interpreter, so sys._base_executable is a real python binary (needed by venv).
    status = PyConfig_SetString(&config, &config.executable, ToWide(executable).c_str());
  }
  if (!PyStatus_Exception(status)) {
    status = Py_InitializeFromConfig(&config);
  }
  PyConfig_Clear(&config);

  if (PyStatus_Exception(status)) {
    _initError = std::string("Python failed to start (home ") + PathString(home) + "): " +
                 (status.err_msg != nullptr ? status.err_msg : "unknown error");
    logging::Logger::Error(_initError);
    _SetVenvStatus(VenvState::Unavailable, {}, _initError);
    return;
  }

  // The main thread holds the GIL now.
  PyObject* bootstrap = PyDict_New();
  PyDict_SetItemString(bootstrap, "__builtins__", PyEval_GetBuiltins());
  PyObject* fileName = PyUnicode_FromString(kBootstrapFileName);
  PyDict_SetItemString(bootstrap, "__file__", fileName);
  Py_DECREF(fileName);

  std::string error;
  PyObject* code = Py_CompileString(kBootstrapSource, kBootstrapFileName, Py_file_input);
  PyObject* result = code != nullptr ? PyEval_EvalCode(code, bootstrap, bootstrap) : nullptr;
  Py_XDECREF(code);
  if (result == nullptr) {
    error = TakePythonError();
  }
  Py_XDECREF(result);

  if (error.empty()) {
    PyObject* setup = CallBootstrap(bootstrap, "_setup", {PathString(app::PxrPythonDirectory())}, error);
    Py_XDECREF(setup);
  }

  if (!error.empty()) {
    Py_DECREF(bootstrap);
    _initError = "Python bootstrap failed: " + error;
    logging::Logger::Error(_initError);
    _mainThreadState = PyEval_SaveThread();
    _SetVenvStatus(VenvState::Unavailable, {}, _initError);
    return;
  }

  _bootstrap = bootstrap;
  _initialized = true;
  // Release the GIL; every later use takes it with PyGILState_Ensure (as USD's TfPyLock does).
  _mainThreadState = PyEval_SaveThread();

  logging::Logger::Log(std::string("Python " PY_VERSION " started (home ") + PathString(home) + ")");
  _ActivateConfiguredVenv();
}

void PythonHost::Shutdown()
{
  if (_venvThread.joinable()) {
    _venvThread.join();
  }
  // The interpreter is deliberately not finalized: modules such as pxr keep C++ objects alive that are
  // destroyed with the process anyway, and Py_FinalizeEx while USD still holds Python objects can crash.
}

std::filesystem::path PythonHost::GetVenvDirectory() const
{
  std::lock_guard lock(_venvMutex);
  return _venvDirectory;
}

std::string PythonHost::GetVenvMessage() const
{
  std::lock_guard lock(_venvMutex);
  return _venvMessage;
}

void PythonHost::_SetVenvStatus(VenvState state, std::filesystem::path directory, std::string message)
{
  {
    std::lock_guard lock(_venvMutex);
    _venvDirectory = std::move(directory);
    _venvMessage = std::move(message);
  }
  _venvState = state;
}

void PythonHost::_ActivateConfiguredVenv()
{
  std::string fallbackReason;
  if (!IsDefaultVenvConfigured()) {
    const std::filesystem::path configured = ConfiguredVenvDirectory();
    VenvInfo info;
    std::string error;
    if (InspectVenv(configured, info, error) && _ActivateVenv(info, error)) {
      _SetVenvStatus(VenvState::Ready, configured, "Python venv: " + PathString(configured));
      logging::Logger::Log("Python venv: " + PathString(configured));
      return;
    }
    fallbackReason = error;
    logging::Logger::Warning("Python: " + error + ". Using the default venv instead.");
  }

  const std::filesystem::path root = DefaultVenvDirectory();
  std::error_code ec;
  // No marker: never created, or creation was interrupted (editor closed meanwhile). Rebuild it.
  if (!std::filesystem::exists(root / "pyvenv.cfg", ec) || !std::filesystem::exists(root / kVenvCompleteMarker, ec)) {
    _CreateDefaultVenvAsync(root, false);
    return;
  }
  // The runtime moved (AppImages mount at a new path on every start, or the editor was reinstalled): the
  // venv's interpreter link is stale. Its site-packages still work, but `python -m pip` would not.
  if (!VenvMatchesRuntime(root)) {
    _CreateDefaultVenvAsync(root, true);
    return;
  }

  VenvInfo info;
  std::string error;
  if (InspectVenv(root, info, error) && _ActivateVenv(info, error)) {
    std::string message = "Python venv: " + PathString(root) + " (default)";
    if (!fallbackReason.empty()) {
      message = "Using default venv: " + fallbackReason;
    }
    _SetVenvStatus(VenvState::Ready, root, std::move(message));
    return;
  }
  logging::Logger::Warning("Python: " + error);
  _SetVenvStatus(VenvState::Failed, root, error);
}

void PythonHost::_CreateDefaultVenvAsync(const std::filesystem::path& root, bool upgrade)
{
  _SetVenvStatus(VenvState::Creating,
                 root,
                 (upgrade ? "Updating Python venv " : "Creating Python venv ") + PathString(root) + " ...");
  logging::Logger::Log((upgrade ? "Python: updating the default venv in " : "Python: creating the default venv in ") +
                       PathString(root));

  _venvThread = std::thread([this, root, upgrade] {
    std::string error;
    std::string warning;
    {
      GilLock gil;
      std::error_code ec;
      std::filesystem::create_directories(root.parent_path(), ec);
      PyObject* result = CallBootstrap(
          static_cast<PyObject*>(_bootstrap), "_create_venv", {PathString(root), upgrade ? "1" : "0"}, error);
      if (result != nullptr) {
        warning = Utf8(result);
        Py_DECREF(result);
      }
    }

    VenvInfo info;
    if (error.empty() && InspectVenv(root, info, error) && _ActivateVenv(info, error)) {
      std::ofstream(root / kVenvCompleteMarker) << "created by " << app::kEditorName << "\n";
      if (!warning.empty()) {
        logging::Logger::Warning("Python: default venv " + warning);
      }
      logging::Logger::Log("Python venv: " + PathString(root) + " (default)");
      _SetVenvStatus(VenvState::Ready, root, "Python venv: " + PathString(root) + " (default)");
      return;
    }
    const std::string message = "Could not create the Python venv " + PathString(root) + ": " + error;
    logging::Logger::Error(message);
    _SetVenvStatus(VenvState::Failed, root, message);
  });
}

bool PythonHost::_ActivateVenv(const VenvInfo& venv, std::string& error)
{
  GilLock gil;
  PyObject* result = CallBootstrap(static_cast<PyObject*>(_bootstrap),
                                   "_activate",
                                   {PathString(venv.root),
                                    PathString(venv.sitePackages),
                                    PathString(venv.executable),
                                    PathString(venv.binDirectory)},
                                   error);
  Py_XDECREF(result);
  return result != nullptr;
}

ScriptResult PythonHost::Run(const std::string& source, const std::string& filename)
{
  ScriptResult scriptResult;
  if (!_initialized) {
    scriptResult.output.push_back(
        {ScriptOutput::Stream::Stderr, (_initError.empty() ? "Python is not available" : _initError) + "\n"});
    return scriptResult;
  }

  const auto start = std::chrono::steady_clock::now();
  {
    GilLock gil;
    std::string error;
    PyObject* result = CallBootstrap(static_cast<PyObject*>(_bootstrap), "_run", {source, filename}, error);
    if (result == nullptr) {
      scriptResult.output.push_back({ScriptOutput::Stream::Stderr, "Internal error: " + error + "\n"});
    }
    else {
      // (ok: bool, chunks: list[tuple[bool, str]])
      PyObject* ok = PyTuple_Check(result) && PyTuple_Size(result) == 2 ? PyTuple_GetItem(result, 0) : nullptr;
      PyObject* chunks = ok != nullptr ? PyTuple_GetItem(result, 1) : nullptr;
      scriptResult.success = ok != nullptr && PyObject_IsTrue(ok) == 1;
      if (chunks != nullptr && PyList_Check(chunks)) {
        const Py_ssize_t count = PyList_Size(chunks);
        for (Py_ssize_t i = 0; i < count; ++i) {
          PyObject* chunk = PyList_GetItem(chunks, i);
          if (!PyTuple_Check(chunk) || PyTuple_Size(chunk) != 2) {
            continue;
          }
          const bool isError = PyObject_IsTrue(PyTuple_GetItem(chunk, 0)) == 1;
          ScriptOutput::Stream stream = isError ? ScriptOutput::Stream::Stderr : ScriptOutput::Stream::Stdout;
          std::string text = Utf8(PyTuple_GetItem(chunk, 1));
          // Merge consecutive writes to the same stream (print() writes text and "\n" separately).
          if (!scriptResult.output.empty() && scriptResult.output.back().stream == stream) {
            scriptResult.output.back().text += text;
          }
          else {
            scriptResult.output.push_back({stream, std::move(text)});
          }
        }
      }
      Py_DECREF(result);
    }
    PyErr_Clear();
  }
  scriptResult.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  return scriptResult;
}

}  // namespace wolfi::scripting
