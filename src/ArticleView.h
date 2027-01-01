#ifndef ARTICLEVIEW_H
#define ARTICLEVIEW_H

#include <QWebEngineUrlSchemeHandler>
#include <QWebEngineView>

class QWebEngineProfile;

// Hands the generated page to the browser engine. QWebEngineView::setHtml() is limited to 2 MB.
class CPageSchemeHandler : public QWebEngineUrlSchemeHandler
{
    Q_OBJECT

public:
    using QWebEngineUrlSchemeHandler::QWebEngineUrlSchemeHandler;
    void requestStarted(QWebEngineUrlRequestJob* pJob) override;

    QByteArray m_baPage;
};

// Shows one generated page. Scripts are off; links go to the default browser or, as commands, to the main window.
class CArticleView : public QWebEngineView
{
    Q_OBJECT

public:
    explicit CArticleView(QWidget* pParent = nullptr);
    ~CArticleView() override;

    static void RegisterScheme();       // before QApplication is created

    void ShowPage(const QString& sHtml);
    void SetArticleRead(qint64 nArticle, bool bRead);   // changes the visible page without loading it again

signals:
    void CommandRequested(const QString& sCommand);
    void LinkRequested(const QUrl& url);

protected:
    void contextMenuEvent(QContextMenuEvent* pEvent) override;
    QWebEngineView* createWindow(QWebEnginePage::WebWindowType) override { return nullptr; }

private:
    QWebEngineProfile*  m_pProfile = nullptr;
    CPageSchemeHandler* m_pHandler = nullptr;
    quint64             m_nPage = 0;
};

#endif // ARTICLEVIEW_H
