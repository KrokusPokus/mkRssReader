#include "Database.h"

#include "HtmlSanitizer.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QVariant>

namespace {

const QString kConnection = QStringLiteral("mkRssReader");
constexpr int kSchemaVersion = 1;

const char* const kSchema[] = {
    "CREATE TABLE groups (id INTEGER PRIMARY KEY, parent INTEGER REFERENCES groups(id) ON DELETE CASCADE,"
    " position INTEGER NOT NULL, expanded INTEGER NOT NULL DEFAULT 1, name TEXT NOT NULL)",

    "CREATE TABLE feeds (id INTEGER PRIMARY KEY, group_id INTEGER REFERENCES groups(id) ON DELETE CASCADE,"
    " position INTEGER NOT NULL, name TEXT NOT NULL, url TEXT NOT NULL UNIQUE, website TEXT NOT NULL,"
    " etag TEXT NOT NULL DEFAULT '', last_modified TEXT NOT NULL DEFAULT '', loaded INTEGER NOT NULL DEFAULT 0,"
    " error TEXT NOT NULL DEFAULT '')",

    // published: seconds since 1970 (UTC); plain: content without markup for searching
    "CREATE TABLE articles (id INTEGER PRIMARY KEY, feed_id INTEGER NOT NULL REFERENCES feeds(id) ON DELETE CASCADE,"
    " guid TEXT NOT NULL, title TEXT NOT NULL, url TEXT NOT NULL, author TEXT NOT NULL, html TEXT NOT NULL,"
    " plain TEXT NOT NULL, enclosure TEXT NOT NULL, published INTEGER NOT NULL, is_read INTEGER NOT NULL DEFAULT 0,"
    " UNIQUE (feed_id, guid))",

    "CREATE INDEX articles_by_date ON articles (feed_id, published)",
    "CREATE INDEX articles_unread ON articles (feed_id) WHERE is_read = 0",
};

QVariant NullIfZero(qint64 nId)
{
    return nId ? QVariant(nId) : QVariant(QMetaType::fromType<qint64>());
}

// Numbers only, so they can go into the SQL text directly
QString IdList(const QList<qint64>& aIds)
{
    QStringList aTexts;
    for (const qint64 nId : aIds)
        aTexts.append(QString::number(nId));
    return aTexts.join(QLatin1Char(','));
}

SFeed ReadFeed(const QSqlQuery& q)
{
    SFeed feed;
    feed.nId = q.value(0).toLongLong();
    feed.nGroup = q.value(1).toLongLong();
    feed.nPosition = q.value(2).toInt();
    feed.sName = q.value(3).toString();
    feed.sUrl = q.value(4).toString();
    feed.sWebsite = q.value(5).toString();
    feed.sEtag = q.value(6).toString();
    feed.sLastModified = q.value(7).toString();
    feed.bLoaded = q.value(8).toBool();
    feed.sError = q.value(9).toString();
    feed.nUnread = q.value(10).toInt();
    return feed;
}

const QString kSelectFeed = QStringLiteral(
    "SELECT id, group_id, position, name, url, website, etag, last_modified, loaded, error,"
    " (SELECT count(*) FROM articles a WHERE a.feed_id = f.id AND a.is_read = 0) FROM feeds f");

bool Run(QSqlQuery& q)
{
    if (q.exec())
        return true;
    qWarning("Database: %s", qPrintable(q.lastError().text()));
    return false;
}

} // namespace

CDatabase::CDatabase()
    : m_db(QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), kConnection))
{
}

CDatabase::~CDatabase()
{
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(kConnection);
}

bool CDatabase::Exec(const QString& sSql)
{
    QSqlQuery q(m_db);
    if (q.exec(sSql))
        return true;
    qWarning("Database: %s", qPrintable(q.lastError().text()));
    return false;
}

