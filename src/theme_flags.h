#pragma once
// The apps' theme flags: --theme takes a theme id and --mode the mode ("--theme graphite-lime
// --mode dark"). Shared by the debug --screenshot commands (apps/screenshot.h) and Files' flags.
#include "ui/theme.h"

namespace iw::ui::flags {

// Appends why v is no theme id to err, with a hint where one applies: "--theme dark" names the old
// flag (the mode is --mode dark), and "Graphite Lime" (a picker name) has the id graphite-lime.
// v is NUL-terminated (a command line argument). Returns false: `return unknown_theme(v, err);`.
inline bool unknown_theme(Str v, String& err) {
  if (v == "light" || v == "dark") {
    err.appendf("unknown theme \"%s\" (the mode is --mode %s)", v.ptr, v.ptr);
    return false;
  }
  String id;
  bool gap = false;
  for (char c : v) {
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      if (gap && id.len()) id.append('-');
      id.append(c);
      gap = false;
    } else {
      gap = true;
    }
  }
  if (id.str() != v && theme_find(id.str()))
    err.appendf("unknown theme \"%s\" (ids are lowercase with hyphens: --theme %s)", v.ptr, id.c_str());
  else
    err.appendf("unknown theme \"%s\" (use an id such as --theme blue or --theme graphite-lime)", v.ptr);
  return false;
}

}  // namespace iw::ui::flags
