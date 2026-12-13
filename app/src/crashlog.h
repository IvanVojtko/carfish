#pragma once

// A crash used to leave no trace in carfish.log (the system journal needs
// root to read). On a fatal signal this appends a report to the log, using
// only async-signal-safe calls, and then lets the app die the normal way.
//
// The report gives addresses as "file+0xoffset"; for the app's own code
//   addr2line -Cfie <build dir>/carfish 0xoffset
// turns one into a function and a line (the build tree keeps the symbols the
// packaged binary has stripped).
namespace crashlog {

// Installs the handlers. The log is opened again at crash time, since it may
// have been rotated by then. `version` goes into the report's first line.
void install(const char *logPath, const char *version);

// Names what the app is doing where a crash leaves little else to go on
// (shutdown). Pass a string literal: only the pointer is kept.
void setStage(const char *stage);

} // namespace crashlog
