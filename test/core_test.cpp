// Tests of everything without a user interface. Build with -DBUILD_TESTING=ON, run with ctest.
#include "Database.h"
#include "FeedParser.h"
#include "FeedUpdater.h"
#include "HtmlSanitizer.h"
#include "Opml.h"
#include "PageBuilder.h"

#include <QBuffer>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

static const QUrl kUrl(QStringLiteral("https://example.org/blog/feed.xml"));

// Answers every request by path
class CServer : public QTcpServer
{
public:
    QHash<QByteArray, QByteArray> m_answers;    // path -> headers + content
    QList<QByteArray> m_aRequests;

    CServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket* pSocket = nextPendingConnection();
            connect(pSocket, &QTcpSocket::readyRead, this, [this, pSocket]() {
                const QByteArray baRequest = pSocket->readAll();
                m_aRequests.append(baRequest);
                const QByteArray baPath = baRequest.split(' ').value(1);
                pSocket->write(baRequest.toLower().contains("if-none-match: \"v1\"") ? QByteArray("HTTP/1.1 304 Not Modified\r\nConnection: close\r\n\r\n")
                               : m_answers.value(baPath, "HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"));
                pSocket->disconnectFromHost();
            });
        });
    }
    static QByteArray Ok(const QByteArray& baContent, const QByteArray& baHeaders = {})
    {
        return "HTTP/1.1 200 OK\r\nConnection: close\r\n" + baHeaders + "Content-Length: " + QByteArray::number(baContent.size()) + "\r\n\r\n" + baContent;
    }
    QString Url(const char* pPath) const { return QStringLiteral("http://127.0.0.1:%1%2").arg(serverPort()).arg(QLatin1String(pPath)); }
};

class CCoreTest : public QObject
{
    Q_OBJECT

private slots:
    void Sanitizer_data()
    {
        QTest::addColumn<QString>("sIn");
        QTest::addColumn<QString>("sOut");
        const auto Row = [](const char* pName, const char* pIn, const char* pOut) { QTest::newRow(pName) << QString::fromUtf8(pIn) << QString::fromUtf8(pOut); };
        Row("plain", "a &amp; b", "a &amp; b");
        Row("script", "a<script>alert('<b>')</script>b", "ab");
        Row("script open", "a<script src=x>b", "ab");
        Row("iframe", "a<iframe src='https://x.org'></iframe>b", "ab");
        Row("style", "<style>body{display:none}</style>x", "x");
        Row("event", "<p onclick=\"x()\" style='color:red' class=c>t</p>", "<p>t</p>");
        Row("unclosed", "<div><b>x", "<div><b>x</b></div>");
        Row("stray close", "x</div></div>y", "xy");
        Row("crossed", "<b><i>x</b>y</i>", "<b><i>x</i></b>y");
        Row("relative", "<a href='../a b?x=1&amp;y=2'>l</a>", "<a href=\"https://example.org/a%20b?x=1&amp;y=2\">l</a>");
        Row("javascript", "<a href='javascript:x()'>l</a>", "<a>l</a>");
        Row("javascript entity", "<a href='java&#115;cript:x()'>l</a>", "<a>l</a>");
        Row("command", "<a href='mkrss:next'>l</a>", "<a>l</a>");
        Row("file", "<img src='file:///etc/passwd'>", "");
        Row("image", "<img src=/i.png width=5 height=x alt='a\"b'>", "<img src=\"https://example.org/i.png\" width=\"5\" alt=\"a&quot;b\">");
        Row("break out", "<img alt='\"><script>x</script>' src=i.png>", "<img alt=\"&quot;&gt;&lt;script&gt;x&lt;/script&gt;\" src=\"https://example.org/blog/i.png\">");
        Row("less", "1 < 2 > 0", "1 &lt; 2 &gt; 0");
        Row("comment", "a<!-- <b> -->b", "ab");
        Row("cut tag", "a<a href=\"x", "a<a href=\"https://example.org/blog/x\"></a>");
    }
    void Sanitizer()
    {
        QFETCH(QString, sIn);
        QFETCH(QString, sOut);
        QCOMPARE(HtmlSanitizer::Sanitize(sIn, kUrl), sOut);
    }

    void Titles()
    {
        QCOMPARE(HtmlSanitizer::TitleToPlainText("AT&amp;T&#8217;s <b>new</b> plan"), QString::fromUtf8("AT&T’s new plan"));
        QCOMPARE(HtmlSanitizer::TitleToPlainText("vector<int> & co"), QString("vector<int> & co"));
        QCOMPARE(HtmlSanitizer::DecodeEntities("&uuml;&hellip;&unknownname;"), QString::fromUtf8("ü…&unknownname;"));
        QCOMPARE(HtmlSanitizer::ToPlainText("<p>a</p><p>b&nbsp;c &lt;d&gt;</p>"), QString("a b c <d>"));
    }