bool CDatabase::Open(const QString& sPath, QString* pError)
{
    const auto Fail = [&](const QString& sError) {
        if (pError)
            *pError = sError;
        m_db.close();
        return false;
    };

    m_db.setDatabaseName(sPath);
    if (!m_db.open())
        return Fail(m_db.lastError().text());
    if (!Exec(QStringLiteral("PRAGMA foreign_keys = ON")) || !Exec(QStringLiteral("PRAGMA journal_mode = WAL"))
        || !Exec(QStringLiteral("PRAGMA synchronous = NORMAL")))
        return Fail(QStringLiteral("Not a usable SQLite database"));

    int nVersion = 0;
    {
        QSqlQuery q(m_db);
        if (!q.exec(QStringLiteral("PRAGMA user_version")) || !q.next())
            return Fail(q.lastError().text());
        nVersion = q.value(0).toInt();
    }
    if (nVersion > kSchemaVersion)
        return Fail(QStringLiteral("The database was created by a newer version"));
    if (nVersion == kSchemaVersion)
        return true;

    m_db.transaction();
    for (const char* pSql : kSchema) {
        if (!Exec(QString::fromLatin1(pSql))) {
            m_db.rollback();
            return Fail(QStringLiteral("The tables could not be created"));
        }
    }
    Exec(QStringLiteral("PRAGMA user_version = %1").arg(kSchemaVersion));
    return m_db.commit() || Fail(m_db.lastError().text());
}

// =============================================================================================== Feeds and groups

QList<SGroup> CDatabase::Groups()
{
    QList<SGroup> aGroups;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id, parent, position, expanded, name FROM groups ORDER BY position, id"));
    Run(q);
    while (q.next())
        aGroups.append({ q.value(0).toLongLong(), q.value(1).toLongLong(), q.value(2).toInt(), q.value(3).toBool(), q.value(4).toString() });
    return aGroups;
}

QList<SFeed> CDatabase::Feeds()
{
    QList<SFeed> aFeeds;
    QSqlQuery q(m_db);
    q.prepare(kSelectFeed + QStringLiteral(" ORDER BY position, id"));
    Run(q);
    while (q.next())
        aFeeds.append(ReadFeed(q));
    return aFeeds;
}

SFeed CDatabase::Feed(qint64 nId)
{
    QSqlQuery q(m_db);
    q.prepare(kSelectFeed + QStringLiteral(" WHERE id = ?"));
    q.addBindValue(nId);
    return Run(q) && q.next() ? ReadFeed(q) : SFeed();
}

qint64 CDatabase::AddGroup(const QString& sName, qint64 nParent)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO groups (parent, name, position) VALUES (?, ?, 1000000)"));    // at the end
    q.addBindValue(NullIfZero(nParent));
    q.addBindValue(sName);
    return Run(q) ? q.lastInsertId().toLongLong() : 0;
}

qint64 CDatabase::AddFeed(const QString& sUrl, const QString& sName, const QString& sWebsite, qint64 nGroup)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO feeds (group_id, name, url, website, position) VALUES (?, ?, ?, ?, 1000000)"));
    q.addBindValue(NullIfZero(nGroup));
    q.addBindValue(sName.isNull() ? QStringLiteral("") : sName);
    q.addBindValue(sUrl);
    q.addBindValue(sWebsite.isNull() ? QStringLiteral("") : sWebsite);
    return Run(q) && q.numRowsAffected() > 0 ? q.lastInsertId().toLongLong() : 0;
}

bool CDatabase::SetFeed(qint64 nId, const QString& sName, const QString& sUrl)
{
    // A new address must be loaded completely, whatever the old one said about changes
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE OR IGNORE feeds SET name = ?, etag = CASE WHEN url = ? THEN etag ELSE '' END,"
                             " last_modified = CASE WHEN url = ? THEN last_modified ELSE '' END, url = ? WHERE id = ?"));
    q.addBindValue(sName);
    q.addBindValue(sUrl);
    q.addBindValue(sUrl);
    q.addBindValue(sUrl);
    q.addBindValue(nId);
    return Run(q) && q.numRowsAffected() > 0;
}

void CDatabase::RenameGroup(qint64 nId, const QString& sName)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE groups SET name = ? WHERE id = ?"));
    q.addBindValue(sName);
    q.addBindValue(nId);
    Run(q);
}

