#include "MainWindow.h"

#include "ArticleView.h"
#include "FeedTree.h"
#include "Opml.h"
#include "PageBuilder.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QVBoxLayout>

CMainWindow::CMainWindow(QSettings& settings, const CConfig& config, CDatabase& db, QWidget* pParent)
    : QMainWindow(pParent)
    , m_settings(settings)
    , m_config(config)
    , m_db(db)
    , m_updater(db)
{
    const QString sStateDir = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)).filePath(QStringLiteral("mkProjects"));
    QDir().mkpath(sStateDir);
    m_pState = std::make_unique<QSettings>(QDir(sStateDir).filePath(QStringLiteral("mkRssReader_state.conf")), QSettings::IniFormat);

    m_pSplitter = new QSplitter(this);
    m_pSplitter->setChildrenCollapsible(false);
    m_pTree = new CFeedTree(m_db);
    m_pSplitter->addWidget(m_pTree);

    auto* pRight = new QWidget();
    auto* pLayout = new QVBoxLayout(pRight);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(0);
    m_pSearchEdit = new QLineEdit();
    m_pSearchEdit->setPlaceholderText(tr("Search in the selected feeds"));
    m_pSearchEdit->hide();
    pLayout->addWidget(m_pSearchEdit);
    m_pView = new CArticleView();
    pLayout->addWidget(m_pView, 1);
    m_pSplitter->addWidget(pRight);
    m_pSplitter->setStretchFactor(0, 0);
    m_pSplitter->setStretchFactor(1, 1);
    setCentralWidget(m_pSplitter);

    m_pStatusLabel = new QLabel();
    statusBar()->addWidget(m_pStatusLabel, 1);

    CreateMenus();
    LoadStyle();

    connect(m_pTree, &CFeedTree::SelectionChanged, this, &CMainWindow::RefreshList);
    connect(m_pTree, &QWidget::customContextMenuRequested, this, [this](const QPoint& pt) {
        m_pFeedMenu->exec(m_pTree->viewport()->mapToGlobal(pt));
    });
    connect(m_pView, &CArticleView::CommandRequested, this, &CMainWindow::OnPageCommand);
    connect(m_pView, &CArticleView::LinkRequested, this, &CMainWindow::OpenLink);

    m_searchTimer.setSingleShot(true);
    m_searchTimer.setInterval(250);
    connect(m_pSearchEdit, &QLineEdit::textChanged, &m_searchTimer, qOverload<>(&QTimer::start));
    connect(&m_searchTimer, &QTimer::timeout, this, &CMainWindow::RefreshList);
    m_openTimer.setSingleShot(true);
    m_openTimer.setInterval(300);
    connect(&m_openTimer, &QTimer::timeout, this, &CMainWindow::OpenPendingFiles);
    auto* pEscape = new QShortcut(Qt::Key_Escape, this);
    connect(pEscape, &QShortcut::activated, this, &CMainWindow::HideSearch);

    connect(&m_updater, &CFeedUpdater::Progress, this, [this](int nDone, int nTotal) {
        m_pStatusLabel->setText(tr("Updating feeds: %1 of %2").arg(nDone).arg(nTotal));
    });
    connect(&m_updater, &CFeedUpdater::StateChanged, m_pTree, &CFeedTree::SetUpdateState);
    connect(&m_updater, &CFeedUpdater::FeedFinished, this, &CMainWindow::UpdateCounts);
    connect(&m_updater, &CFeedUpdater::Finished, this, &CMainWindow::OnUpdateFinished);

    RestoreWindow();
}

void CMainWindow::Start()
{
    m_pTree->Reload();
    m_pTree->Select(CFeedTree::EType(m_pState->value(QStringLiteral("View/SelectedType"), 0).toInt()),
                    m_pState->value(QStringLiteral("View/SelectedId"), 0).toLongLong());
    m_pTree->setFocus();
    RefreshList();
    UpdateAll();
}

// =============================================================================================== Window

