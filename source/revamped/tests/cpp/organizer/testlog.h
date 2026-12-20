// MO2 Revamped: captures what the organizer sources write to the uibase log, so a test
// can check an error was logged (not shipped). Needs uibase.
#pragma once

#include <log.h>

#include <string>
#include <vector>

namespace kit
{
inline std::vector<std::string>& logLines()
{
  static std::vector<std::string> lines;
  return lines;
}

inline void onLog(MOBase::log::Entry e)
{
  logLines().push_back(e.message);
}

// a debug-level default logger that keeps every line in logLines()
inline void captureLog(const char* name)
{
  MOBase::log::createDefault({name, MOBase::log::Debug});
  MOBase::log::getDefault().setCallback(onLog);
}

// true when a captured line contains the text; the lines are cleared with clear = true
inline bool logHas(const std::string& text, bool clear = true)
{
  bool found = false;
  for (const auto& l : logLines()) {
    if (l.find(text) != std::string::npos) {
      found = true;
      break;
    }
  }
  if (clear) {
    logLines().clear();
  }
  return found;
}
}  // namespace kit