    void Dates_data()
    {
        QTest::addColumn<QString>("sIn");
        QTest::addColumn<QString>("sOut");
        QTest::newRow("rfc") << "Thu, 31 Dec 2026 23:30:05 +0100" << "2026-12-31T22:30:05Z";
        QTest::newRow("gmt") << "Fri, 1 Jan 2027 08:00:00 GMT" << "2027-01-01T08:00:00Z";
        QTest::newRow("zone") << "1 Jan 27 08:00 EST" << "2027-01-01T13:00:00Z";
        QTest::newRow("negative") << "01 January 2027 08:00:00 -03:30" << "2027-01-01T11:30:00Z";
        QTest::newRow("iso") << "2027-01-01T08:00:00+02:00" << "2027-01-01T06:00:00Z";
        QTest::newRow("iso fraction") << "2027-01-01T08:00:00.123456Z" << "2027-01-01T08:00:00Z";
        QTest::newRow("date only") << "2027-01-01" << "2027-01-01T00:00:00Z";
        QTest::newRow("nonsense") << "yesterday" << "";
    }
    void Dates()
    {
        QFETCH(QString, sIn);
        QFETCH(QString, sOut);
        QCOMPARE(FeedParser::ParseDate(sIn).toString(Qt::ISODate), sOut);
    }

    void Rss()
    {
        const SParsedFeed feed = FeedParser::Parse(
            "\n<?xml version=\"1.0\"?><rss version=\"2.0\" xmlns:content=\"http://purl.org/rss/1.0/modules/content/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\""
            " xmlns:atom=\"http://www.w3.org/2005/Atom\" xmlns:media=\"http://search.yahoo.com/mrss/\"><channel><title>T&nbsp;1</title>"
            "<atom:link href=\"https://example.org/self\" rel=\"self\"/><link>https://example.org/</link><image><title>Wrong</title><link>https://wrong.org</link></image>"
            "<item><title>A &amp;amp; B</title><media:title>Wrong</media:title><link>/a</link><guid isPermaLink=\"false\">g1</guid><description>short</description>"
            "<content:encoded><![CDATA[<p>long <img src=\"b.png\"></p>]]></content:encoded><dc:creator>Me</dc:creator><pubDate>Fri, 01 Jan 2027 08:00:00 +0000</pubDate>"
            "<enclosure url=\"https://example.org/x.mp3\" type=\"audio/mpeg\" length=\"1\"/></item>"
            "<item><description>no title</description><guid>https://example.org/b</guid></item></channel></rss>", kUrl);
        QVERIFY2(feed.bOk, qPrintable(feed.sError));
        QCOMPARE(feed.sTitle, QString("T 1"));
        QCOMPARE(feed.sWebsite, QString("https://example.org/"));
        QCOMPARE(feed.aItems.size(), 2);
        QCOMPARE(feed.aItems[0].sTitle, QString("A & B"));
        QCOMPARE(feed.aItems[0].sUrl, QString("https://example.org/a"));
        QCOMPARE(feed.aItems[0].sHtml, QString("<p>long <img src=\"https://example.org/b.png\"></p>"));
        QCOMPARE(feed.aItems[0].sAuthor, QString("Me"));
        QCOMPARE(feed.aItems[0].sEnclosure, QString("https://example.org/x.mp3"));
        QCOMPARE(feed.aItems[1].sUrl, QString("https://example.org/b"));
    }

    void Rdf()
    {
        const SParsedFeed feed = FeedParser::Parse("<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\" xmlns=\"http://purl.org/rss/1.0/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
            "<channel><title>R</title><link>https://example.org</link></channel><item><title>I</title><link>https://example.org/1</link><dc:date>2027-01-01T00:00:00Z</dc:date></item></rdf:RDF>", kUrl);
        QVERIFY(feed.bOk);
        QCOMPARE(feed.sTitle, QString("R"));
        QCOMPARE(feed.aItems.size(), 1);
        QCOMPARE(feed.aItems[0].sGuid, QString("https://example.org/1"));
        QVERIFY(feed.aItems[0].dtPublished.isValid());
    }

