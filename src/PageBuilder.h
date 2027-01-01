#ifndef PAGEBUILDER_H
#define PAGEBUILDER_H

#include "Database.h"

// What is on the page besides the articles
struct SPageInfo
{
    int     nPage = 0;          // from 0
    int     nPages = 1;
    bool    bShowFeedNames = false;
    bool    bShowImages = true;
    bool    bUnreadOnly = false;
    bool    bSearching = false;
    QString sStyle;             // CSS
};

// HTML page with the articles. Links with the scheme "mkrss" are commands for CMainWindow::OnPageCommand():
// toggle/<article>, first, previous, next, last, showall
namespace PageBuilder
{
    QString Build(const QList<SArticle>& aArticles, const SPageInfo& info);
}

#endif // PAGEBUILDER_H