void CMainWindow::CreateMenus()
{
    const auto Add = [this](QMenu* pMenu, const QString& sText, const QKeySequence& key, auto fnAction) {
        QAction* pAction = pMenu->addAction(sText, key, this, fnAction);
        addAction(pAction);     // the shortcut must work with a hidden menu bar, too
        return pAction;
    };

    QMenu* pFile = menuBar()->addMenu(tr("&File"));
    Add(pFile, tr("&Update All Feeds"), Qt::Key_F5, [this]() { UpdateAll(); });
    Add(pFile, tr("&Add Feed…"), QKeySequence(Qt::CTRL | Qt::Key_N), [this]() { AddFeed(); });
    Add(pFile, tr("Add &Group…"), {}, [this]() { AddGroup(); });
    pFile->addSeparator();
    Add(pFile, tr("&Import OPML…"), {}, [this]() { ImportOpml(); });
    Add(pFile, tr("&Export OPML…"), {}, [this]() { ExportOpml(); });
    pFile->addSeparator();
    Add(pFile, tr("&Settings…"), {}, [this]() { ShowSettings(); });
    Add(pFile, tr("&Quit"), QKeySequence(Qt::CTRL | Qt::Key_Q), [this]() { close(); });

    // Also the context menu of the tree
    m_pFeedMenu = menuBar()->addMenu(tr("F&eed"));
    Add(m_pFeedMenu, tr("&Update"), QKeySequence(Qt::CTRL | Qt::Key_F5), [this]() {
        QList<qint64> aFeeds = m_pTree->CurrentFeeds();
        aFeeds.removeAll(0);
        if (m_pTree->CurrentType() == CFeedTree::EType::Root)
            UpdateAll();
        else
            m_updater.Update(aFeeds);
    });
    Add(m_pFeedMenu, tr("Mark as &Read"), QKeySequence(Qt::CTRL | Qt::Key_R), [this]() { MarkFeedRead(true); });
    Add(m_pFeedMenu, tr("Mark as U&nread"), {}, [this]() { MarkFeedRead(false); });
    m_pFeedMenu->addSeparator();
    Add(m_pFeedMenu, tr("Open &Website"), {}, [this]() {
        if (m_pTree->CurrentType() == CFeedTree::EType::Feed)
            OpenLink(QUrl(m_db.Feed(m_pTree->CurrentId()).sWebsite));
    });
    Add(m_pFeedMenu, tr("&Edit…"), Qt::Key_F2, [this]() { EditCurrent(); });
    Add(m_pFeedMenu, tr("&Delete…"), {}, [this]() { DeleteCurrent(); });

    QMenu* pGo = menuBar()->addMenu(tr("&Articles"));
    Add(pGo, tr("&Next Feed with Unread Articles"), Qt::Key_F7, [this]() { NextUnread(true); });
    Add(pGo, tr("Ne&xt Page"), QKeySequence(Qt::CTRL | Qt::Key_PageDown), [this]() { GoToPage(EPage::Next); });
    Add(pGo, tr("&Previous Page"), QKeySequence(Qt::CTRL | Qt::Key_PageUp), [this]() { GoToPage(EPage::Previous); });
    pGo->addSeparator();
    Add(pGo, tr("&Mark Page as Read"), QKeySequence(Qt::CTRL | Qt::Key_M), [this]() { MarkPageRead(); });
    Add(pGo, tr("Mark &All Feeds as Read…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G), [this]() { MarkAllRead(); });
    pGo->addSeparator();
    Add(pGo, tr("&Search"), QKeySequence(Qt::CTRL | Qt::Key_F), [this]() { ShowSearch(); });

    QMenu* pView = menuBar()->addMenu(tr("&View"));
    m_pUnreadOnlyAction = Add(pView, tr("&Unread Articles Only"), QKeySequence(Qt::CTRL | Qt::Key_U), [this]() { RefreshList(); });
    m_pUnreadOnlyAction->setCheckable(true);
    QAction* pImages = Add(pView, tr("&Images"), {}, [this](bool bChecked) {
        m_config.bShowImages = bChecked;
        m_config.Save(m_settings);
        ShowPage();
    });
    pImages->setCheckable(true);
    pImages->setChecked(m_config.bShowImages);
    pView->addSeparator();
    Add(pView, tr("Feed &Tree"), Qt::Key_F12, [this]() { m_pTree->setVisible(!m_pTree->isVisible()); });
    Add(pView, tr("&Focus Feed Tree"), Qt::Key_F6, [this]() {
        m_pTree->show();
        m_pTree->setFocus();
    });
    QAction* pStatus = Add(pView, tr("Status &Bar"), {}, [this](bool bChecked) {
        statusBar()->setVisible(bChecked);
        m_pState->setValue(QStringLiteral("Window/StatusBar"), bChecked);
    });
    pStatus->setCheckable(true);
    pStatus->setChecked(m_pState->value(QStringLiteral("Window/StatusBar"), true).toBool());
    statusBar()->setVisible(pStatus->isChecked());
    pView->addSeparator();
    Add(pView, tr("Zoom &In"), QKeySequence(Qt::CTRL | Qt::Key_Plus), [this]() { m_pView->setZoomFactor(qMin(m_pView->zoomFactor() + 0.1, 4.0)); });
    Add(pView, tr("Zoom &Out"), QKeySequence(Qt::CTRL | Qt::Key_Minus), [this]() { m_pView->setZoomFactor(qMax(m_pView->zoomFactor() - 0.1, 0.4)); });
    Add(pView, tr("&Normal Size"), QKeySequence(Qt::CTRL | Qt::Key_0), [this]() { m_pView->setZoomFactor(1.0); });
}

void CMainWindow::RestoreWindow()
{
    m_pUnreadOnlyAction->setChecked(m_pState->value(QStringLiteral("View/UnreadOnly"), true).toBool());
    m_pView->setZoomFactor(qBound(0.4, m_pState->value(QStringLiteral("View/Zoom"), 1.0).toDouble(), 4.0));
    if (!restoreGeometry(m_pState->value(QStringLiteral("Window/Geometry")).toByteArray()))
        resize(1280, 860);
    if (!m_pSplitter->restoreState(m_pState->value(QStringLiteral("Window/Splitter")).toByteArray()))
        m_pSplitter->setSizes({ 250, 1030 });
}

void CMainWindow::SaveState()
{
    m_pState->setValue(QStringLiteral("Window/Geometry"), saveGeometry());
    if (m_pTree->isVisible())
        m_pState->setValue(QStringLiteral("Window/Splitter"), m_pSplitter->saveState());
    m_pState->setValue(QStringLiteral("View/UnreadOnly"), m_pUnreadOnlyAction->isChecked());
    m_pState->setValue(QStringLiteral("View/Zoom"), m_pView->zoomFactor());
    m_pState->setValue(QStringLiteral("View/SelectedType"), int(m_pTree->CurrentType()));
    m_pState->setValue(QStringLiteral("View/SelectedId"), m_pTree->CurrentId());
    m_pState->sync();
}

void CMainWindow::closeEvent(QCloseEvent* pEvent)
{
    SaveState();
    QMainWindow::closeEvent(pEvent);
}

// An own style replaces the built-in one completely: ~/.config/mkProjects/mkRssReader.css
void CMainWindow::LoadStyle()
{
    for (const QString& sPath : { QFileInfo(m_settings.fileName()).dir().filePath(QStringLiteral("mkRssReader.css")), QStringLiteral(":/style/default.css") }) {
        QFile file(sPath);
        if (file.open(QIODevice::ReadOnly)) {
            m_sStyle = QString::fromUtf8(file.readAll());
            return;
        }
    }
}

// =============================================================================================== Article pages

int CMainWindow::PageCount() const
{
    return qMax(1, int((m_aArticles.size() + m_config.nPageSize - 1) / m_config.nPageSize));
}

QList<qint64> CMainWindow::PageArticles() const
{
    return m_aArticles.mid(qsizetype(m_nPage) * m_config.nPageSize, m_config.nPageSize);
}

void CMainWindow::RefreshList()
{
    m_aArticles = m_db.ArticleIds(m_pTree->CurrentFeeds(), m_pUnreadOnlyAction->isChecked(), m_pSearchEdit->isVisible() ? m_pSearchEdit->text() : QString());
    m_nPage = 0;
    ShowPage();
    UpdateCounts();
}

void CMainWindow::ShowPage()
{
    SPageInfo info;
    info.nPage = m_nPage;
    info.nPages = PageCount();
    info.bShowFeedNames = m_pTree->CurrentType() != CFeedTree::EType::Feed;
    info.bShowImages = m_config.bShowImages;
    info.bUnreadOnly = m_pUnreadOnlyAction->isChecked();
    info.bSearching = m_pSearchEdit->isVisible() && !m_pSearchEdit->text().trimmed().isEmpty();
    info.sStyle = m_sStyle;
    m_pView->ShowPage(PageBuilder::Build(m_db.Articles(PageArticles()), info));
}

void CMainWindow::GoToPage(EPage ePage)
{
    // Whoever goes on has read the page
    if (ePage == EPage::Next || ePage == EPage::Last)
        MarkPageRead();

    if (ePage == EPage::Next && m_nPage + 1 >= PageCount()) {
        NextUnread(false);
        return;
    }
    const int nOld = m_nPage;
    switch (ePage) {
        case EPage::First:    m_nPage = 0; break;
        case EPage::Previous: m_nPage = qMax(0, m_nPage - 1); break;
        case EPage::Next:     ++m_nPage; break;
        case EPage::Last:     m_nPage = PageCount() - 1; break;
    }
    if (m_nPage != nOld)
        ShowPage();
}

void CMainWindow::UpdateCounts()
{
    m_pTree->UpdateFeeds();
    const int nUnread = m_pTree->TotalUnread();
    const QString sName = m_pTree->CurrentName();
    setWindowTitle(nUnread ? QStringLiteral("%1 – mkRssReader (%2)").arg(sName, QString::number(nUnread)) : QStringLiteral("%1 – mkRssReader").arg(sName));
}

void CMainWindow::OnPageCommand(const QString& sCommand)
{
    if (sCommand == QLatin1String("first"))
        GoToPage(EPage::First);
    else if (sCommand == QLatin1String("previous"))
        GoToPage(EPage::Previous);
    else if (sCommand == QLatin1String("next"))
        GoToPage(EPage::Next);
    else if (sCommand == QLatin1String("last"))
        GoToPage(EPage::Last);
    else if (sCommand == QLatin1String("showall")) {
        m_pUnreadOnlyAction->setChecked(false);
        RefreshList();
    }
    else if (sCommand.startsWith(QLatin1String("toggle/"))) {
        const qint64 nArticle = sCommand.mid(7).toLongLong();
        const QList<SArticle> aArticles = m_db.Articles({ nArticle });
        if (aArticles.isEmpty())
            return;
        const bool bRead = !aArticles.first().bRead;
        m_db.SetRead({ nArticle }, bRead);
        m_pView->SetArticleRead(nArticle, bRead);
        UpdateCounts();
    }
}

// As in mkMangaBrowser: QDesktopServices may ask the desktop portal, which ignores the default applications
void CMainWindow::OpenLink(const QUrl& url)
{
    const QString sScheme = url.scheme();
    if (sScheme != QLatin1String("http") && sScheme != QLatin1String("https") && sScheme != QLatin1String("mailto"))
        return;
    if (!QProcess::startDetached(QStringLiteral("xdg-open"), { url.toString(QUrl::FullyEncoded) }))
        QDesktopServices::openUrl(url);
}

void CMainWindow::MarkPageRead()
{
    const QList<qint64> aIds = PageArticles();
    m_db.SetRead(aIds, true);
    for (const qint64 nId : aIds)
        m_pView->SetArticleRead(nId, true);
    UpdateCounts();
}

void CMainWindow::MarkFeedRead(bool bRead)
{
    m_db.SetFeedsRead(m_pTree->CurrentFeeds(), bRead);
    for (const qint64 nId : PageArticles())
        m_pView->SetArticleRead(nId, bRead);
    UpdateCounts();
}

void CMainWindow::MarkAllRead()
{
    if (QMessageBox::question(this, tr("Mark All as Read"), tr("Mark the articles of all feeds as read?")) != QMessageBox::Yes)
        return;
    m_db.SetFeedsRead({}, true);
    for (const qint64 nId : PageArticles())
        m_pView->SetArticleRead(nId, true);
    UpdateCounts();
}

void CMainWindow::NextUnread(bool bMarkRead)
{
    if (bMarkRead && m_pTree->CurrentType() == CFeedTree::EType::Feed)
        MarkFeedRead(true);
    if (m_pTree->SelectNextUnread())
        return;
    statusBar()->showMessage(tr("No more unread articles"), 4000);
    // The articles just marked as read no longer belong here
    if (m_pUnreadOnlyAction->isChecked())
        RefreshList();
}

// =============================================================================================== Feeds

void CMainWindow::UpdateAll()
{
    QList<qint64> aFeeds;
    for (const SFeed& feed : m_db.Feeds())
        aFeeds.append(feed.nId);
    m_updater.Update(aFeeds);
}

void CMainWindow::OnUpdateFinished(int nNew, int nFailed)
{
    QString sText = tr("%n new article(s)", nullptr, nNew);
    if (nFailed)
        sText += QStringLiteral(", ") + tr("%n feed(s) with errors", nullptr, nFailed);
    m_pStatusLabel->setText(QStringLiteral("%1 – %2").arg(QLocale().toString(QTime::currentTime(), QLocale::ShortFormat), sText));
    UpdateCounts();
    // Nobody is reading on an empty page; any other page stays as it is
    if (nNew && m_aArticles.isEmpty())
        RefreshList();
}

qint64 CMainWindow::CurrentGroup()
{
    switch (m_pTree->CurrentType()) {
        case CFeedTree::EType::Group: return m_pTree->CurrentId();
        case CFeedTree::EType::Feed:  return m_db.Feed(m_pTree->CurrentId()).nGroup;
        default:                      return 0;
    }
}

void CMainWindow::AddFeed()
{
    const QString sClipboard = QApplication::clipboard()->text().trimmed();
    bool bOk = false;
    QString sUrl = QInputDialog::getText(this, tr("Add Feed"), tr("Address of the feed or of the website:"), QLineEdit::Normal,
                                         sClipboard.startsWith(QLatin1String("http")) && !sClipboard.contains(QLatin1Char('\n')) ? sClipboard : QString(), &bOk).trimmed();
    if (!bOk || sUrl.isEmpty())
        return;
    if (sUrl.startsWith(QLatin1String("feed:")))
        sUrl = sUrl.mid(sUrl.startsWith(QLatin1String("feed://")) ? 7 : 5);
    if (!sUrl.contains(QLatin1String("://")))
        sUrl.prepend(QLatin1String("https://"));

    const qint64 nFeed = m_db.AddFeed(sUrl, {}, {}, CurrentGroup());
    if (!nFeed) {
        QMessageBox::information(this, tr("Add Feed"), tr("This feed already exists."));
        return;
    }
    m_pTree->Reload();
    m_pTree->Select(CFeedTree::EType::Feed, nFeed);
    m_updater.Update({ nFeed });
}

void CMainWindow::AddGroup()
{
    bool bOk = false;
    const QString sName = QInputDialog::getText(this, tr("Add Group"), tr("Name:"), QLineEdit::Normal, {}, &bOk).trimmed();
    if (!bOk || sName.isEmpty())
        return;
    m_db.AddGroup(sName, m_pTree->CurrentType() == CFeedTree::EType::Group ? m_pTree->CurrentId() : 0);
    m_pTree->Reload();
}

void CMainWindow::EditCurrent()
{
    const qint64 nId = m_pTree->CurrentId();
    if (m_pTree->CurrentType() == CFeedTree::EType::Root)
        return;
    if (m_pTree->CurrentType() == CFeedTree::EType::Group) {
        bool bOk = false;
        const QString sName = QInputDialog::getText(this, tr("Edit Group"), tr("Name:"), QLineEdit::Normal, m_pTree->CurrentName(), &bOk).trimmed();
        if (bOk && !sName.isEmpty()) {
            m_db.RenameGroup(nId, sName);
            m_pTree->Reload();
        }
        return;
    }

    const SFeed feed = m_db.Feed(nId);
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Edit Feed"));
    auto* pLayout = new QFormLayout(&dialog);
    auto* pName = new QLineEdit(feed.sName);
    auto* pUrl = new QLineEdit(feed.sUrl);
    pUrl->setMinimumWidth(420);
    pLayout->addRow(tr("Name:"), pName);
    pLayout->addRow(tr("Address:"), pUrl);
    if (!feed.sError.isEmpty()) {
        auto* pError = new QLabel(feed.sError);
        pError->setTextFormat(Qt::PlainText);
        pError->setWordWrap(true);
        pLayout->addRow(tr("Last error:"), pError);
    }
    auto* pButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(pButtons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(pButtons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    pLayout->addRow(pButtons);
    if (dialog.exec() != QDialog::Accepted)
        return;

    const QString sUrl = pUrl->text().trimmed();
    if (sUrl.isEmpty() || !m_db.SetFeed(nId, pName->text().trimmed(), sUrl)) {
        QMessageBox::warning(this, tr("Edit Feed"), tr("The address is empty or already used by another feed."));
        return;
    }
    m_pTree->Reload();
    UpdateCounts();
    if (sUrl != feed.sUrl)
        m_updater.Update({ nId });
}

void CMainWindow::DeleteCurrent()
{
    const CFeedTree::EType eType = m_pTree->CurrentType();
    if (eType == CFeedTree::EType::Root)
        return;
    const QString sText = eType == CFeedTree::EType::Group ? tr("Delete the group \"%1\" with all its feeds and articles?") : tr("Delete the feed \"%1\" with all its articles?");
    if (QMessageBox::question(this, tr("Delete"), sText.arg(m_pTree->CurrentName())) != QMessageBox::Yes)
        return;
    if (eType == CFeedTree::EType::Group)
        m_db.DeleteGroup(m_pTree->CurrentId());
    else
        m_db.DeleteFeed(m_pTree->CurrentId());
    m_pTree->Reload();
    RefreshList();
}

void CMainWindow::ImportOpml()
{
    const QString sPath = QFileDialog::getOpenFileName(this, tr("Import OPML"), QDir::homePath(), tr("OPML files (*.opml *.xml);;All files (*)"));
    if (!sPath.isEmpty())
        ImportOpmlFile(sPath);
}

void CMainWindow::OpenFiles(const QStringList& aPaths)
{
    m_aPendingFiles += aPaths;
    OpenPendingFiles();
}

void CMainWindow::OpenPendingFiles()
{
    while (!m_aPendingFiles.isEmpty()) {
        // An import reloads the tree, which must not happen underneath an open dialog
        if (QApplication::activeModalWidget()) {
            m_openTimer.start();
            return;
        }
        const QString sPath = m_aPendingFiles.takeFirst();
        if (QMessageBox::question(this, tr("Import OPML"), tr("Import the feeds from \"%1\"?").arg(QFileInfo(sPath).fileName())) == QMessageBox::Yes)
            ImportOpmlFile(sPath);
    }
}

void CMainWindow::ImportOpmlFile(const QString& sPath)
{
    QFile file(sPath);
    QString sError;
    QList<qint64> aNewFeeds;
    if (!file.open(QIODevice::ReadOnly))
        sError = file.errorString();
    else if (Opml::Import(file, m_db, aNewFeeds, &sError))
        sError.clear();
    if (!sError.isEmpty()) {
        QMessageBox::warning(this, tr("Import OPML"), tr("The file could not be read:\n%1").arg(sError));
        return;
    }
    m_pTree->Reload();
    RefreshList();
    QMessageBox::information(this, tr("Import OPML"), tr("%n feed(s) added.", nullptr, int(aNewFeeds.size())));
    m_updater.Update(aNewFeeds);
}

void CMainWindow::ExportOpml()
{
    const QString sPath = QFileDialog::getSaveFileName(this, tr("Export OPML"), QDir::home().filePath(QStringLiteral("mkRssReader.opml")), tr("OPML files (*.opml *.xml);;All files (*)"));
    if (sPath.isEmpty())
        return;
    QSaveFile file(sPath);
    if (!file.open(QIODevice::WriteOnly) || !Opml::Export(file, m_db) || !file.commit())
        QMessageBox::warning(this, tr("Export OPML"), tr("The file could not be written:\n%1").arg(file.errorString()));
}

void CMainWindow::ShowSettings()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Settings"));
    auto* pLayout = new QFormLayout(&dialog);
    auto* pPageSize = new QSpinBox();
    pPageSize->setRange(1, 200);
    pPageSize->setValue(m_config.nPageSize);
    pLayout->addRow(tr("Articles per page:"), pPageSize);
    auto* pButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(pButtons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(pButtons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    pLayout->addRow(pButtons);
    if (dialog.exec() != QDialog::Accepted)
        return;

    const bool bNewPages = pPageSize->value() != m_config.nPageSize;
    m_config.nPageSize = pPageSize->value();
    m_config.Save(m_settings);
    if (bNewPages)
        RefreshList();
}

void CMainWindow::ShowSearch()
{
    m_pSearchEdit->show();
    m_pSearchEdit->setFocus();
    m_pSearchEdit->selectAll();
}

void CMainWindow::HideSearch()
{
    if (!m_pSearchEdit->isVisible())
        return;
    const bool bSearched = !m_pSearchEdit->text().isEmpty();
    m_pSearchEdit->hide();
    m_pSearchEdit->clear();
    m_searchTimer.stop();
    m_pTree->setFocus();
    if (bSearched)
        RefreshList();
}
