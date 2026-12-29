#include "modinfodialogtextfiles.h"
#include <QPersistentModelIndex>
#include <QSignalBlocker>
#include <QTimer>
#include "modinfodialog.h"
#include "settings.h"
#include "ui_modinfodialog.h"
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>

class FileListModel : public QAbstractItemModel
{
public:
  // each reset is a pair: Qt 6.8 and later warn about an end without a begin
  void clear()
  {
    beginResetModel();
    m_files.clear();
    endResetModel();
  }

  QModelIndex index(int row, int col, const QModelIndex& = {}) const override
  {
    return createIndex(row, col);
  }

  QModelIndex parent(const QModelIndex&) const override { return {}; }

  int rowCount(const QModelIndex& index = {}) const override
  {
    // no child nodes
    if (index.isValid())
      return 0;

    return static_cast<int>(m_files.size());
  }

  int columnCount(const QModelIndex& = {}) const override { return 1; }

  QVariant data(const QModelIndex& index, int role) const override
  {
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
      const auto row = index.row();
      if (row < 0) {
        return {};
      }

      const auto i = static_cast<std::size_t>(row);
      if (i >= m_files.size()) {
        return {};
      }

      return m_files[i].text;
    }

    return {};
  }

  void add(const QString& rootPath, QString fullPath)
  {
    QString text = fullPath.mid(rootPath.length() + 1);
    m_files.emplace_back(std::move(fullPath), std::move(text));
  }

  void finished()
  {
    beginResetModel();
    std::sort(m_files.begin(), m_files.end(), [](const auto& a, const auto& b) {
      return (naturalCompare(a.text, b.text) < 0);
    });

    endResetModel();
  }

  QString fullPath(const QModelIndex& index) const
  {
    const auto row = index.row();
    if (row < 0) {
      return {};
    }

    const auto i = static_cast<std::size_t>(row);
    if (i >= m_files.size()) {
      return {};
    }

    return m_files[i].fullPath;
  }

private:
  struct File
  {
    QString fullPath;
    QString text;

    File(QString fp, QString t) : fullPath(std::move(fp)), text(std::move(t)) {}
  };

  std::deque<File> m_files;
};

GenericFilesTab::GenericFilesTab(ModInfoDialogTabContext cx, QListView* list,
                                 QSplitter* sp, TextEditor* e, QLineEdit* filter)
    : ModInfoDialogTab(std::move(cx)), m_list(list), m_editor(e), m_splitter(sp),
      m_model(new FileListModel)
{
  m_list->setModel(m_model);
  m_editor->setupToolbar();

  m_splitter->setSizes({200, 1});
  m_splitter->setStretchFactor(0, 0);
  m_splitter->setStretchFactor(1, 1);

  m_filter.setEdit(filter);
  m_filter.setList(m_list);

  // Neither setModel() nor setSourceModel() takes ownership.
  m_filter.proxyModel()->setParent(this);
  m_model->setParent(m_filter.proxyModel());

  // Filtering can move Qt's current row to the next visible file. This
  // is a search, not an instruction to save or discard the current buffer.
  connect(&m_filter, &FilterWidget::aboutToChange, this, [this] {
    m_filtering = true;
  });
  connect(&m_filter, &FilterWidget::changed, this, [this] {
    // When the open file is hidden, leave the results unselected. Clearing
    // the filter restores the right row without losing the undo history.
    m_list->selectionModel()->setCurrentIndex(m_filter.mapFromSource(m_openFile),
                                               QItemSelectionModel::ClearAndSelect);
    m_filtering = false;
  });
  connect(m_list->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
          [this](const auto& current, const auto& previous) {
            if (!m_filtering) {
              onSelection(current, previous);
            }
          });
}

void GenericFilesTab::clear()
{
  m_model->clear();
  select({});
  setHasData(false);
}

bool GenericFilesTab::canClose()
{
  if (!m_editor->dirty()) {
    return true;
  }

  setFocus();

  const int res = QMessageBox::question(
      parentWidget(), QObject::tr("Save changes?"),
      QFile::exists(m_editor->filename())
          ? QObject::tr("Save changes to \"%1\"?").arg(m_editor->filename())
          : QObject::tr("\"%1\" no longer exists. Save your changes as a new file?")
                .arg(m_editor->filename()),
      QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);

  if (res == QMessageBox::Cancel) {
    return false;
  }

  if (res == QMessageBox::Yes && !m_editor->save()) {
    return false;
  }

  return true;
}