void CDatabase::SetGroupExpanded(qint64 nId, bool bExpanded)
{
    Exec(QStringLiteral("UPDATE groups SET expanded = %1 WHERE id = %2").arg(bExpanded ? 1 : 0).arg(nId));
}

void CDatabase::MoveGroup(qint64 nId, qint64 nParent, int nPosition)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE groups SET parent = ?, position = ? WHERE id = ?"));
    q.addBindValue(NullIfZero(nParent));
    q.addBindValue(nPosition);
    q.addBindValue(nId);
    Run(q);
}

void CDatabase::MoveFeed(qint64 nId, qint64 nGroup, int nPosition)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE feeds SET group_id = ?, position = ? WHERE id = ?"));
    q.addBindValue(NullIfZero(nGroup));
    q.addBindValue(nPosition);
    q.addBindValue(nId);
    Run(q);
}

void CDatabase::DeleteGroup(qint64 nId)
{
    Exec(QStringLiteral("DELETE FROM groups WHERE id = %1").arg(nId));
}

void CDatabase::DeleteFeed(qint64 nId)
{
    Exec(QStringLiteral("DELETE FROM feeds WHERE id = %1").arg(nId));
}

// =============================================================================================== Articles

int CDatabase::StoreFeed(qint64 nFeed, const SParsedFeed& parsed, const QString& sEtag, const QString& sLastModified)
{
    const qint64 nNow = QDateTime::currentSecsSinceEpoch();
    int nNew = 0;
    bool bOk = true;
    m_db.transaction();

    QSqlQuery qInsert(m_db);
    qInsert.prepare(QStringLiteral("INSERT OR IGNORE INTO articles (feed_id, guid, title, url, author, html, plain, enclosure, published)"
                                   " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    // Corrected articles are replaced but stay read
    QSqlQuery qUpdate(m_db);
    qUpdate.prepare(QStringLiteral("UPDATE articles SET title = ?, url = ?, author = ?, html = ?, plain = ?, enclosure = ?"
                                   " WHERE feed_id = ? AND guid = ? AND (title <> ? OR html <> ? OR url <> ?)"));

    const auto Text = [](const QString& s) { return s.isNull() ? QStringLiteral("") : s; };     // null would be NULL
    // Feeds list the newest article first. Stored in reverse, the id gives the order of articles with the same date.
    for (auto it = parsed.aItems.crbegin(); it != parsed.aItems.crend() && bOk; ++it) {
        const SParsedItem& item = *it;
        const QString sPlain = Text(HtmlSanitizer::ToPlainText(item.sHtml));
        const qint64 nPublished = item.dtPublished.isValid() ? qMin(item.dtPublished.toSecsSinceEpoch(), nNow) : nNow;

        int n = 0;
        for (const QVariant& value : { QVariant(nFeed), QVariant(item.sGuid), QVariant(Text(item.sTitle)), QVariant(Text(item.sUrl)),
                                       QVariant(Text(item.sAuthor)), QVariant(Text(item.sHtml)), QVariant(sPlain),
                                       QVariant(Text(item.sEnclosure)), QVariant(nPublished) })
            qInsert.bindValue(n++, value);
        bOk = Run(qInsert);
        if (bOk && qInsert.numRowsAffected() > 0) {
            ++nNew;
            continue;
        }
        n = 0;
        for (const QVariant& value : { QVariant(Text(item.sTitle)), QVariant(Text(item.sUrl)), QVariant(Text(item.sAuthor)),
                                       QVariant(Text(item.sHtml)), QVariant(sPlain), QVariant(Text(item.sEnclosure)), QVariant(nFeed),
                                       QVariant(item.sGuid), QVariant(Text(item.sTitle)), QVariant(Text(item.sHtml)), QVariant(Text(item.sUrl)) })
            qUpdate.bindValue(n++, value);
        bOk = bOk && Run(qUpdate);
    }

    // The name belongs to the user; the feed only supplies it while there is none
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE feeds SET name = CASE WHEN name = '' THEN ? ELSE name END, website = CASE WHEN ? = '' THEN website ELSE ? END,"
                             " etag = ?, last_modified = ?, loaded = 1, error = '' WHERE id = ?"));
    q.addBindValue(Text(parsed.sTitle));
    q.addBindValue(Text(parsed.sWebsite));
    q.addBindValue(Text(parsed.sWebsite));
    q.addBindValue(Text(sEtag));
    q.addBindValue(Text(sLastModified));
    q.addBindValue(nFeed);
    bOk = bOk && Run(q);

    if (!bOk || !m_db.commit()) {
        m_db.rollback();
        return 0;
    }
    return nNew;
}

