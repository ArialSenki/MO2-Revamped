#pragma once

#include "profile.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStringList>

// Drafts belong to the profile directory, never to the mods or the instance.
// No priorities, row numbers, check marks or translated labels go to disk.
class LegacyModDestinations
{
public:
  static QString fileName() { return QStringLiteral("legacy-mod-destinations.json"); }

  explicit LegacyModDestinations(const QDir& directory)
      : m_path(directory.filePath(fileName())), m_original(read()),
        m_choices(m_original.value_or(QJsonObject{}))
  {}

  int restore(const Profile::LegacyReview::Row& row,
              const std::vector<Profile::LegacyReview::Target>& targets) const
  {
    const auto value = m_choices.value(row.name.toCaseFolded());
    if (value.isUndefined()) {
      return row.suggestion;
    }
    if (value.isString()) {
      // The ungrouped position has an empty name. It is only offered in
      // ascending order. Never substitute another target when one is absent.
      const auto name = value.toString();
      for (size_t i = 0; i < targets.size(); ++i) {
        if (targets[i].separator.compare(name, Qt::CaseInsensitive) == 0) {
          return static_cast<int>(i);
        }
      }
    }
    return -1;
  }

  void choose(const Profile::LegacyReview::Row& row,
              const std::vector<Profile::LegacyReview::Target>& targets, int target)
  {
    const auto key = row.name.toCaseFolded();
    if (target == row.suggestion) {
      m_choices.remove(key);
    } else if (target < 0) {
      // Explicitly clearing a suggestion is different from accepting it.
      m_choices.insert(key, QJsonValue::Null);
    } else {
      m_choices.insert(key, targets.at(target).separator);
    }
  }

  void forget(const QString& name) { m_choices.remove(name.toCaseFolded()); }

  bool canReset() const
  {
    return m_original && (!m_original->isEmpty() || !m_choices.isEmpty());
  }

  bool canReset(const QString& name) const
  {
    const auto key = name.toCaseFolded();
    return m_original && (m_original->contains(key) || m_choices.contains(key));
  }

  // Commit only the requested removals. Other edits stay in the open draft
  // until the preview closes, even if they differ from the saved choices.
  bool resetChecked(const QStringList& names)
  {
    if (!m_original || names.isEmpty()) {
      return false;
    }
    auto saved = *m_original;
    auto draft = m_choices;
    QJsonObject removed;
    for (const auto& name : names) {
      const auto key = name.toCaseFolded();
      saved.remove(key);
      if (draft.contains(key)) {
        removed.insert(key, draft.take(key));
      }
    }
    return commitReset(saved, draft, removed);
  }

  // Include hidden and no longer installed mods in a full reset.
  bool reset() { return commitReset({}, {}, m_choices); }

  bool canUndoReset() const { return m_lastReset.has_value(); }

  bool undoWouldReplaceChoices() const
  {
    if (m_lastReset) {
      const auto& removed = m_lastReset->removed;
      for (auto it = removed.begin(); it != removed.end(); ++it) {
        const auto current = m_choices.value(it.key());
        if (!current.isUndefined() && current != it.value()) {
          return true;
        }
      }
    }
    return false;
  }

  bool undoReset()
  {
    if (!m_lastReset || !write(m_lastReset->saved)) {
      return false;
    }
    // Restore the file and draft separately. Unrelated edits made after
    // resetting stay in the draft and are saved normally on close.
    m_original = m_lastReset->saved;
    const auto& removed = m_lastReset->removed;
    for (auto it = removed.begin(); it != removed.end(); ++it) {
      m_choices.insert(it.key(), it.value());
    }
    m_lastReset.reset();
    return true;
  }

  bool save()
  {
    if (m_choices != m_original.value_or(QJsonObject{})) {
      if (!write(m_choices)) {
        return false;
      }
      m_original = m_choices;
    }
    m_lastReset.reset();
    return true;
  }

private:
  // One level of undo, owned by this profile's open preview only.
  struct Reset
  {
    QJsonObject saved;
    QJsonObject removed;
  };

  bool commitReset(const QJsonObject& saved, const QJsonObject& draft,
                   const QJsonObject& removed)
  {
    if (!write(saved)) {
      return false;
    }
    m_lastReset = Reset{*m_original, removed};
    m_original = saved;
    m_choices = draft;
    return true;
  }

  bool write(const QJsonObject& choices) const
  {
    QLockFile lock(m_path + ".lock");
    if (!m_original || !lock.tryLock(0) || read() != m_original) {
      return false;
    }
    if (choices == *m_original) {
      return true;  // A local edit was reset before any file was created.
    }
    const QFileInfo file(m_path);
    if (file.exists() && !file.isWritable()) {
      return false;
    }
    const auto data = QJsonDocument(QJsonObject{{"version", 1}, {"destinations", choices}})
                          .toJson(QJsonDocument::Compact);
    QSaveFile out(m_path);
    return out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit();
  }

  std::optional<QJsonObject> read() const
  {
    const QFileInfo info(m_path);
    if (info.isSymLink()) {
      return std::nullopt;
    }
    if (!info.exists()) {
      return QJsonObject{};
    }
    QFile file(m_path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly)) {
      return std::nullopt;
    }
    const auto object = QJsonDocument::fromJson(file.readAll()).object();
    const auto choices = object.value("destinations");
    if (file.error() != QFileDevice::NoError || object.value("version").toInt() != 1 ||
        !choices.isObject()) {
      return std::nullopt;
    }
    const auto result = choices.toObject();
    for (const auto& value : result) {
      if (!value.isString() && !value.isNull()) {
        return std::nullopt;
      }
    }
    return result;
  }

  QString m_path;
  std::optional<QJsonObject> m_original;
  QJsonObject m_choices;
  std::optional<Reset> m_lastReset;
};
