#include "platform/SecretStore.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <dpapi.h>
#include <wincred.h>
#endif

namespace skyrix {

namespace {
QString targetName(const QString &name)
{
    return QStringLiteral("Skyrix Code/") + name;
}
QByteArray entropyFor(const QString &name)
{
    return QByteArrayLiteral("skyrix-code:secret:v1:") + name.toUtf8();
}
} // namespace

#ifdef Q_OS_WIN

QByteArray protectSecret(const QByteArray &plain, const QString &name)
{
    QByteArray entropy = entropyFor(name);
    DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE *>(const_cast<char *>(plain.data()))};
    DATA_BLOB ent{DWORD(entropy.size()), reinterpret_cast<BYTE *>(entropy.data())};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Skyrix Code", &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    QByteArray result(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}

QByteArray unprotectSecret(const QByteArray &cipher, const QString &name)
{
    QByteArray entropy = entropyFor(name);
    DATA_BLOB in{DWORD(cipher.size()), reinterpret_cast<BYTE *>(const_cast<char *>(cipher.data()))};
    DATA_BLOB ent{DWORD(entropy.size()), reinterpret_cast<BYTE *>(entropy.data())};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    QByteArray result(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}

namespace {
class WindowsSecretStore : public ISecretStore {
public:
    bool available() const override { return true; }

    bool write(const QString &name, const QString &secret, QString *error) override
    {
        QByteArray plain = secret.toUtf8();
        const QByteArray cipher = protectSecret(plain, name);
        SecureZeroMemory(plain.data(), size_t(plain.size()));
        if (cipher.isEmpty()) {
            if (error)
                *error = QStringLiteral("Windows could not encrypt the key (DPAPI).");
            return false;
        }
        const std::wstring target = targetName(name).toStdWString();
        CREDENTIALW cred{};
        cred.Type = CRED_TYPE_GENERIC;
        cred.TargetName = const_cast<LPWSTR>(target.c_str());
        cred.CredentialBlobSize = DWORD(cipher.size());
        cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(cipher.data()));
        cred.Persist = CRED_PERSIST_LOCAL_MACHINE; // this user, this machine; never roams
        static wchar_t user[] = L"Skyrix Code";
        cred.UserName = user;
        if (!CredWriteW(&cred, 0)) {
            if (error)
                *error = QStringLiteral("Windows Credential Manager refused the key (error %1).")
                             .arg(GetLastError());
            return false;
        }
        return true;
    }

    std::optional<QString> read(const QString &name) const override
    {
        const std::wstring target = targetName(name).toStdWString();
        PCREDENTIALW cred = nullptr;
        if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &cred))
            return std::nullopt;
        const QByteArray cipher(reinterpret_cast<const char *>(cred->CredentialBlob),
                                int(cred->CredentialBlobSize));
        CredFree(cred);
        QByteArray plain = unprotectSecret(cipher, name);
        if (plain.isEmpty())
            return std::nullopt;
        QString value = QString::fromUtf8(plain);
        SecureZeroMemory(plain.data(), size_t(plain.size()));
        return value;
    }

    bool remove(const QString &name) override
    {
        const std::wstring target = targetName(name).toStdWString();
        return CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0);
    }
};
} // namespace

std::unique_ptr<ISecretStore> createPlatformSecretStore()
{
    return std::make_unique<WindowsSecretStore>();
}

#else

QByteArray protectSecret(const QByteArray &, const QString &) { return {}; }
QByteArray unprotectSecret(const QByteArray &, const QString &) { return {}; }

namespace {
class UnavailableSecretStore : public ISecretStore {
public:
    bool available() const override { return false; }
    bool write(const QString &, const QString &, QString *error) override
    {
        if (error)
            *error = QStringLiteral("Secure key storage is not available on this platform yet.");
        return false;
    }
    std::optional<QString> read(const QString &) const override { return std::nullopt; }
    bool remove(const QString &) override { return false; }
};
} // namespace

std::unique_ptr<ISecretStore> createPlatformSecretStore()
{
    return std::make_unique<UnavailableSecretStore>();
}

#endif

} // namespace skyrix
