#pragma once

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace nxm
{
enum class ChromeFixResult
{
  Skipped,
  Applied,
  Failed
};

// Chrome may save new settings when the user closes it at the prompt.
// Only change the requested scheme in a fresh, complete copy of Local State.
template <typename Confirm>
ChromeFixResult enableChromeNxm(const QString& path, Confirm confirm)
{
  QJsonObject state;
  QJsonObject handlers;
  QJsonObject schemes;
  const auto read = [&] {
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) {
      return false;
    }
    const auto data = file.readAll();
    if (file.error() != QFileDevice::NoError) {
      return false;
    }
    state = QJsonDocument::fromJson(data).object();
    handlers = state.value("protocol_handler").toObject();
    const auto excluded = handlers.value("excluded_schemes");
    if (!excluded.isObject()) {
      return false;
    }
    schemes = excluded.toObject();
    const auto current = schemes.value("nxm");
    return current.isUndefined() || current.toBool();
  };
  if (!read() || !confirm() || !read()) {
    return ChromeFixResult::Skipped;
  }
  schemes["nxm"] = false;
  handlers["excluded_schemes"] = schemes;
  state["protocol_handler"] = handlers;
  const auto bytes = QJsonDocument(state).toJson();
  QSaveFile output(path);
  output.setDirectWriteFallback(false);
  if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() ||
      !output.commit()) {
    return ChromeFixResult::Failed;
  }
  return ChromeFixResult::Applied;
}
}  // namespace nxm
