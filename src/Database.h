#ifndef DATABASE_H
#define DATABASE_H

#include "FeedParser.h"

#include <QDateTime>
#include <QList>
#include <QSqlDatabase>
#include <QString>

struct SGroup
{
    qint64  nId = 0;
    qint64  nParent = 0;    // 0: top level
    int     nPosition = 0;
    bool    bExpanded = true;
    QString sName;
};

struct SFeed
{
    qint64  nId = 0;
    qint64  nGroup = 0;     // 0: top level
    int     nPosition = 0;
    int     nUnread = 0;
    bool    bLoaded = false;    // was read successfully at least once
    QString sName;
    QString sUrl;
    QString sWebsite;
    QString sEtag;
    QString sLastModified;
    QString sError;         // of the last update, empty if it was successful
};

struct SArticle
{
    qint64    nId = 0;
    qint64    nFeed = 0;
    bool      bRead = false;
    QString   sFeedName;
    QString   sTitle;
    QString   sUrl;
    QString   sAuthor;
    QString   sHtml;
    QString   sEnclosure;
    QDateTime dtPublished;
};

// Feeds, groups and articles in ~/.local/share/mkProjects/mkRssReader.db
class CDatabase
{
public:
    CDatabase();
    ~CDatabase();
    CDatabase(const CDatabase&) = delete;
    CDatabase& operator=(const CDatabase&) = delete;

    bool Open(const QString& sPath, QString* pError);

    QList<SGroup> Groups();
    QList<SFeed>  Feeds();
    SFeed         Feed(qint64 nId);

    qint64 AddGroup(const QString& sName, qint64 nParent);
    qint64 AddFeed(const QString& sUrl, const QString& sName, const QString& sWebsite, qint64 nGroup);  // 0 if the URL already exists
    bool   SetFeed(qint64 nId, const QString& sName, const QString& sUrl);      // false if another feed has the URL
    void   RenameGroup(qint64 nId, const QString& sName);
    void   SetGroupExpanded(qint64 nId, bool bExpanded);
    void   MoveGroup(qint64 nId, qint64 nParent, int nPosition);
    void   MoveFeed(qint64 nId, qint64 nGroup, int nPosition);
    void   DeleteGroup(qint64 nId);     // with everything in it
    void   DeleteFeed(qint64 nId);

    // Result of an update; returns the number of new articles
    int  StoreFeed(qint64 nFeed, const SParsedFeed& parsed, const QString& sEtag, const QString& sLastModified);
    void SetFeedError(qint64 nFeed, const QString& sError);

    // aFeeds empty: all feeds. Every word of sSearch must occur in title, text or author. Newest first.
    QList<qint64>   ArticleIds(const QList<qint64>& aFeeds, bool bUnreadOnly, const QString& sSearch);
    QList<SArticle> Articles(const QList<qint64>& aIds);

    void SetRead(const QList<qint64>& aArticles, bool bRead);
    void SetFeedsRead(const QList<qint64>& aFeeds, bool bRead);     // aFeeds empty: all feeds

    bool Begin() { return m_db.transaction(); }
    bool Commit() { return m_db.commit(); }

private:
    bool Exec(const QString& sSql);

    QSqlDatabase m_db;
};

#endif // DATABASE_H
