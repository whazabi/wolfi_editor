#include "ui/FileDialog.h"

#include "logging/Logger.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#  if !defined(WIN32_LEAN_AND_MEAN)
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <Windows.h>
#  include <shellapi.h>
#  include <shobjidl.h>
#elif defined(__linux__) || defined(__unix__)
#  include <csignal>
#  include <cstdio>
#  include <cstdlib>
#  include <sys/types.h>
#  include <sys/wait.h>
#endif

namespace wolfi::ui {
namespace {

// State of one dialog, shared by the main thread and the worker thread that shows the dialog.
struct DialogJob {
  std::atomic<bool> done{false};
  std::atomic<bool> cancelled{false};
  // Process id of the running zenity/kdialog (Linux), 0 when none runs; lets CancelFileDialogs close it.
  std::atomic<long> pid{0};
  // Written by the worker before `done` is set; read by the main thread after.
  std::string result;
};

// The job of the dialog the current worker thread shows; nullptr on other threads.
thread_local DialogJob* t_job = nullptr;

// Main thread only.
struct PendingDialog {
  std::shared_ptr<DialogJob> job;
  std::weak_ptr<const void> owner;
  FileDialogCallback callback;
};

std::optional<PendingDialog>& Pending()
{
  static std::optional<PendingDialog> pending;
  return pending;
}

// Shows a dialog by running `show` on a worker thread; see FileDialog.h.
void StartDialog(const FileDialogOwner& owner, FileDialogCallback onChosen, std::function<std::string()> show)
{
  if (Pending().has_value()) {
    logging::Logger::Warning("A file dialog is already open");
    return;
  }

  auto job = std::make_shared<DialogJob>();
  // Detached: at shutdown the process must not wait for a dialog the user left open. The worker touches
  // nothing but its job, which it co-owns.
  std::thread([job, show = std::move(show)] {
    t_job = job.get();
    std::string result = show();
    t_job = nullptr;
    job->result = std::move(result);
    job->done.store(true, std::memory_order_release);
    if (!job->cancelled.load()) {
      // Wakes the main loop should it be waiting for events (e.g. while minimized).
      glfwPostEmptyEvent();
    }
  }).detach();
  Pending() = PendingDialog{std::move(job), owner.Token(), std::move(onChosen)};
}

std::string LowercaseExtension(const std::string& path)
{
  std::string extension = std::filesystem::path(path).extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return extension;
}

#if defined(_WIN32)
std::wstring Widen(const std::string& text)
{
  const int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  if (len <= 1) {
    return {};
  }
  std::wstring result(static_cast<size_t>(len) - 1, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, result.data(), len);
  return result;
}
#endif

enum class DialogKind { Open, Save, Folder };

struct DialogRequest {
  DialogKind kind = DialogKind::Open;
  std::string title;
  std::string filterName;
  std::vector<std::string> extensions;  // without the dot
  // Directory to start in; for Save also the proposed file name (a file path).
  std::string initialPath;
};

#if defined(_WIN32)
std::string Narrow(PCWSTR text)
{
  const int len = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (len <= 1) {
    return {};
  }
  std::string result(static_cast<size_t>(len) - 1, '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), len, nullptr, nullptr);
  return result;
}

std::string RunDialog(const DialogRequest& request)
{
  std::string result;

  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool shouldUninitialize = SUCCEEDED(hrInit);

  IFileDialog* dialog = nullptr;
  const HRESULT created =
      request.kind == DialogKind::Save ?
          CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)) :
          CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
  if (SUCCEEDED(created)) {
    const std::wstring name = Widen(request.filterName);
    std::string joined;
    for (const std::string& extension : request.extensions) {
      joined += (joined.empty() ? "*." : ";*.") + extension;
    }
    const std::wstring spec = Widen(joined);
    const std::wstring wideTitle = Widen(request.title);

    if (request.kind == DialogKind::Folder) {
      FILEOPENDIALOGOPTIONS options = 0;
      dialog->GetOptions(&options);
      dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    }
    else if (!request.extensions.empty()) {
      const COMDLG_FILTERSPEC filters[] = {{name.c_str(), spec.c_str()}};
      dialog->SetFileTypes(1, filters);
      dialog->SetDefaultExtension(Widen(request.extensions.front()).c_str());
    }
    dialog->SetTitle(wideTitle.c_str());

    if (!request.initialPath.empty()) {
      const std::filesystem::path initial(std::u8string(request.initialPath.begin(), request.initialPath.end()));
      std::error_code error;
      const std::filesystem::path folder = std::filesystem::is_directory(initial, error) ? initial :
                                                                                           initial.parent_path();
      if (request.kind == DialogKind::Save && !std::filesystem::is_directory(initial, error)) {
        dialog->SetFileName(initial.filename().wstring().c_str());
      }
      IShellItem* folderItem = nullptr;
      if (!folder.empty() &&
          SUCCEEDED(SHCreateItemFromParsingName(folder.wstring().c_str(), nullptr, IID_PPV_ARGS(&folderItem))))
      {
        dialog->SetFolder(folderItem);
        folderItem->Release();
      }
    }

    if (SUCCEEDED(dialog->Show(nullptr))) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
          result = Narrow(path);
          CoTaskMemFree(path);
        }
        item->Release();
      }
    }
    dialog->Release();
  }

  if (shouldUninitialize) {
    CoUninitialize();
  }
  return result;
}
}
#elif defined(__linux__) || defined(__unix__)
// Single-quotes `text` for /bin/sh.
std::string ShellQuote(std::string_view text)
{
  std::string quoted = "'";
  for (const char c : text) {
    if (c == '\'') {
      quoted += "'\\''";
    }
    else {
      quoted += c;
    }
  }
  quoted += "'";
  return quoted;
}

