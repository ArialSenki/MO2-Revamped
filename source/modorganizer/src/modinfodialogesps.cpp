#include "modinfodialogesps.h"
#include "modinfodialog.h"
#include "settings.h"
#include "ui_modinfodialog.h"
#include <log.h>
#include <report.h>
#include <QAbstractItemModel>
#include <QEvent>
#include <QLabel>
#include <QListView>

using namespace MOBase;

namespace
{

class EmptyListStateOverlay : public QObject
{
public:
  EmptyListStateOverlay(QListView* view, QString message)
      : QObject(view), m_view(view), m_label(new QLabel(view->viewport()))
  {
    m_label->setObjectName("modInfoEmptyListState");
    m_label->setAlignment(Qt::AlignCenter);
    m_label->setWordWrap(true);
    m_label->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_label->setText(std::move(message));

    view->viewport()->installEventFilter(this);
    if (auto* model = view->model()) {
      connect(model, &QAbstractItemModel::modelReset, this, [this] { refresh(); });
      connect(model, &QAbstractItemModel::rowsInserted, this, [this] { refresh(); });
      connect(model, &QAbstractItemModel::rowsRemoved, this, [this] { refresh(); });
    }

    refresh();
  }

protected:
  bool eventFilter(QObject* watched, QEvent* event) override
  {
    if (watched == m_view->viewport() && event->type() == QEvent::Resize) {
      m_label->setGeometry(m_view->viewport()->rect());
    }

    return QObject::eventFilter(watched, event);
  }

private:
  QListView* m_view;
  QLabel* m_label;

  void refresh()
  {
    m_label->setGeometry(m_view->viewport()->rect());
    const auto* model = m_view->model();
    m_label->setVisible(!model || model->rowCount() == 0);
    m_label->raise();
  }
};

}  // namespace

class ESPItem
{
public:
  ESPItem(QString rootPath, QString relativePath)
      : m_rootPath(std::move(rootPath)), m_active(false)
  {
    if (relativePath.contains('/') || relativePath.contains('\\')) {
      m_inactivePath = relativePath;
    } else {
      m_activePath = relativePath;
      m_active     = true;
    }

    pathChanged();
  }

  const QString& rootPath() const { return m_rootPath; }

  const QString& relativePath() const
  {
    if (m_active) {
      return m_activePath;
    } else {
      return m_inactivePath;
    }
  }

  const QString& filename() const { return m_filename; }

  const QString& activePath() const { return m_activePath; }

  const QString& inactivePath() const { return m_inactivePath; }

  const QFileInfo& fileInfo() const { return m_fileInfo; }

  bool isActive() const { return m_active; }

  bool activate(const QString& newName)
  {
    QDir root(m_rootPath);

    if (root.rename(m_inactivePath, newName)) {
      m_active     = true;
      m_activePath = newName;

      if (QFileInfo(m_inactivePath).fileName() != newName) {
        // file was renamed
        m_inactivePath = QFileInfo(m_inactivePath).path() + QDir::separator() + newName;
      }

      pathChanged();

      return true;
    }

    return false;
  }

  bool deactivate(const QString& newName)
  {
    QDir root(m_rootPath);

    if (root.rename(m_activePath, newName)) {
      m_active       = false;
      m_inactivePath = newName;
      pathChanged();
      return true;
    }

    return false;
  }

private:
  QString m_rootPath;
  QString m_activePath;
  QString m_inactivePath;
  QString m_filename;
  QFileInfo m_fileInfo;
  bool m_active;

  void pathChanged()
  {
    m_fileInfo.setFile(m_rootPath + QDir::separator() + relativePath());
    m_filename = m_fileInfo.fileName();
  }
};

class ESPListModel : public QAbstractItemModel
{
public:
  // each reset is a pair: Qt 6.8 and later warn about an end without a begin
  void clear()
  {
    beginResetModel();
    m_esps.clear();
    endResetModel();
  }

