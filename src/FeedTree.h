#ifndef FEEDTREE_H
#define FEEDTREE_H

#include "Database.h"

#include <QTreeWidget>

// Tree with the root "All Feeds", groups and feeds. Order and groups can be changed by drag and drop.
class CFeedTree : public QTreeWidget
{
    Q_OBJECT

public:
    enum class EType { Root, Group, Feed };

    explicit CFeedTree(CDatabase& db, QWidget* pParent = nullptr);

    void Reload();          // read everything from the database again; the selection stays
    void UpdateFeeds();     // unread counts, names, errors

    EType  CurrentType() const;
    qint64 CurrentId() const;
    QList<qint64> CurrentFeeds() const;     // feeds in the selection; empty for the root, which means all
    bool   HasFeeds() const;
    int    CurrentUnread() const;
    int    TotalUnread() const;
    QString CurrentName() const;

    void Select(EType eType, qint64 nId);
    bool SelectNextUnread();                // next feed after the selection with unread articles, in circles

signals:
    void SelectionChanged();

protected:
    void dropEvent(QDropEvent* pEvent) override;

private:
    QList<QTreeWidgetItem*> Items() const;  // in the order of display
    int  UpdateItem(QTreeWidgetItem* pItem, const QHash<qint64, SFeed>& feeds);
    void SaveOrder();

    CDatabase& m_db;
    bool       m_bReloading = false;
};

#endif // FEEDTREE_H