// Exit status reported when the command was not run at all (cancelled, or popen failed).
constexpr int kNotRun = -1;
// Exit status of /bin/sh when the command does not exist.
constexpr int kCommandNotFound = 127;

// Runs `command` through /bin/sh and returns its standard output without the final newline.
// `exitStatus` receives the command's exit status. While it runs, its process id is kept in the worker's job,
// so CancelFileDialogs can end it.
std::string RunCommand(const std::string& command, int& exitStatus)
{
  exitStatus = kNotRun;
  if (t_job != nullptr && t_job->cancelled.load()) {
    return {};
  }
  // The shell prints its process id and then becomes the command, which so keeps that id.
  FILE* pipe = popen(("echo $$; exec " + command).c_str(), "r");
  if (!pipe) {
    return {};
  }
  char buf[4096];
  // The first line, the process id, arrives at once; the dialog's output only when it closes.
  if (fgets(buf, sizeof(buf), pipe) != nullptr && t_job != nullptr) {
    const long pid = std::strtol(buf, nullptr, 10);
    t_job->pid.store(pid);
    // CancelFileDialogs may have run before the id was known.
    if (pid > 0 && t_job->cancelled.load()) {
      kill(static_cast<pid_t>(pid), SIGTERM);
    }
  }
  std::string result;
  while (fgets(buf, sizeof(buf), pipe) != nullptr) {
    result += buf;
  }
  // Forget the id before the process is reaped, so it is never used once the system may reuse it.
  if (t_job != nullptr) {
    t_job->pid.store(0);
  }
  const int status = pclose(pipe);
  exitStatus = (status != -1 && WIFEXITED(status)) ? WEXITSTATUS(status) : kNotRun;
  if (exitStatus != 0) {
    return {};
  }
  if (!result.empty() && result.back() == '\n') {
    result.pop_back();
  }
  return result;
}

std::string RunDialog(const DialogRequest& request)
{
  std::string patterns;
  for (const std::string& extension : request.extensions) {
    patterns += (patterns.empty() ? "*." : " *.") + extension;
  }

  // zenity selects a directory (and the file name, when saving) from --filename; a directory needs the
  // trailing slash.
  std::string zenityInitial = request.initialPath;
  std::error_code error;
  if (!zenityInitial.empty() && std::filesystem::is_directory(zenityInitial, error) && zenityInitial.back() != '/') {
    zenityInitial += '/';
  }

  std::string zenity = "zenity --file-selection --title=" + ShellQuote(request.title);
  switch (request.kind) {
    case DialogKind::Open:
      break;
    case DialogKind::Save:
      zenity += " --save --confirm-overwrite";
      break;
    case DialogKind::Folder:
      zenity += " --directory";
      break;
  }
  if (!zenityInitial.empty()) {
    zenity += " --filename=" + ShellQuote(zenityInitial);
  }
  if (request.kind != DialogKind::Folder && !patterns.empty()) {
    zenity += " --file-filter=" + ShellQuote(request.filterName + " | " + patterns);
  }
  zenity += " 2>/dev/null";
  int exitStatus = kNotRun;
  std::string path = RunCommand(zenity, exitStatus);
  // Fall back to kdialog only when zenity is not installed, not when the user cancelled it.
  if (exitStatus != kCommandNotFound) {
    return path;
  }

  const std::string start = request.initialPath.empty() ? std::string(".") : request.initialPath;
  std::string kdialog = "kdialog";
  switch (request.kind) {
    case DialogKind::Open:
      kdialog += " --getopenfilename " + ShellQuote(start) + " " +
                 ShellQuote(request.filterName + " (" + patterns + ")");
      break;
    case DialogKind::Save:
      kdialog += " --getsavefilename " + ShellQuote(start) + " " +
                 ShellQuote(request.filterName + " (" + patterns + ")");
      break;
    case DialogKind::Folder:
      kdialog += " --getexistingdirectory " + ShellQuote(start);
      break;
  }
  kdialog += " --title " + ShellQuote(request.title) + " 2>/dev/null";
  path = RunCommand(kdialog, exitStatus);
  return path;
}
#else
std::string RunDialog(const DialogRequest&)
{
  return {};
}
#endif

