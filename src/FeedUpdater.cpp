#include "FeedUpdater.h"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include <chrono>

namespace {
constexpr int    kMaxRunning = 6;
constexpr qint64 kMaxBytes = 20 * 1024 * 1024;
constexpr std::chrono::seconds kTimeout(30);     // without any data
} // namespace

CFeedUpdater::CFeedUpdater(CDatabase& db, QObject* pParent)
    : QObject(pParent)
    , m_db(db)
{
}

void CFeedUpdater::Update(const QList<qint64>& aFeeds)
{
    if (m_pending.isEmpty())
        m_nDone = m_nTotal = m_nNew = m_nFailed = 0;
    for (const qint64 nFeed : aFeeds) {
        if (m_pending.contains(nFeed))
            continue;
        m_pending.insert(nFeed);
        m_aQueue.append(nFeed);
        ++m_nTotal;
        emit StateChanged(nFeed, EState::Waiting);
    }
    if (m_pending.isEmpty())
        return;
    emit Progress(m_nDone, m_nTotal);
    StartNext();
}

void CFeedUpdater::StartNext()
{
    while (m_nRunning < kMaxRunning && !m_aQueue.isEmpty()) {
        const qint64 nFeed = m_aQueue.takeFirst();
        ++m_nRunning;
        emit StateChanged(nFeed, EState::Running);
        Request(nFeed, QUrl(m_db.Feed(nFeed).sUrl), false);
    }
}

void CFeedUpdater::Request(qint64 nFeed, const QUrl& url, bool bDiscovered)
{
    if (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https")) {
        // Later: Done() must not run inside of StartNext()
        QTimer::singleShot(0, this, [this, nFeed]() { Done(nFeed, 0, tr("Invalid address")); });
        return;
    }

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("mkRssReader"));
    request.setRawHeader("Accept", "application/rss+xml, application/atom+xml, application/rdf+xml, application/xml;q=0.9, text/xml;q=0.9, */*;q=0.5");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(kTimeout);

    // The server answers 304 without content if nothing has changed
    const SFeed feed = m_db.Feed(nFeed);
    if (!bDiscovered && feed.bLoaded) {
        if (!feed.sEtag.isEmpty())
            request.setRawHeader("If-None-Match", feed.sEtag.toUtf8());
        if (!feed.sLastModified.isEmpty())
            request.setRawHeader("If-Modified-Since", feed.sLastModified.toUtf8());
    }

    QNetworkReply* pReply = m_network.get(request);
    connect(pReply, &QNetworkReply::downloadProgress, pReply, [pReply](qint64 nReceived, qint64) {
        if (nReceived > kMaxBytes)
            pReply->abort();
    });
    connect(pReply, &QNetworkReply::finished, this, [this, pReply, nFeed, bDiscovered]() {
        pReply->deleteLater();
        OnReply(pReply, nFeed, bDiscovered);
    });
}

void CFeedUpdater::OnReply(QNetworkReply* pReply, qint64 nFeed, bool bDiscovered)
{
    if (pReply->error() != QNetworkReply::NoError) {
        Done(nFeed, 0, pReply->errorString());
        return;
    }
    if (pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 304) {
        Done(nFeed, 0, {});
        return;
    }

    const SFeed feed = m_db.Feed(nFeed);
    if (!feed.nId) {        // deleted in the meantime
        Done(nFeed, 0, {});
        return;
    }

    const QByteArray baData = pReply->readAll();
    const SParsedFeed parsed = FeedParser::Parse(baData, pReply->url());
    if (parsed.bOk) {
        if (bDiscovered && !m_db.SetFeed(nFeed, feed.sName, pReply->request().url().toString(QUrl::FullyEncoded))) {
            Done(nFeed, 0, tr("This feed already exists"));
            return;
        }
        const int nNew = m_db.StoreFeed(nFeed, parsed, QString::fromUtf8(pReply->rawHeader("ETag")), QString::fromUtf8(pReply->rawHeader("Last-Modified")));
        Done(nFeed, nNew, {});
        return;
    }

    // The address of a web page was entered: take the feed it announces
    if (!feed.bLoaded && !bDiscovered) {
        const QUrl url = FeedParser::FindFeedInHtml(baData, pReply->url());
        if (url.isValid()) {
            Request(nFeed, url, true);
            return;
        }
    }
    Done(nFeed, 0, parsed.sError);
}

void CFeedUpdater::Done(qint64 nFeed, int nNew, const QString& sError)
{
    m_db.SetFeedError(nFeed, sError);
    m_pending.remove(nFeed);
    --m_nRunning;
    ++m_nDone;
    m_nNew += nNew;
    if (!sError.isEmpty())
        ++m_nFailed;
    emit StateChanged(nFeed, EState::Idle);
    emit FeedFinished(nFeed, nNew);
    emit Progress(m_nDone, m_nTotal);
    if (m_pending.isEmpty())
        emit Finished(m_nNew, m_nFailed);
    else
        StartNext();
}
