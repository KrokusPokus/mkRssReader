#ifndef FEEDUPDATER_H
#define FEEDUPDATER_H

#include "Database.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>

class QNetworkReply;

// Downloads feeds (a few at the same time) and stores them in the database
class CFeedUpdater : public QObject
{
    Q_OBJECT

public:
    enum class EState { Idle, Waiting, Running };

    explicit CFeedUpdater(CDatabase& db, QObject* pParent = nullptr);

    void Update(const QList<qint64>& aFeeds);
    bool IsRunning() const { return !m_pending.isEmpty(); }

signals:
    void StateChanged(qint64 nFeed, CFeedUpdater::EState eState);
    void Progress(int nDone, int nTotal);
    void FeedFinished(qint64 nFeed, int nNew);
    void Finished(int nNew, int nFailed);

private:
    void StartNext();
    void Request(qint64 nFeed, const QUrl& url, bool bDiscovered);
    void OnReply(QNetworkReply* pReply, qint64 nFeed, bool bDiscovered);
    void Done(qint64 nFeed, int nNew, const QString& sError);

    CDatabase&            m_db;
    QNetworkAccessManager m_network;
    QList<qint64>         m_aQueue;
    QSet<qint64>          m_pending;    // queued or running
    int m_nRunning = 0;
    int m_nDone = 0;
    int m_nTotal = 0;
    int m_nNew = 0;
    int m_nFailed = 0;
};

#endif // FEEDUPDATER_H
