# Personal Kindle features

This branch builds on Nico Verbruggen's Kobalt beta.11. The Kindle targets
share the upstream reader and Library. The personal Colorsoft build is
distributed through the [KPM feed](https://github.com/bmoraida/kobalt-kpm).
See [Building](building.md#kindle) for SDKs and targets.

| Feature | Personal additions |
| --- | --- |
| Kindle Library | Browse device storage, add a folder recursively or open one EPUB. Toggle dark mode or Wi-Fi, show author and series labels on covers, and delete a book file while keeping its reading data. |
| OPDS | Browse catalogs, configure an account and destination folder, and download EPUBs into the Library. |
| KOSync | **Check in the background** opens the book immediately. A wake check on Kindle waits for Wi-Fi to reconnect. A small **Syncing progress…** notice shows while a background check runs. |
| Reader menu | The Wi-Fi icon uses the same searching pulse as the Library. **Exit Kobalt** is a tile under Sync and About in Settings that opens an exit page with a confirmation button to return to Kindle Home. |
| Sleep wallpapers | Choose a wallpaper folder in the Kindle Library. The upstream sleep editor uses those pictures, and the Library can show a random picture on sleep. |
| Kindle reading fonts | Offer the stock reader's font families from device storage. |
| About | Identify the personal release as an unofficial Kindle build in the Library and reader settings. |
| KPM updates | Find update instructions in the Kobalt Library and run KPM from Kindle Home. See [Kindle updates](kindle-install.md#update-roll-back-or-remove). |

PW3 softfp support, Colorsoft RGBX and BGRX support, package formats, and
Kindle Home recovery are platform changes. They can form a shared Kindle
base if the personal features move to a branch on top of it. The Bible
picker is retired. The self-hosted sync server remains a proposal.
