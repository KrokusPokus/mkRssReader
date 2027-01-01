#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "Config.h"
#include "Database.h"
#include "FeedUpdater.h"

#include <QMainWindow>
#include <QSettings>
#include <QTimer>

#include <memory>

class CArticleView;
class CFeedTree;
class QLabel;
class QLineEdit;
class QSplitter;

class CMainWindow : public QMainWindow
{
    Q_OBJECT

public:
    CMainWindow(QSettings& settings, const CConfig& config, CDatabase& db, QWidget* pParent = nullptr);

    void Start();       // first page and first update, after the window is visible
    void OpenFiles(const QStringList& aPaths);      // OPML files from the command line or a second start; asks before importing

protected:
    void closeEvent(QCloseEvent* pEvent) override;

private:
    enum class EPage { First, Previous, Next, Last };

    void CreateMenus();
    void RestoreWindow();
    void SaveState();
    void LoadStyle();

    void RefreshList();         // determine the articles again and show the first page
    void ShowPage();
    void GoToPage(EPage ePage);
    void UpdateCounts();
    int  PageCount() const;
    QList<qint64> PageArticles() const;

    void OnPageCommand(const QString& sCommand);
    void OnUpdateFinished(int nNew, int nFailed);
    void OpenLink(const QUrl& url);

    void MarkPageRead();
    void MarkFeedRead(bool bRead);
    void MarkAllRead();
    void NextUnread(bool bMarkRead);

    void UpdateAll();
    void AddFeed();
    void AddGroup();
    void EditCurrent();
    void DeleteCurrent();
    void ImportOpml();
    void ImportOpmlFile(const QString& sPath);
    void OpenPendingFiles();
    void ExportOpml();
    void ShowSettings();
    void ShowSearch();
    void HideSearch();
    qint64 CurrentGroup();      // group for new feeds

    QSettings&     m_settings;      // ~/.config/mkProjects/mkRssReader.conf
    std::unique_ptr<QSettings> m_pState;    // ~/.local/state/mkProjects/mkRssReader_state.conf
    CConfig        m_config;
    CDatabase&     m_db;
    CFeedUpdater   m_updater;
    QTimer         m_searchTimer;
    QTimer         m_openTimer;
    QStringList    m_aPendingFiles;

    QSplitter*     m_pSplitter = nullptr;
    CFeedTree*     m_pTree = nullptr;
    QLineEdit*     m_pSearchEdit = nullptr;
    CArticleView*  m_pView = nullptr;
    QLabel*        m_pStatusLabel = nullptr;
    QAction*       m_pUnreadOnlyAction = nullptr;
    QMenu*         m_pFeedMenu = nullptr;

    QString        m_sStyle;
    QList<qint64>  m_aArticles;     // fixed while reading: articles marked as read stay until the next RefreshList()
    int            m_nPage = 0;
};

#endif // MAINWINDOW_H