DialogRequest MakeRequest(DialogKind kind,
                          std::string title,
                          std::string filterName,
                          std::vector<std::string> extensions,
                          std::string initialPath = {})
{
  DialogRequest request;
  request.kind = kind;
  request.title = std::move(title);
  request.filterName = std::move(filterName);
  request.extensions = std::move(extensions);
  request.initialPath = std::move(initialPath);
  return request;
}

void StartDialog(const FileDialogOwner& owner, FileDialogCallback onChosen, DialogRequest request)
{
  StartDialog(owner, std::move(onChosen), [request = std::move(request)] { return RunDialog(request); });
}

}  // namespace

bool IsSupportedUsdFile(const std::string& path)
{
  const std::string extension = LowercaseExtension(path);
  return extension == ".usd" || extension == ".usda" || extension == ".usdc";
}

void OpenUsdFileDialog(const FileDialogOwner& owner, FileDialogCallback onChosen)
{
  StartDialog(
      owner, std::move(onChosen), MakeRequest(DialogKind::Open, "Open USD File", "USD Files", {"usd", "usda", "usdc"}));
}

void SaveUsdFileDialog(const FileDialogOwner& owner, FileDialogCallback onChosen)
{
  StartDialog(
      owner, std::move(onChosen), MakeRequest(DialogKind::Save, "Save USD File", "USD Files", {"usda", "usdc", "usd"}));
}

bool IsMaterialXFile(const std::string& path)
{
  return LowercaseExtension(path) == ".mtlx";
}

void OpenMaterialXFileDialog(const FileDialogOwner& owner, FileDialogCallback onChosen)
{
  StartDialog(
      owner, std::move(onChosen), MakeRequest(DialogKind::Open, "Import MaterialX File", "MaterialX Files", {"mtlx"}));
}

void OpenPythonFileDialog(const FileDialogOwner& owner,
                          const std::string& initialDirectory,
                          FileDialogCallback onChosen)
{
  StartDialog(owner,
              std::move(onChosen),
              MakeRequest(DialogKind::Open, "Open Python Script", "Python Scripts", {"py"}, initialDirectory));
}

void SavePythonFileDialog(const FileDialogOwner& owner, const std::string& initialPath, FileDialogCallback onChosen)
{
  DialogRequest request = MakeRequest(DialogKind::Save, "Save Python Script", "Python Scripts", {"py"}, initialPath);
  StartDialog(owner, std::move(onChosen), [request = std::move(request)] {
    std::string path = RunDialog(request);
    if (!path.empty() && std::filesystem::path(path).extension().empty()) {
      path += ".py";
    }
    return path;
  });
}

void SelectDirectoryDialog(const FileDialogOwner& owner,
                           const std::string& title,
                           const std::string& initialDirectory,
                           FileDialogCallback onChosen)
{
  StartDialog(owner, std::move(onChosen), MakeRequest(DialogKind::Folder, title, {}, {}, initialDirectory));
}

bool IsFileDialogOpen()
{
  return Pending().has_value();
}

void PollFileDialogs()
{
  std::optional<PendingDialog>& pending = Pending();
  if (!pending.has_value() || !pending->job->done.load(std::memory_order_acquire)) {
    return;
  }
  // Clear first: the callback may open the next dialog.
  PendingDialog finished = std::move(*pending);
  pending.reset();
  if (!finished.job->result.empty() && !finished.owner.expired() && finished.callback) {
    finished.callback(finished.job->result);
  }
}

void CancelFileDialogs()
{
  std::optional<PendingDialog>& pending = Pending();
  if (!pending.has_value()) {
    return;
  }
  pending->job->cancelled.store(true);
#if defined(__linux__) || defined(__unix__)
  if (const long pid = pending->job->pid.load(); pid > 0) {
    kill(static_cast<pid_t>(pid), SIGTERM);
  }
#endif
  // The Windows dialog belongs to the worker thread and ends with the process.
  pending.reset();
}

bool OpenWithSystem(const std::string& path)
{
#if defined(_WIN32)
  const std::wstring widePath = Widen(path);
  const auto result = reinterpret_cast<INT_PTR>(
      ShellExecuteW(nullptr, L"open", widePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
  return result > 32;
#elif defined(__linux__) || defined(__unix__)
  // Detached, so the editor does not wait for the application to exit.
  const std::string command = "xdg-open " + ShellQuote(path) + " >/dev/null 2>&1 &";
  return std::system(command.c_str()) == 0;
#else
  (void)path;
  return false;
#endif
}

}  // namespace wolfi::ui
