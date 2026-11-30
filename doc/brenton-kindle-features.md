# Personal Kindle features

This branch builds on Nico Verbruggen's Kobalt beta.11. The Kindle targets
share the upstream reader and Library. The personal Colorsoft build is
distributed through the [KPM feed](https://git.bjcm.cloud/brenton/kobalt-kpm).
See [Building](building.md#kindle) for SDKs and targets.

| Feature | Personal additions |
| --- | --- |
| Kindle Library | Browse device storage, add a folder recursively or open one EPUB. Toggle dark mode or Wi-Fi, show author and series labels on covers, and delete a book file while keeping its reading data. |
| OPDS | Browse catalogs, configure an account and destination folder, and download EPUBs into the Library. |
| KOSync | **Check in the background** opens the book immediately and checks quietly. The Kindle also respects the user's radio-off setting. Upstream still owns the sync coordinator and **Jump ahead automatically** setting. |
| Sleep wallpapers | Choose a wallpaper folder in the Kindle Library. The upstream sleep editor uses those pictures, and the Library can show a random picture on sleep. |
| Kindle reading fonts | Offer the stock reader's font families from device storage. |
| About | Identify the personal release as an unofficial Kindle build in the Library and reader settings. |
| KPM updates | Check the configured feed from the Library and restart through the Kindle supervisor after installation. See [Kindle updates](kindle-install.md#update-roll-back-or-remove). |

PW3 softfp support, Colorsoft RGBX and BGRX support, package formats, and
Kindle Home recovery are platform changes. They can form a shared Kindle
base if the personal features move to a branch on top of it. The Bible
picker is retired. The self-hosted sync server remains a proposal.
