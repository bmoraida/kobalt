# Kobalt for Kindle: experimental test build

This is an experimental reader for jailbroken Kindles. Keep a backup of your books and Kobalt profile. This ZIP does not install a jailbreak, launcher or firmware update.

The launcher accepts these models. Earlier Kobalt builds were tested on a physical standard Paperwhite 5. The Colorsoft preview also has a hardware report, as noted below. Kindle support is experimental.

| Model | Firmware target | Display adapter |
| --- | --- | --- |
| Paperwhite 5 (11th generation), standard edition | 5.19.2 | MediaTek |
| Kindle Basic (2022) | 5.19.2 | MediaTek |
| Paperwhite 4 (10th generation) | 5.18.1.1.1 | Rex |
| Kindle Basic (2019) | 5.18.1.1.1 | Rex |
| Paperwhite 3 (7th generation), separate softfp package | 5.13.5 | i.MX6 |
| Colorsoft (first generation), separate Colorsoft package | 5.20.1 (emulated), 5.20.2 (reported working on hardware with Vera) | MediaTek RGB |

Use the package for a listed model. Firmware versions in the table record test coverage. The launcher checks model and runtime compatibility at startup. Rex models use ordinary page turns and have no warm light.

The Colorsoft model check covers the first-generation Signature Edition (2024) and standard and Kids models (2025). The 2026 Colorsoft releases and Kindle Scribe Colorsoft are outside the launcher allowlist. See [Amazon's device identification guide](https://digprjsurvey.amazon.com/csad/help/node/Tnx3eeuXDtZL0Q91ms).

Use the matching target's package. PW3 softfp firmware requires its own build. New firmware can change the userspace ABI, framebuffer format, or stock input and power services, so a passing check on one version does not establish compatibility for future versions.

## Before installation

- Complete the jailbreak and its required post-install steps for your exact model and firmware. Follow the jailbreak project's instructions for update protection.
- To launch from the Kindle Library, your jailbreak setup must support [scriptlets](https://kindlemodding.org/kindle-dev/scriptlets.html). You can also use an extension launcher. The tested PW5 setup uses KUALA on firmware 5.19.2.
- Disable the stock device passcode before launching Kobalt. The launcher refuses to start while it is enabled.
- Have enough free USB storage for the extracted package, books and reading data.
- SSH is optional. Normal installation uses USB file transfer.

Use the current [Kindle Modding guide](https://kindlemodding.org/) for jailbreak and launcher setup. KOReader's [Kindle installation guide](https://github.com/koreader/koreader/wiki/Installation-on-Kindle-devices) also explains launcher choices. Kobalt is not installed through KOReader's package-manager commands.

## Install

1. Exit any running Kobalt or KOReader session and wait for Kindle Home.
2. Connect the Kindle for USB file transfer. If USB networking is enabled, switch to USB storage mode using your jailbreak's tools.
3. Extract the ZIP on your computer. Copy the `kobalt` folder and the contents of `extensions` to the top level of the Kindle USB storage. Merge `extensions` with the existing folder. Do not replace or delete other launchers' folders.
4. Confirm that `kobalt/bin/kobalt` and `extensions/kobalt/menu.json` are on the device. They must not be inside an extra ZIP-named folder. `INSTALL.md` and `Kobalt-build.json` are reference files and do not need to be copied.
5. Copy `documents/Kobalt.sh` from the ZIP into your Kindle’s `documents` folder. Put any DRM-free EPUBs you want to read in that folder too.
6. Eject the Kindle safely. Tap **Kobalt** in the Kindle Library. If your setup uses KUALA, open it and select **Start Kobalt experimental**. The Kobalt Library should appear.

The package includes its own Qt libraries. It does not replace stock firmware libraries or KOReader files.

## Use and exit

Use **Rescan all folders** in Library folders after adding EPUBs over USB. The Kindle scans its `documents` folder by default. **Library folders → Add folder** lets you choose another folder in user storage; **Open book** lets you choose a single EPUB. Open a book from the Library. The Library arrow in the reader closes the book. The Library's three-dot menu contains **Exit Kobalt**. Wait for Kindle Home before copying files or launching another reader. The launcher resumes the paused stock interface and opens Home.

If you choose a folder in **Library → Sleep wallpapers**, the Library can show a random image from it when the Kindle locks. Otherwise, the selected sleep design uses the most recently opened book that has not been marked unread. A private book stays anonymous. Designs that need a reading page use the cached cover when available. A cover-only design with no eligible cover uses the plain Kobalt sleep screen.

For a first test, check taps, page turns, a full refresh after closing a menu, brightness, warmth, battery, sleep and wake. Open and close a book several times, then exit to Kindle Home. Report the model, firmware, source revision from `Kobalt-build.json`, exact action and result. Remove private information before sharing logs from `kobalt/logs`.

## Update, roll back or remove

The personal Colorsoft package uses KPM. Exit Kobalt to Kindle Home and run
`;kpm update`, then `;kpm upgrade` in the Home search bar. The upgrade
command checks all installed KPM packages. To update only Kobalt, use
`;kpm install kobalt` after refreshing the index. See the
[GitHub KPM feed](https://github.com/bmoraida/kobalt-kpm) for one-time setup.

Exit Kobalt and wait for Kindle Home first. Back up the entire `kobalt` folder, especially `kobalt/data`, before an update. Copy the new package over the old runtime and preserve `kobalt/data`. If you launch from the Kindle Library, also update `documents/Kobalt.sh`. The ZIP contains no profile and should not replace it. Keep the ZIP and build manifest together so you can identify the installed version.

To roll back, restore the previous runtime and its matching profile backup together. A newer profile is not guaranteed to work with an older build.

To remove Kobalt, back up your profile, then delete `kobalt`, `extensions/kobalt` and `documents/Kobalt.sh` through USB storage. Leave all other extension folders and your books alone.

## If the screen stops responding

Allow a few minutes for normal exit recovery. If it does not recover, hold the power button until the Kindle restarts using its normal forced-restart procedure. The launcher does not install Kobalt as a boot service. After reboot, use USB storage to remove or replace the package before retrying. Do not repeatedly launch Kobalt while an earlier session is still exiting.

Experimental builds can still freeze or fail to restore the stock interface. Emulator tests do not establish physical panel behavior, standby power use or USB recovery. Only install on a device whose normal restart and jailbreak recovery procedures you understand.