    void Atom()
    {
        const SParsedFeed feed = FeedParser::Parse("<feed xmlns=\"http://www.w3.org/2005/Atom\"><title type=\"text\">F</title><link rel=\"self\" href=\"/s\"/><link href=\"/\"/>"
            "<author><name>X</name></author>"
            "<entry><title type=\"html\">&lt;b&gt;x&lt;/b&gt;</title><id>1</id><link rel=\"edit\" href=\"/e\"/><link rel=\"alternate\" href=\"/1\"/><updated>2027-01-01T10:00:00Z</updated>"
            "<published>2027-01-01T08:00:00Z</published><author><name>N</name><uri>u</uri></author><content type=\"xhtml\"><div xmlns=\"http://www.w3.org/1999/xhtml\"><p>a &lt; <br/>b</p></div></content></entry>"
            "<entry><title>y</title><id>2</id><content>1 &lt; 2</content></entry></feed>", kUrl);
        QVERIFY(feed.bOk);
        QCOMPARE(feed.sTitle, QString("F"));
        QCOMPARE(feed.sWebsite, QString("https://example.org/"));
        QCOMPARE(feed.aItems.size(), 2);
        QCOMPARE(feed.aItems[0].sTitle, QString("x"));
        QCOMPARE(feed.aItems[0].sUrl, QString("https://example.org/1"));
        QCOMPARE(feed.aItems[0].sAuthor, QString("N"));
        QCOMPARE(feed.aItems[0].sHtml, QString("<div><p>a &lt; <br>b</p></div>"));
        QCOMPARE(feed.aItems[0].dtPublished.toString(Qt::ISODate), QString("2027-01-01T08:00:00Z"));
        QCOMPARE(feed.aItems[1].sHtml, QString("1 &lt; 2"));
    }

    void DamagedFeeds()
    {
        QVERIFY(!FeedParser::Parse("", kUrl).bOk);
        QVERIFY(!FeedParser::Parse("<html><body>x</body></html>", kUrl).bOk);
        const SParsedFeed feed = FeedParser::Parse("<rss><channel><item><title>1</title></item><item><title>2</ti", kUrl);
        QVERIFY(feed.bOk);
        QCOMPARE(feed.aItems.size(), 1);
        // Same guid twice: both articles stay, real duplicates do not
        QCOMPARE(FeedParser::Parse("<rss><channel><item><title>1</title><guid>x</guid></item><item><title>2</title><guid>x</guid></item>"
                                   "<item><title>2</title><guid>x</guid></item></channel></rss>", kUrl).aItems.size(), 2);
    }

    void Discovery()
    {
        QCOMPARE(FeedParser::FindFeedInHtml("<link rel=stylesheet href=a.css><LINK href='/f?a=1&amp;b=2' type='application/rss+xml'>", kUrl).toString(), QString("https://example.org/f?a=1&b=2"));
        QVERIFY(FeedParser::FindFeedInHtml("<html></html>", kUrl).isEmpty());
    }

