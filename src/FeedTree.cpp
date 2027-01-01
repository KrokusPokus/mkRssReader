#include "FeedTree.h"

#include <QDropEvent>
#include <QHeaderView>
#include <QIcon>
#include <QTreeWidgetItemIterator>

#include <functional>

namespace {

constexpr int kTypeRole   = Qt::UserRole;
constexpr int kIdRole     = Qt::UserRole + 1;
constexpr int kNameRole   = Qt::UserRole + 2;
constexpr int kUnreadRole = Qt::UserRole + 3;

CFeedTree::EType TypeOf(const QTreeWidgetItem* pItem)
{
    return static_cast<CFeedTree::EType>(pItem->data(0, kTypeRole).toInt());
}

qint64 IdOf(const QTreeWidgetItem* pItem)
{
    return pItem->data(0, kIdRole).toLongLong();
}

QTreeWidgetItem* NewItem(QTreeWidgetItem* pParent, CFeedTree::EType eType, qint64 nId, const QString& sName)
{
    auto* pItem = new QTreeWidgetItem(pParent);
    pItem->setData(0, kTypeRole, int(eType));
    pItem->setData(0, kIdRole, nId);
    pItem->setData(0, kNameRole, sName);
    pItem->setText(0, sName);
    const bool bFeed = eType == CFeedTree::EType::Feed;
    pItem->setIcon(0, QIcon::fromTheme(bFeed ? QStringLiteral("application-rss+xml") : QStringLiteral("folder")));
    Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (!bFeed)
        flags |= Qt::ItemIsDropEnabled;
    if (eType != CFeedTree::EType::Root)
        flags |= Qt::ItemIsDragEnabled;
    pItem->setFlags(flags);
    return pItem;
}

} // namespace

CFeedTree::CFeedTree(CDatabase& db, QWidget* pParent)
    : QTreeWidget(pParent)
    , m_db(db)
{
    setColumnCount(1);
    header()->hide();
    setFrameShape(QFrame::NoFrame);
    setUniformRowHeights(true);
    setDragDropMode(QAbstractItemView::InternalMove);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setContextMenuPolicy(Qt::CustomContextMenu);
    invisibleRootItem()->setFlags(invisibleRootItem()->flags() & ~Qt::ItemIsDropEnabled);   // nothing next to "All Feeds"

    connect(this, &QTreeWidget::currentItemChanged, this, [this]() {
        if (!m_bReloading)
            emit SelectionChanged();
    });
    const auto OnExpanded = [this](QTreeWidgetItem* pItem, bool bExpanded) {
        if (!m_bReloading && TypeOf(pItem) == EType::Group)
            m_db.SetGroupExpanded(IdOf(pItem), bExpanded);
    };
    connect(this, &QTreeWidget::itemExpanded, this, [OnExpanded](QTreeWidgetItem* pItem) { OnExpanded(pItem, true); });
    connect(this, &QTreeWidget::itemCollapsed, this, [OnExpanded](QTreeWidgetItem* pItem) { OnExpanded(pItem, false); });
}

QList<QTreeWidgetItem*> CFeedTree::Items() const
{
    QList<QTreeWidgetItem*> aItems;
    for (QTreeWidgetItemIterator it(const_cast<CFeedTree*>(this)); *it; ++it)
        aItems.append(*it);
    return aItems;
}

void CFeedTree::Reload()
{
    const EType eType = CurrentType();
    const qint64 nId = CurrentId();
    m_bReloading = true;
    clear();

    auto* pRoot = NewItem(invisibleRootItem(), EType::Root, 0, tr("All Feeds"));
    const QList<SGroup> aGroups = m_db.Groups();
    const std::function<void(QTreeWidgetItem*, qint64)> AddGroups = [&](QTreeWidgetItem* pParent, qint64 nParent) {
        for (const SGroup& group : aGroups) {
            if (group.nParent != nParent)
                continue;
            auto* pItem = NewItem(pParent, EType::Group, group.nId, group.sName);
            AddGroups(pItem, group.nId);
        }
    };
    AddGroups(pRoot, 0);

    QHash<qint64, QTreeWidgetItem*> groupItems = { { 0, pRoot } };
    for (QTreeWidgetItem* pItem : Items())
        if (TypeOf(pItem) == EType::Group)
            groupItems.insert(IdOf(pItem), pItem);
    for (const SFeed& feed : m_db.Feeds())
        NewItem(groupItems.value(feed.nGroup, pRoot), EType::Feed, feed.nId, feed.sName);

    pRoot->setExpanded(true);
    for (const SGroup& group : aGroups)
        if (QTreeWidgetItem* pItem = groupItems.value(group.nId))
            pItem->setExpanded(group.bExpanded);

    UpdateFeeds();
    Select(eType, nId);
    m_bReloading = false;
}

void CFeedTree::UpdateFeeds()
{
    QHash<qint64, SFeed> feeds;
    for (const SFeed& feed : m_db.Feeds())
        feeds.insert(feed.nId, feed);
    if (QTreeWidgetItem* pRoot = topLevelItem(0))
        UpdateItem(pRoot, feeds);
}

