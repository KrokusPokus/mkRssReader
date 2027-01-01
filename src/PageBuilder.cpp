#include "PageBuilder.h"

#include <QCoreApplication>
#include <QLocale>

namespace {

struct SText
{
    Q_DECLARE_TR_FUNCTIONS(PageBuilder)
};

QString Pager(const SPageInfo& info)
{
    const auto Link = [](const char* pCommand, const QString& sText, bool bActive) {
        return bActive ? QStringLiteral("<a href=\"mkrss:%1\">%2</a>").arg(QLatin1String(pCommand), sText.toHtmlEscaped())
                       : QStringLiteral("<span>%1</span>").arg(sText.toHtmlEscaped());
    };
    const bool bFirst = info.nPage == 0;
    const bool bLast = info.nPage + 1 >= info.nPages;
    return QStringLiteral("<div class=\"gn_pager\">")
        + Link("first", QStringLiteral("|<"), !bFirst)
        + Link("previous", SText::tr("< Previous"), !bFirst)
        + QStringLiteral("<span class=\"gn_pagenumber\">") + SText::tr("Page %1/%2").arg(info.nPage + 1).arg(info.nPages) + QStringLiteral("</span>")
        + Link("next", SText::tr("Next >"), true)      // on the last page: next feed with unread articles
        + Link("last", QStringLiteral(">|"), !bLast)
        + QStringLiteral("</div>\n");
}

QString Article(const SArticle& article, const SPageInfo& info, bool bSingle)
{
    const QString sTitle = (article.sTitle.isEmpty() ? SText::tr("(no title)") : article.sTitle).toHtmlEscaped();
    QString sHtml = QStringLiteral("<div id=\"a%1\" class=\"%2 %3\">\n").arg(QString::number(article.nId),
        QLatin1String(bSingle ? "gn_story" : "gn_stories"), QLatin1String(article.bRead ? "gn_readitem" : "gn_unreaditem"));

    sHtml += QStringLiteral("<div class=\"gn_storytitle\"><a class=\"gn_mark\" href=\"mkrss:toggle/") + QString::number(article.nId)
        + QStringLiteral("\" title=\"") + SText::tr("Toggle read/unread").toHtmlEscaped() + QStringLiteral("\"></a>");
    if (article.sUrl.isEmpty())
        sHtml += sTitle;
    else
        sHtml += QStringLiteral("<a class=\"gn_storytitle\" href=\"") + article.sUrl.toHtmlEscaped() + QStringLiteral("\">") + sTitle + QStringLiteral("</a>");

    sHtml += QStringLiteral("</div>\n<div class=\"gn_storydetails\">") + article.sHtml
        + QStringLiteral("</div>\n<div class=\"gn_storyfooter\"><span class=\"gn_publishtime\">")
        + QLocale().toString(article.dtPublished.toLocalTime(), QLocale::ShortFormat).toHtmlEscaped() + QStringLiteral("</span>");
    if (info.bShowFeedNames)
        sHtml += QStringLiteral(" | ") + article.sFeedName.toHtmlEscaped();
    if (!article.sAuthor.isEmpty())
        sHtml += QStringLiteral(" | ") + article.sAuthor.toHtmlEscaped();
    if (!article.sEnclosure.isEmpty())
        sHtml += QStringLiteral(" | <a href=\"") + article.sEnclosure.toHtmlEscaped() + QStringLiteral("\">") + SText::tr("Attachment").toHtmlEscaped() + QStringLiteral("</a>");
    return sHtml + QStringLiteral("</div>\n</div>\n");
}

} // namespace

QString PageBuilder::Build(const QList<SArticle>& aArticles, const SPageInfo& info)
{
    // The policy is a second barrier behind HtmlSanitizer: no scripts, no frames, nothing but images from the network
    QString sHtml = QStringLiteral("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">\n"
        "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'; img-src %1; base-uri 'none'; form-action 'none'\">\n"
        "<meta name=\"referrer\" content=\"no-referrer\">\n<style>\n").arg(QLatin1String(info.bShowImages ? "http: https: data:" : "'none'"));
    sHtml += info.sStyle;
    sHtml += QStringLiteral("\n</style></head>\n<body class=\"%1\">\n").arg(QLatin1String(info.bShowImages ? "" : "gn_noimages"));

    if (aArticles.isEmpty()) {
        sHtml += QStringLiteral("<div class=\"gn_empty\"><p>") + (info.bSearching ? SText::tr("Nothing found.") : info.bUnreadOnly ? SText::tr("No unread articles.") : SText::tr("No articles."))
            + QStringLiteral("</p>");
        if (info.bUnreadOnly)
            sHtml += QStringLiteral("<p><a href=\"mkrss:showall\">") + SText::tr("Show read articles too") + QStringLiteral("</a></p>");
        sHtml += QStringLiteral("</div>\n");
    }
    else {
        const QString sPager = Pager(info);
        sHtml += sPager + QStringLiteral("<div class=\"gn_page\">\n");
        for (const SArticle& article : aArticles)
            sHtml += Article(article, info, aArticles.size() == 1);
        sHtml += QStringLiteral("</div>\n") + sPager;
    }
    return sHtml + QStringLiteral("</body></html>\n");
}