    void Database()
    {
        QTemporaryDir dir;
        QString sError;
        {
            CDatabase db;
            QVERIFY2(db.Open(dir.filePath("t.db"), &sError), qPrintable(sError));
            const qint64 nGroup = db.AddGroup("G", 0);
            const qint64 nFeed = db.AddFeed("https://example.org/1", "", "", nGroup);
            QVERIFY(nFeed);
            QCOMPARE(db.AddFeed("https://example.org/1", "twice", "", 0), 0);
            const qint64 nOther = db.AddFeed("https://example.org/2", "Mine", "", 0);

            SParsedFeed feed = FeedParser::Parse("<rss><channel><title>Name</title><item><title>new 100%</title><guid>2</guid><description>Apfel &lt;b class='hidden'&gt;Birne&lt;/b&gt;</description></item>"
                                                 "<item><title>old_</title><guid>1</guid></item></channel></rss>", kUrl);
            QCOMPARE(db.StoreFeed(nFeed, feed, "e", ""), 2);
            QCOMPARE(db.StoreFeed(nOther, feed, "", ""), 2);
            QCOMPARE(db.Feed(nFeed).sName, QString("Name"));
            QCOMPARE(db.Feed(nOther).sName, QString("Mine"));
            QCOMPARE(db.Feed(nFeed).nUnread, 2);

            QList<qint64> aIds = db.ArticleIds({ nFeed }, true, {});
            QCOMPARE(aIds.size(), 2);
            QCOMPARE(db.Articles(aIds).first().sTitle, QString("new 100%"));     // order of the feed without dates

            // Correction: no new article, stays read
            db.SetRead({ aIds.first() }, true);
            feed.aItems[0].sTitle = "corrected";
            QCOMPARE(db.StoreFeed(nFeed, feed, "", ""), 0);
            QCOMPARE(db.Articles({ aIds.first() }).first().sTitle, QString("corrected"));
            QVERIFY(db.Articles({ aIds.first() }).first().bRead);
            QCOMPARE(db.ArticleIds({ nFeed }, true, {}).size(), 1);

            QCOMPARE(db.ArticleIds({}, false, "birne apfel").size(), 2);
            QCOMPARE(db.ArticleIds({}, false, "hidden").size(), 0);
            QCOMPARE(db.ArticleIds({}, false, "100%").size(), 1);
            QCOMPARE(db.ArticleIds({}, false, "_").size(), 2);

            QVERIFY(!db.SetFeed(nOther, "x", "https://example.org/1"));
            db.DeleteGroup(nGroup);
            QCOMPARE(db.Feeds().size(), 1);
            QCOMPARE(db.ArticleIds({}, false, {}).size(), 2);
        }
        {
            CDatabase db;
            QVERIFY(db.Open(dir.filePath("t.db"), &sError));
            QCOMPARE(db.Feeds().size(), 1);
        }
        QFile file(dir.filePath("broken.db"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(5000, 'x'));
        file.close();
        CDatabase dbBroken;
        QVERIFY(!dbBroken.Open(file.fileName(), &sError));
    }

    void OpmlRoundTrip()
    {
        QTemporaryDir dir;
        CDatabase db;
        QVERIFY(db.Open(dir.filePath("t.db"), nullptr));
        // As written by GreatNews
        QByteArray baOpml = "<opml version=\"1.1\"><head/><body><outline text=\"Blogs\" title=\"Blogs\" description=\"\" htmlUrl=\"\">"
            "<outline type=\"rss\" text=\"A &amp; B\" title=\"A\" xmlUrl=\"http://a.org/rss\" htmlUrl=\"http://a.org\"/><outline text=\"Sub\"><outline text=\"C\" xmlUrl=\"http://c.org/rss\"/></outline></outline>"
            "<outline text=\"D\" xmlUrl=\"http://d.org/rss\"/><outline text=\"bad\" xmlUrl=\"file:///etc/passwd\"/></body></opml>";
        QBuffer buffer(&baOpml);
        buffer.open(QIODevice::ReadOnly);
        QList<qint64> aNew;
        QVERIFY(Opml::Import(buffer, db, aNew, nullptr));
        QCOMPARE(aNew.size(), 3);
        QCOMPARE(db.Groups().size(), 2);

        QBuffer out;
        out.open(QIODevice::ReadWrite);
        QVERIFY(Opml::Export(out, db));
        out.seek(0);
        aNew.clear();
        QVERIFY(Opml::Import(out, db, aNew, nullptr));      // nothing twice
        QCOMPARE(aNew.size(), 0);
        QCOMPARE(db.Groups().size(), 2);

        QByteArray baDamaged = baOpml.left(250);
        QBuffer damaged(&baDamaged);
        damaged.open(QIODevice::ReadOnly);
        QString sError;
        QVERIFY(!Opml::Import(damaged, db, aNew, &sError));
        QVERIFY(!sError.isEmpty());
    }

    void Update()
    {
        CServer server;
        const QByteArray baFeed = "<rss><channel><title>S</title><item><title>1</title></item></channel></rss>";
        server.m_answers["/feed"] = CServer::Ok(baFeed, "ETag: \"v1\"\r\n");
        server.m_answers["/moved"] = "HTTP/1.1 301 Moved\r\nLocation: /feed2\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
        server.m_answers["/feed2"] = CServer::Ok(baFeed);
        server.m_answers["/page"] = CServer::Ok("<html><head><link rel=alternate type=\"application/rss+xml\" href=\"/feed3\"></head><p>x<br></html>");
        server.m_answers["/feed3"] = CServer::Ok(baFeed);

        QTemporaryDir dir;
        CDatabase db;
        QVERIFY(db.Open(dir.filePath("t.db"), nullptr));
        const qint64 nFeed = db.AddFeed(server.Url("/feed"), {}, {}, 0);
        const qint64 nMoved = db.AddFeed(server.Url("/moved"), {}, {}, 0);
        const qint64 nPage = db.AddFeed(server.Url("/page"), {}, {}, 0);
        const qint64 nMissing = db.AddFeed(server.Url("/missing"), {}, {}, 0);
        const qint64 nInvalid = db.AddFeed("ftp://x", {}, {}, 0);

        CFeedUpdater updater(db);
        QSignalSpy spy(&updater, &CFeedUpdater::Finished);
        updater.Update({ nFeed, nMoved, nPage, nMissing, nInvalid });
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(0).toInt(), 3);
        QCOMPARE(spy.first().at(1).toInt(), 2);
        QCOMPARE(db.Feed(nMoved).nUnread, 1);
        QCOMPARE(db.Feed(nPage).sUrl, server.Url("/feed3"));
        QCOMPARE(db.Feed(nPage).sName, QString("S"));
        QVERIFY(!db.Feed(nMissing).sError.isEmpty());

        // Second time: the server answers 304
        server.m_aRequests.clear();
        updater.Update({ nFeed });
        QVERIFY(spy.wait(5000));
        QVERIFY(server.m_aRequests.first().toLower().contains("if-none-match"));
        QVERIFY(db.Feed(nFeed).sError.isEmpty());
        QCOMPARE(db.Feed(nFeed).nUnread, 1);
    }
};

QTEST_MAIN(CCoreTest)
#include "core_test.moc"