  QModelIndex index(int row, int col, const QModelIndex& = {}) const override
  {
    return createIndex(row, col);
  }

  QModelIndex parent(const QModelIndex&) const override { return {}; }

  int rowCount(const QModelIndex& = {}) const override
  {
    return static_cast<int>(m_esps.size());
  }

  int columnCount(const QModelIndex& = {}) const override { return 1; }

  QVariant data(const QModelIndex& index, int role) const override
  {
    if (role == Qt::DisplayRole) {
      if (auto* esp = getESP(index)) {
        return esp->filename();
      }
    }

    return {};
  }

  void add(ESPItem esp) { m_esps.emplace_back(std::move(esp)); }

  void addOne(ESPItem esp)
  {
    const auto i = m_esps.size();

    beginInsertRows({}, static_cast<int>(i), static_cast<int>(i));
    add(std::move(esp));
    endInsertRows();
  }

  bool removeRows(int row, int count, const QModelIndex& = {}) override
  {
    if (row < 0) {
      return false;
    }

    const auto start = static_cast<std::size_t>(row);
    if (count <= 0 || start >= m_esps.size()) {
      return false;
    }

    const auto end = std::min(start + static_cast<std::size_t>(count), m_esps.size());

    // the last row is inclusive: end is one past it
    beginRemoveRows({}, static_cast<int>(start), static_cast<int>(end) - 1);
    m_esps.erase(m_esps.begin() + start, m_esps.begin() + end);
    endRemoveRows();

    return true;
  }

  void finished()
  {
    beginResetModel();
    std::sort(m_esps.begin(), m_esps.end(), [](const auto& a, const auto& b) {
      return (naturalCompare(a.filename(), b.filename()) < 0);
    });

    endResetModel();
  }

  const ESPItem* getESP(const QModelIndex& index) const
  {
    const auto row = index.row();
    if (row < 0) {
      return nullptr;
    }

    const auto i = static_cast<std::size_t>(row);
    if (i >= m_esps.size()) {
      return nullptr;
    }

    return &m_esps[i];
  }

  ESPItem* getESP(const QModelIndex& index)
  {
    return const_cast<ESPItem*>(std::as_const(*this).getESP(index));
  }

private:
  std::deque<ESPItem> m_esps;
};

ESPsTab::ESPsTab(ModInfoDialogTabContext cx)
    : ModInfoDialogTab(std::move(cx)), m_inactiveModel(new ESPListModel),
      m_activeModel(new ESPListModel)
{
  ui->inactiveESPList->setModel(m_inactiveModel);
  ui->activeESPList->setModel(m_activeModel);

  new EmptyListStateOverlay(ui->inactiveESPList,
                            tr("No optional plugins in this mod."));
  new EmptyListStateOverlay(ui->activeESPList,
                            tr("No plugin files are available."));

  QObject::connect(ui->activateESP, &QToolButton::clicked, [&] {
    onActivate();
  });

  QObject::connect(ui->deactivateESP, &QToolButton::clicked, [&] {
    onDeactivate();
  });
}

void ESPsTab::clear()
{
  m_inactiveModel->clear();
  m_activeModel->clear();
  setHasData(false);
}

bool ESPsTab::feedFile(const QString& rootPath, const QString& fullPath)
{
  static const QString extensions[] = {".esp", ".esm", ".esl"};

  for (const auto& e : extensions) {
    if (fullPath.endsWith(e, Qt::CaseInsensitive)) {
      ESPItem esp(rootPath, fullPath.mid(rootPath.length() + 1));

      if (esp.isActive()) {
        m_activeModel->add(std::move(esp));
      } else {
        m_inactiveModel->add(std::move(esp));
      }

      return true;
    }
  }

  return false;
}

void ESPsTab::update()
{
  m_inactiveModel->finished();
  m_activeModel->finished();

  setHasData(m_inactiveModel->rowCount() > 0 || m_activeModel->rowCount() > 0);
}