bool GenericFilesTab::feedFile(const QString& rootPath, const QString& fullPath)
{
  if (wantsFile(rootPath, fullPath)) {
    m_model->add(rootPath, fullPath);
    return true;
  }

  return false;
}

void GenericFilesTab::update()
{
  m_model->finished();
  setHasData(m_model->rowCount() > 0);

  // opens a file right away instead of an empty editor, the readme first
  auto* model = m_list->model();
  if (!m_list->currentIndex().isValid() && model != nullptr && model->rowCount() > 0) {
    // a huge log would freeze the dialog each time it updates: those wait
    // until they are picked
    constexpr qint64 AutoOpenLimit = 2 * 1024 * 1024;
    const auto openable = [&](const QModelIndex& index) {
      return QFileInfo(m_model->fullPath(m_filter.mapToSource(index))).size() <=
             AutoOpenLimit;
    };

    QModelIndex first;
    for (int row = 0; row < model->rowCount(); ++row) {
      const QModelIndex index = model->index(row, 0);
      const bool readme =
          index.data().toString().contains(QStringLiteral("readme"), Qt::CaseInsensitive);
      if ((readme || !first.isValid()) && openable(index)) {
        first = index;
        if (readme) {
          break;
        }
      }
    }
    if (first.isValid()) {
      m_list->selectionModel()->setCurrentIndex(first, QItemSelectionModel::ClearAndSelect);
    }
  }
}

void GenericFilesTab::saveState(Settings& s)
{
  s.geometry().saveState(m_splitter);
}

void GenericFilesTab::restoreState(const Settings& s)
{
  s.geometry().restoreState(m_splitter);
}

void GenericFilesTab::onSelection(const QModelIndex& current,
                                  const QModelIndex& previous)
{
  if (!canClose()) {
    // MO2 Revamped: Cancel on "save changes?" left the new file highlighted
    // while the editor still showed the old one (and a click on it did nothing);
    // the old one becomes current again once this change is over
    const QPersistentModelIndex back(previous);
    const QPersistentModelIndex attempted(current);
    QTimer::singleShot(0, this, [this, back, attempted] {
      // A filter can hide the open file, in which case back is invalid
      // and the cancelled selection has to be cleared.
      if (attempted.isValid() && m_list->currentIndex() == attempted) {
        QSignalBlocker blocker(m_list->selectionModel());
        m_list->selectionModel()->setCurrentIndex(
            back, QItemSelectionModel::ClearAndSelect);
        m_list->viewport()->update();
      }
    });
    return;
  }

  select(current);
}

void GenericFilesTab::select(const QModelIndex& index)
{
  m_openFile = m_filter.mapToSource(index);
  if (!m_openFile.isValid()) {
    m_editor->clear();
    m_editor->setEnabled(false);
    return;
  }

  m_editor->setEnabled(true);
  m_editor->load(m_model->fullPath(m_openFile));
}

TextFilesTab::TextFilesTab(ModInfoDialogTabContext cx)
    : GenericFilesTab(cx, cx.ui->textFileList, cx.ui->tabTextSplitter,
                      cx.ui->textFileEditor, cx.ui->textFileFilter)
{}

bool TextFilesTab::wantsFile(const QString& rootPath, const QString& fullPath) const
{
  static const QString extensions[] = {".txt", ".json", ".cfg", ".log", ".toml"};

  for (const auto& e : extensions) {
    if (fullPath.endsWith(e, Qt::CaseInsensitive)) {
      return true;
    }
  }

  return false;
}

IniFilesTab::IniFilesTab(ModInfoDialogTabContext cx)
    : GenericFilesTab(cx, cx.ui->iniFileList, cx.ui->tabIniSplitter,
                      cx.ui->iniFileEditor, cx.ui->iniFileFilter)
{}

bool IniFilesTab::wantsFile(const QString& rootPath, const QString& fullPath) const
{
  static const QString extensions[] = {".ini"};
  static const QString meta("meta.ini");

  // MO2 Revamped: only MO2's own meta.ini, in the mod's folder and in any case, is
  // left out; "Skymeta.ini" and a meta.ini in a subfolder were left out too, and
  // "Meta.ini" was shown for editing while MO2 writes it
  const QString relative = fullPath.mid(rootPath.length() + 1);
  if (relative.compare(meta, Qt::CaseInsensitive) == 0) {
    return false;
  }

  for (const auto& e : extensions) {
    if (fullPath.endsWith(e, Qt::CaseInsensitive)) {
      return true;
    }
  }

  return false;
}