int CFeedTree::UpdateItem(QTreeWidgetItem* pItem, const QHash<qint64, SFeed>& feeds)
{
    int nUnread = 0;
    if (TypeOf(pItem) == EType::Feed) {
        const SFeed feed = feeds.value(IdOf(pItem));
        nUnread = feed.nUnread;
        pItem->setData(0, kNameRole, feed.sName.isEmpty() ? feed.sUrl : feed.sName);
        pItem->setToolTip(0, feed.sError.isEmpty() ? feed.sUrl : feed.sUrl + QLatin1Char('\n') + feed.sError);
        pItem->setIcon(0, feed.sError.isEmpty() ? QIcon::fromTheme(QStringLiteral("application-rss+xml")) : QIcon::fromTheme(QStringLiteral("dialog-warning")));
    }
    for (int i = 0; i < pItem->childCount(); ++i)
        nUnread += UpdateItem(pItem->child(i), feeds);

    const QString sName = pItem->data(0, kNameRole).toString();
    pItem->setData(0, kUnreadRole, nUnread);
    pItem->setText(0, nUnread ? QStringLiteral("%1 (%2)").arg(sName, QString::number(nUnread)) : sName);
    QFont itemFont = font();
    itemFont.setBold(nUnread > 0);
    pItem->setFont(0, itemFont);
    return nUnread;
}

CFeedTree::EType CFeedTree::CurrentType() const
{
    return currentItem() ? TypeOf(currentItem()) : EType::Root;
}

qint64 CFeedTree::CurrentId() const
{
    return currentItem() ? IdOf(currentItem()) : 0;
}

QList<qint64> CFeedTree::CurrentFeeds() const
{
    QList<qint64> aFeeds;
    if (CurrentType() == EType::Root)
        return aFeeds;
    const std::function<void(const QTreeWidgetItem*)> Collect = [&](const QTreeWidgetItem* pItem) {
        if (TypeOf(pItem) == EType::Feed)
            aFeeds.append(IdOf(pItem));
        for (int i = 0; i < pItem->childCount(); ++i)
            Collect(pItem->child(i));
    };
    Collect(currentItem());
    if (aFeeds.isEmpty())
        aFeeds.append(0);       // empty group: no feed, not all
    return aFeeds;
}

bool CFeedTree::HasFeeds() const
{
    for (const QTreeWidgetItem* pItem : Items())
        if (TypeOf(pItem) == EType::Feed)
            return true;
    return false;
}

int CFeedTree::CurrentUnread() const
{
    return currentItem() ? currentItem()->data(0, kUnreadRole).toInt() : 0;
}

int CFeedTree::TotalUnread() const
{
    return topLevelItem(0) ? topLevelItem(0)->data(0, kUnreadRole).toInt() : 0;
}

QString CFeedTree::CurrentName() const
{
    return currentItem() ? currentItem()->data(0, kNameRole).toString() : QString();
}

void CFeedTree::Select(EType eType, qint64 nId)
{
    for (QTreeWidgetItem* pItem : Items()) {
        if (TypeOf(pItem) == eType && IdOf(pItem) == nId) {
            setCurrentItem(pItem);
            return;
        }
    }
    setCurrentItem(topLevelItem(0));
}

bool CFeedTree::SelectNextUnread()
{
    const QList<QTreeWidgetItem*> aItems = Items();
    const qsizetype nCurrent = aItems.indexOf(currentItem());
    for (qsizetype i = 1; i <= aItems.size(); ++i) {
        QTreeWidgetItem* pItem = aItems.at((nCurrent + i) % aItems.size());
        if (pItem != currentItem() && TypeOf(pItem) == EType::Feed && pItem->data(0, kUnreadRole).toInt() > 0) {
            setCurrentItem(pItem);      // opens collapsed groups, too
            return true;
        }
    }
    return false;
}

void CFeedTree::dropEvent(QDropEvent* pEvent)
{
    // Moving removes and inserts the item, which would change the selection in between
    m_bReloading = true;
    const EType eType = CurrentType();
    const qint64 nId = CurrentId();
    QTreeWidget::dropEvent(pEvent);
    SaveOrder();
    // Only when the drag is over: Qt still works with the items until then. Reload() sorts feeds behind groups and
    // restores the expanded state.
    QMetaObject::invokeMethod(this, [this, eType, nId]() {
        m_bReloading = true;
        Select(eType, nId);
        Reload();
        emit SelectionChanged();
    }, Qt::QueuedConnection);
}

void CFeedTree::SaveOrder()
{
    m_db.Begin();
    for (const QTreeWidgetItem* pItem : Items()) {
        const QTreeWidgetItem* pParent = pItem->parent();
        if (!pParent)
            continue;
        const int nPosition = pParent->indexOfChild(const_cast<QTreeWidgetItem*>(pItem));
        if (TypeOf(pItem) == EType::Group)
            m_db.MoveGroup(IdOf(pItem), IdOf(pParent), nPosition);
        else
            m_db.MoveFeed(IdOf(pItem), IdOf(pParent), nPosition);
    }
    m_db.Commit();
}
