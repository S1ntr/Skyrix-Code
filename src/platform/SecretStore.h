#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

#include <memory>
#include <optional>

namespace skyrix {

// Storage for API keys. Implementations must never write a secret in plain text
// to disk, settings or logs.
class ISecretStore {
public:
    virtual ~ISecretStore() = default;
    virtual bool available() const = 0;
    virtual bool write(const QString &name, const QString &secret, QString *error = nullptr) = 0;
    virtual std::optional<QString> read(const QString &name) const = 0;
    virtual bool remove(const QString &name) = 0;
};

// Test double: keeps secrets in memory only.
class InMemorySecretStore : public ISecretStore {
public:
    bool available() const override { return true; }
    bool write(const QString &name, const QString &secret, QString *) override
    {
        m_items.insert(name, secret);
        return true;
    }
    std::optional<QString> read(const QString &name) const override
    {
        if (!m_items.contains(name))
            return std::nullopt;
        return m_items.value(name);
    }
    bool remove(const QString &name) override { return m_items.remove(name) > 0; }

private:
    QHash<QString, QString> m_items;
};

// Platform store:
// - Windows: the key is first encrypted with DPAPI (CryptProtectData, bound to the
//   current Windows user, with an app-specific entropy), then the ciphertext is kept
//   in Windows Credential Manager. Reading it back requires the same user session
//   *and* the entropy, so the credential's raw blob is useless to other software.
// - macOS: the user's login Keychain (generic password, service "Skyrix Code", never synced).
// - Linux: the Secret Service (GNOME Keyring, KWallet) through libsecret, loaded at run time.
// Where none of these exists the store refuses to save rather than fall back to plain text.
std::unique_ptr<ISecretStore> createPlatformSecretStore();

// Exposed for tests: DPAPI wrap/unwrap (Windows only; returns empty elsewhere).
QByteArray protectSecret(const QByteArray &plain, const QString &name);
QByteArray unprotectSecret(const QByteArray &cipher, const QString &name);

} // namespace skyrix
