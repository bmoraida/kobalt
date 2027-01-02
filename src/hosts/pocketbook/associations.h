#pragma once
#include <QString>
#include <functional>

namespace kobalt::pocketbook {
inline const QString userExtensions = QStringLiteral("/mnt/ext1/system/config/extensions.cfg");
inline const QString firmwareExtensions = QStringLiteral("/ebrmain/config/extensions.cfg");
QString associationRecord();
bool supportsBookFile(const QString &name);

bool hasPriorProfile(const QString &profile);
bool takeIntegrationOffer(const QString &profile, bool firstLauncherStart,
                          const QString &extensionsPath, const QString &recordPath);

struct IntegrationChoices
{
    bool automatic;
    bool showLibrary;
};

enum class IntegrationResult { Saved, PreferencesError, AssociationError, RestoreError };
IntegrationResult selectIntegration(IntegrationChoices before, IntegrationChoices after,
                                    const std::function<bool(bool)> &saveLibrary,
                                    const QString &extensionsPath, const QString &recordPath,
                                    const QString &firmwarePath = firmwareExtensions);
// The installer and the app share a restore record for each registered extension.
// Only the user overrides change. Per-book handlers are separate.
bool isDefaultReader(const QString &extensionsPath);
bool setDefaultReader(const QString &extensionsPath, const QString &recordPath, bool enabled,
                      const QString &firmwarePath = firmwareExtensions);
} // namespace kobalt::pocketbook
