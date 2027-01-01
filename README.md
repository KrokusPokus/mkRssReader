# mkRssReader

A Qt6 feed reader for Linux that shows the articles of a feed as a newspaper page: several complete articles in two columns, page by page.
Layout and operation follow [GreatNews](https://github.com/KrokusPokus/GreatNews) by CurioStudio; the code is new.

## Features

- RSS 0.9x/2.0, RSS 1.0 and Atom; entering the address of a website finds the feed it announces
- Groups (nested), order and groups by drag and drop, import and export as OPML; OPML files can also be opened from the file manager or with `mkRssReader file.opml`
- Updates at program start and on request (F5), not in the background; unchanged feeds are not downloaded again (ETag, Last-Modified)
- Search in title, text and author (Ctrl+F; every word must occur)
- Articles are shown without scripts, frames and foreign styles. Links open in the default browser.

## Usage

Going on to the next page marks the page as read. After the last page comes the next feed with unread articles.
The dot in front of a title toggles between read and unread. Articles marked as read stay on the page until the feed is opened again.

| Key | Action |
|---|---|
| F7 | Mark feed as read, go to the next one with unread articles |
| Ctrl+Page Down / Page Up | Next / previous page |
| Ctrl+M / Ctrl+R / Ctrl+Shift+G | Mark page / feed / everything as read |
| Ctrl+U | Unread articles only |
| Ctrl+F, Esc | Search |
| F5 / Ctrl+F5 | Update all feeds / the selected ones |
| Ctrl+N, F2 | Add / edit feed |
| F6, F12 | Focus / hide feed tree |
| Ctrl++, Ctrl+-, Ctrl+0 | Zoom |

## Files

- `~/.config/mkProjects/mkRssReader.conf`: settings
- `~/.config/mkProjects/mkRssReader.css`: own style (optional), replaces [res/default.css](res/default.css) completely. The class names are mostly those of GreatNews.
- `~/.local/share/mkProjects/mkRssReader.db`: feeds and articles (SQLite). Articles are never deleted automatically.
- `~/.local/state/mkProjects/mkRssReader_state.conf`: window and view

## Requirements

- Qt ≥ 6.8 (Core, Gui, Widgets, Network, Sql with SQLite, WebEngineWidgets, LinguistTools), CMake ≥ 3.19 and a C++ compiler

On Arch Linux:

```bash
sudo pacman -S --needed base-devel cmake qt6-base qt6-svg qt6-tools qt6-webengine
```

## Building and installing

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build --parallel
sudo cmake --install build                   # installs system-wide
sudo xargs rm < build/install_manifest.txt   # uninstalls again
```

For development, `./build.sh` builds into `build/bin/` without installing, and `./build_lupdate.sh` updates the
translation sources in `i18n/*.ts`. With `-DBUILD_TESTING=ON`, `ctest` runs the tests in `test/`.

## License

The program icon is that of GreatNews (GPL).

GPL-3.0-only, see [LICENSE](LICENSE).
