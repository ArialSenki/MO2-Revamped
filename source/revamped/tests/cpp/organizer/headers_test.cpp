// MO2 Revamped: tests for the code that lives in headers (not shipped): json.h's type
// names and conversions, the UI timing probes (fluentperf.h), the prompts a plugin-free
// part of MO2 asks with (revampedprompts.h), Elden Ring's save mode file
// (eldenringsavesettings.h) and the shell memory pointer of env.h.
// Build and run: coverage.ps1 -Only organizer -OnlyTests headers_test
#include "eldenringsavesettings.h"
#include "env.h"
#include "fluentperf.h"
#include "json.h"
#include "revampedprompts.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>

#include <objbase.h>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- FluentContentDialog without the Fluent pass (fluentdialogs.cpp isn't built here)

FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent)
{
  setObjectName(objectName);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  m_text       = new QLabel(text, this);
  layout->addWidget(m_text);
  m_body = new QVBoxLayout;
  layout->addLayout(m_body);
  m_buttons = new QHBoxLayout;
  layout->addLayout(m_buttons);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool primary)
{
  auto* button = new QPushButton(text, this);
  m_buttons->addWidget(button);
  return button;
}

void FluentContentDialog::askFirst(QPushButton* cancel)
{
  cancel->setFocus();
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

namespace
{

// runs `act` on the modal dialog once it is up
template <class F>
void onDialog(F act)
{
  QTimer::singleShot(0, qApp, [act] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    CHECK(dialog != nullptr);
    if (dialog) {
      act(*dialog);
    }
  });
}

QPushButton* buttonNamed(QDialog& dialog, const QString& text)
{
  for (auto* button : dialog.findChildren<QPushButton*>()) {
    if (button->text() == text) {
      return button;
    }
  }
  return nullptr;
}

void jsonNames()
{
  using json::details::typeName;
  CHECK(typeName(QJsonValue(QJsonValue::Undefined)) == "undefined");
  CHECK(typeName(QJsonValue(QJsonValue::Null)) == "null");
  CHECK(typeName(QJsonValue(QJsonArray())) == "an array");
  CHECK(typeName(QJsonValue(true)) == "a bool");
  CHECK(typeName(QJsonValue(1.5)) == "a double");
  CHECK(typeName(QJsonValue(QJsonObject())) == "an object");
  CHECK(typeName(QJsonValue("x")) == "a string");
  CHECK(typeName(QJsonDocument()) == "empty");
  CHECK(typeName(QJsonDocument(QJsonArray{1})) == "an array");
  CHECK(typeName(QJsonDocument(QJsonObject{{"a", 1}})) == "an object");

  CHECK(json::convert<qint64>(QJsonValue(7), "n") == 7);
  bool threw = false;
  try {
    json::convert<qint64>(QJsonValue("seven"), "n");
  } catch (const json::failed&) {
    threw = true;
  }
  CHECK(threw);
  CHECK(json::convertWarn<qint64>(QJsonValue("seven"), "n", 5) == 5);
}

void perfProbes()
{
  // read once, so set before the first probe
  qputenv("MO2_REVAMPED_PERF", "1");
  CHECK(FluentPerf::enabled());
  kit::logHas("", true);
  {
    FluentPerf::Timer timer("work");
    timer.lap("step");
  }
  CHECK(kit::logHas("[perf] work / step:", false));
  CHECK(kit::logHas("[perf] work:"));
}

void prompts()
{
  namespace prompts = MOBase::RevampedPrompts;
  const QList<prompts::Choice> choices{{"First", 11, true}, {"Second", 12}};
  onDialog([](QDialog& d) {
    buttonNamed(d, "Second")->click();
  });
  CHECK(prompts::choose(nullptr, "title", "heading", "text", choices, -3) == 12);
  onDialog([](QDialog& d) {
    d.reject();
  });
  CHECK(prompts::choose(nullptr, "title", "heading", "text", choices, -3) == -3);

  // an error with details: shown and hidden again by their button
  bool shown = false, hidden = false;
  onDialog([&](QDialog& d) {
    auto* view   = d.findChild<QPlainTextEdit*>("promptDetails");
    auto* toggle = buttonNamed(d, "Details");
    CHECK(view != nullptr && toggle != nullptr);
    if (view && toggle) {
      CHECK(view->toPlainText() == "the details");
      toggle->click();
      shown = view->isVisible();
      toggle->click();
      hidden = !view->isVisible();
    }
    buttonNamed(d, "Close")->click();
  });
  prompts::showError(nullptr, "title", "heading", "text", "the details", "Details",
                     "Close");
  CHECK(shown && hidden);
  // and one without: no details button
  onDialog([](QDialog& d) {
    CHECK(buttonNamed(d, "Details") == nullptr);
    buttonNamed(d, "Close")->click();
  });
  prompts::showError(nullptr, "title", "heading", "text", {}, "Details", "Close");
}

void saveModes(const QString& dir)
{
  namespace saves = EldenRingSaveSettings;
  CHECK(saves::normalizeMode(" Global ") == "global");
  CHECK(saves::normalizeMode("nonsense") == saves::ProfileIsolated);
  CHECK(saves::normalizeMode("nonsense", "global") == "global");
  CHECK(!saves::hasProfileMode(dir));
  CHECK(!saves::writeProfileMode(dir, "nonsense"));
  CHECK(!saves::hasProfileMode(dir));
  CHECK(saves::writeProfileMode(dir, saves::InstanceShared));
  CHECK(saves::hasProfileMode(dir));
  CHECK(saves::readProfileMode(dir) == saves::InstanceShared);
}

void shellMemory()
{
  auto* memory = static_cast<wchar_t*>(::CoTaskMemAlloc(16));
  CHECK(memory != nullptr);
  env::CoTaskMemPtr<wchar_t*> owned(memory);
  owned.reset();
  CHECK(!owned);
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("headers");
  const QString dir = kit::scratch("headers");

  jsonNames();
  perfProbes();
  prompts();
  saveModes(dir);
  shellMemory();

  QDir(dir).removeRecursively();
  return kit::finish("headers_test");
}
