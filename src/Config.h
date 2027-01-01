#ifndef CONFIG_H
#define CONFIG_H

#include <QString>

class QSettings;

// Settings file ~/.config/mkProjects/mkRssReader.conf
class CConfig
{
public:
    void Load(QSettings& settings);
    void Save(QSettings& settings) const;

    int  nUpdateMinutes = 30;       // 0: no automatic update
    bool bUpdateAtStart = true;
    int  nPageSize = 10;
    bool bShowImages = true;
};

#endif // CONFIG_H