void ESPsTab::saveState(Settings& s)
{
  s.geometry().saveState(ui->ESPsSplitter);
}

void ESPsTab::restoreState(const Settings& s)
{
  s.geometry().restoreState(ui->ESPsSplitter);
}

void ESPsTab::onActivate()
{
  const auto index = ui->inactiveESPList->currentIndex();
  if (!index.isValid()) {
    return;
  }

  auto* esp = m_inactiveModel->getESP(index);
  if (!esp) {
    return;
  }

  if (esp->isActive()) {
    log::warn("ESPsTab::onActive(): item is already active");
    return;
  }

  QDir root(esp->rootPath());
  const QFileInfo file(esp->fileInfo());

  QString newName = file.fileName();

  while (root.exists(newName)) {
    bool okClicked = false;

    newName = QInputDialog::getText(
        parentWidget(), QObject::tr("File exists"),
        QObject::tr("A file with that name exists, please enter a new one"),
        QLineEdit::Normal, file.fileName(), &okClicked);

    if (!okClicked) {
      return;
    }

    // MO2 Revamped: a name, not a path: "..\x.esp" moved the plugin out of
    // the mod, "sub/x.esp" into a folder that isn't there
    newName = newName.trimmed();
    if (newName.isEmpty() || newName.contains(QLatin1Char('/')) ||
        newName.contains(QLatin1Char('\\')) || newName == QStringLiteral(".") ||
        newName == QStringLiteral("..")) {
      newName = file.fileName();
    }
  }

  if (esp->activate(newName)) {
    // copy esp, original will be destroyed
    auto copy = *esp;
    m_cameFrom.insert(copy.fileInfo().absoluteFilePath().toLower(), copy.inactivePath());
    m_inactiveModel->removeRow(index.row());
    m_activeModel->addOne(std::move(copy));
    selectRow(ui->inactiveESPList, index.row());
    // MO2 Revamped: the plugin list and the conflicts follow; a mod reached
    // with Next or "Go to" stayed stale until a manual refresh
    emitOriginModified();
  } else {
    reportError(QObject::tr("Failed to move file"));
  }
}

void ESPsTab::onDeactivate()
{
  const auto index = ui->activeESPList->currentIndex();
  if (!index.isValid()) {
    return;
  }

  auto* esp = m_activeModel->getESP(index);
  if (!esp) {
    return;
  }

  if (!esp->isActive()) {
    log::warn("ESPsTab::onDeactivate(): item is already inactive");
    return;
  }

  QDir root(esp->rootPath());

  // if we moved the file from optional to active in this session, we move the
  // file back to where it came from. Otherwise, it is moved to the new folder
  // "optional"

  const QString active = esp->fileInfo().absoluteFilePath().toLower();
  QString newName      = m_cameFrom.value(active);

  if (newName.isEmpty() || root.exists(newName) ||
      !root.exists(QFileInfo(newName).path())) {
    if (!root.exists("optional")) {
      if (!root.mkdir("optional")) {
        reportError(QObject::tr("Failed to create directory \"optional\""));
        return;
      }
    }

    newName = QString("optional") + QDir::separator() + esp->fileInfo().fileName();
  }

  if (esp->deactivate(newName)) {
    // copy esp, original will be destroyed
    auto copy = *esp;
    m_cameFrom.remove(active);

    m_activeModel->removeRow(index.row());
    m_inactiveModel->addOne(std::move(copy));
    selectRow(ui->activeESPList, index.row());
    emitOriginModified();
  } else {
    reportError(QObject::tr("Failed to move file"));
  }
}

void ESPsTab::selectRow(QListView* list, int row)
{
  const auto* model = list->model();
  const auto count  = model->rowCount();
  if (count == 0) {
    return;
  }

  if (row >= count) {
    list->setCurrentIndex(model->index(count - 1, 0));
  } else {
    list->setCurrentIndex(model->index(row, 0));
  }
}
