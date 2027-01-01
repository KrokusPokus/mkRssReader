#include "ArticleView.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QMenu>
#include <QWebEngineContextMenuRequest>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>

namespace {

const QByteArray kScheme = QByteArrayLiteral("mkrss");

class CPage : public QWebEnginePage
{
public:
    CPage(QWebEngineProfile* pProfile, CArticleView* pView)
        : QWebEnginePage(pProfile, pView)
        , m_pView(pView)
    {
    }

protected:
    bool acceptNavigationRequest(const QUrl& url, NavigationType eType, bool bMainFrame) override
    {
        if (eType == NavigationTypeLinkClicked) {
            // Not from inside of the engine's callback: the receiver loads a new page
            QMetaObject::invokeMethod(m_pView, [pView = m_pView, url]() {
                if (url.scheme() == QLatin1String(kScheme))
                    emit pView->CommandRequested(url.path());
                else
                    emit pView->LinkRequested(url);
            }, Qt::QueuedConnection);
            return false;
        }
        return bMainFrame && url.scheme() == QLatin1String(kScheme);
    }

private:
    CArticleView* m_pView;
};

} // namespace

void CPageSchemeHandler::requestStarted(QWebEngineUrlRequestJob* pJob)
{
    auto* pBuffer = new QBuffer(pJob);
    pBuffer->setData(m_baPage);
    pBuffer->open(QIODevice::ReadOnly);
    pJob->reply(QByteArrayLiteral("text/html"), pBuffer);
}

void CArticleView::RegisterScheme()
{
    QWebEngineUrlScheme scheme(kScheme);
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Path);
    QWebEngineUrlScheme::registerScheme(scheme);
}

CArticleView::CArticleView(QWidget* pParent)
    : QWebEngineView(pParent)
    , m_pProfile(new QWebEngineProfile())       // without a name: nothing is written to disk
    , m_pHandler(new CPageSchemeHandler(m_pProfile))
{
    m_pProfile->installUrlSchemeHandler(kScheme, m_pHandler);
    auto* pPage = new CPage(m_pProfile, this);
    setPage(pPage);

    QWebEngineSettings* pSettings = pPage->settings();
    pSettings->setAttribute(QWebEngineSettings::JavascriptEnabled, false);
    pSettings->setAttribute(QWebEngineSettings::PluginsEnabled, false);
    pSettings->setAttribute(QWebEngineSettings::LocalStorageEnabled, false);

    // Middle click and the like: to the default browser as well
    connect(pPage, &QWebEnginePage::newWindowRequested, this, [this](QWebEngineNewWindowRequest& request) {
        const QUrl url = request.requestedUrl();
        if (url.scheme() != QLatin1String(kScheme))
            emit LinkRequested(url);
    });
}

CArticleView::~CArticleView()
{
    delete page();      // the profile must outlive its page
    delete m_pProfile;
}

void CArticleView::ShowPage(const QString& sHtml)
{
    m_pHandler->m_baPage = sHtml.toUtf8();
    // A new address each time, so that the view starts at the top and nothing comes from a cache
    load(QUrl(QStringLiteral("mkrss:page/%1").arg(++m_nPage)));
}

void CArticleView::SetArticleRead(qint64 nArticle, bool bRead)
{
    // The application's own scripts run in a separate world, even with JavaScript turned off for the page
    page()->runJavaScript(QStringLiteral("{ const e = document.getElementById('a%1'); if (e) {"
                                         " e.classList.toggle('gn_readitem', %2); e.classList.toggle('gn_unreaditem', !%2); } }")
                              .arg(QString::number(nArticle), QLatin1String(bRead ? "true" : "false")),
                          QWebEngineScript::ApplicationWorld);
}

void CArticleView::contextMenuEvent(QContextMenuEvent* pEvent)
{
    const QWebEngineContextMenuRequest* pRequest = lastContextMenuRequest();
    if (!pRequest)
        return;

    QMenu menu(this);
    const QUrl url = pRequest->linkUrl();
    if (url.isValid() && url.scheme() != QLatin1String(kScheme)) {
        menu.addAction(tr("Open Link"), this, [this, url]() { emit LinkRequested(url); });
        menu.addAction(tr("Copy Link Address"), this, [url]() { QApplication::clipboard()->setText(url.toString(QUrl::FullyEncoded)); });
        menu.addSeparator();
    }
    if (const QString sText = pRequest->selectedText(); !sText.isEmpty())
        menu.addAction(tr("Copy"), this, [sText]() { QApplication::clipboard()->setText(sText); });
    menu.addAction(tr("Select All"), this, [this]() { triggerPageAction(QWebEnginePage::SelectAll); });
    menu.exec(pEvent->globalPos());
}
