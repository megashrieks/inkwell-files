// Native process-relative path resolution for the Files app. Already absolute paths are borrowed.
#include "model.h"
#if IW_OS_WINDOWS
#include <windows.h>
#else
#include <stdlib.h>
#include <unistd.h>
#endif

namespace files {

Str absolute_folder_path(Arena& a, Str path) {
  if (!path.len()) return {};
#if IW_OS_WINDOWS
  auto sep = [](char c) { return c == '\\' || c == '/'; };
  if ((path.len() >= 3 && path[1] == ':' && sep(path[2])) || (path.len() >= 2 && sep(path[0]) && sep(path[1]))) return path;
  const wchar_t* name = utf8_to_wide(a, path);
  DWORD n = GetFullPathNameW(name, 0, nullptr, nullptr);
  if (!n) return {};
  wchar_t* full = arena_array<wchar_t>(a, n);
  DWORD got = GetFullPathNameW(name, n, full, nullptr);
  if (!got || got >= n) return {};
  Str result = utf16_to_utf8(a, (const u16*)full, got);
  // The process cwd may itself have an extended prefix. Keep the same drive or share spelling
  // that Files gets from its places and directory entries (the listing adds its own prefix).
  if (starts_with(result, "\\\\?\\UNC\\")) return fs::path_join(a, "\\\\", sub(result, 8));
  if (starts_with(result, "\\\\?\\") && result.len() >= 7 && result[5] == ':' && sep(result[6])) return sub(result, 4);
  return result;
#else
  if (path[0] == '/') return path;
  char* cwd = getcwd(nullptr, 0);
  if (!cwd) return {};
  while (starts_with(path, "./")) path = sub(path, 2);
  Str result = fs::path_join(a, cstr(cwd), path == "." ? Str() : path);
  free(cwd);
  return result;
#endif
}

}  // namespace files
