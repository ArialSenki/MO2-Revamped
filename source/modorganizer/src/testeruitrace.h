#pragma once

// MO2 Revamped: Tester mode's window trace. While Tester mode is on
// (testerevents.h), MO2 writes one JSON line per window or menu that opens and
// per control a tester uses (a button, an action of a menu or toolbar, a
// choice in a list, a tab) into <Tester folder>/ui-trace.jsonl. The window
// coverage walk-through (entregas/prueba-cobertura-ventanas.md) reads it next
// to the coverage data to say which windows and options were never tried.
//
// Only names go in the file: the C++ class and object name of the window and
// the control and the control's visible text, never what a field contains.
// Off, the filter returns after reading one atomic flag.

#include <QByteArray>
#include <QDateTime>
#include <QObject>
#include <QString>

class QAction;
class QWidget;

namespace TesterUiTrace
{

// installs the application-wide filter once; it writes only while Tester mode
// is on
void install();

QString traceFile();
QString previousTraceFile();

// --- the pure parts, for the unit test -----------------------------------

// the JSON line of one event (with its trailing newline). kind: "window",
// "menu", "action", "click", "choice" or "tab"
QByteArray formatLine(const QDateTime& utc, const QString& kind, const QString& window,
                      const QString& windowTitle, const QString& widgetClass,
                      const QString& name, const QString& text);

// what a control's text reads like in the trace: no '&' accelerators, no
// shortcut after a tab, one line, at most MaxText characters
QString cleanText(QString text);

// whether one more line with this key may be written in this run: the same
// control at most MaxPerKey times, everything up to MaxTotal
bool admit(const QByteArray& key);
void resetCountsForTest();

constexpr int MaxPerKey      = 20;
constexpr int MaxTotal       = 60000;
constexpr int MaxText        = 120;
constexpr qint64 MaxFileSize = 16 * 1024 * 1024;

}  // namespace TesterUiTrace