void CDatabase::SetFeedError(qint64 nFeed, const QString& sError)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE feeds SET error = ? WHERE id = ?"));
    q.addBindValue(sError.isNull() ? QStringLiteral("") : sError);
    q.addBindValue(nFeed);
    Run(q);
}

QList<qint64> CDatabase::ArticleIds(const QList<qint64>& aFeeds, bool bUnreadOnly, const QString& sSearch)
{
    QStringList aConditions;
    if (!aFeeds.isEmpty())
        aConditions.append(QStringLiteral("feed_id IN (%1)").arg(IdList(aFeeds)));
    if (bUnreadOnly)
        aConditions.append(QStringLiteral("is_read = 0"));
    const QStringList aWords = sSearch.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (qsizetype i = 0; i < aWords.size(); ++i)
        aConditions.append(QStringLiteral("(title LIKE ? ESCAPE '\\' OR plain LIKE ? ESCAPE '\\' OR author LIKE ? ESCAPE '\\')"));

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM articles") + (aConditions.isEmpty() ? QString() : QStringLiteral(" WHERE ") + aConditions.join(QStringLiteral(" AND ")))
              + QStringLiteral(" ORDER BY published DESC, id DESC"));
    for (QString sWord : aWords) {
        sWord.replace(QLatin1String("\\"), QLatin1String("\\\\")).replace(QLatin1String("%"), QLatin1String("\\%")).replace(QLatin1String("_"), QLatin1String("\\_"));
        for (int i = 0; i < 3; ++i)
            q.addBindValue(QString(QLatin1Char('%') + sWord + QLatin1Char('%')));
    }
    QList<qint64> aIds;
    Run(q);
    while (q.next())
        aIds.append(q.value(0).toLongLong());
    return aIds;
}

QList<SArticle> CDatabase::Articles(const QList<qint64>& aIds)
{
    QHash<qint64, SArticle> found;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT a.id, a.feed_id, a.is_read, f.name, a.title, a.url, a.author, a.html, a.enclosure, a.published"
                             " FROM articles a JOIN feeds f ON f.id = a.feed_id WHERE a.id IN (%1)").arg(IdList(aIds)));
    Run(q);
    while (q.next()) {
        found.insert(q.value(0).toLongLong(), { q.value(0).toLongLong(), q.value(1).toLongLong(), q.value(2).toBool(), q.value(3).toString(),
            q.value(4).toString(), q.value(5).toString(), q.value(6).toString(), q.value(7).toString(), q.value(8).toString(),
            QDateTime::fromSecsSinceEpoch(q.value(9).toLongLong(), QTimeZone::UTC) });
    }
    QList<SArticle> aArticles;
    for (const qint64 nId : aIds)
        if (found.contains(nId))
            aArticles.append(found.value(nId));
    return aArticles;
}

void CDatabase::SetRead(const QList<qint64>& aArticles, bool bRead)
{
    if (!aArticles.isEmpty())
        Exec(QStringLiteral("UPDATE articles SET is_read = %1 WHERE id IN (%2)").arg(bRead ? 1 : 0).arg(IdList(aArticles)));
}

void CDatabase::SetFeedsRead(const QList<qint64>& aFeeds, bool bRead)
{
    QString sSql = QStringLiteral("UPDATE articles SET is_read = %1 WHERE is_read = %2").arg(bRead ? 1 : 0).arg(bRead ? 0 : 1);
    if (!aFeeds.isEmpty())
        sSql += QStringLiteral(" AND feed_id IN (%1)").arg(IdList(aFeeds));
    Exec(sSql);
}
