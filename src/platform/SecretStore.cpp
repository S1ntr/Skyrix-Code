#include "platform/SecretStore.h"

#ifdef Q_OS_WIN
// clang-format off: windows.h first
#include <windows.h>
#include <dpapi.h>
#include <wincred.h>
// clang-format on
#elif defined(Q_OS_MACOS)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

#include <algorithm>
#elif defined(Q_OS_LINUX)
#include <QLibrary>
#include <cstring>
#endif

namespace skyrix {

namespace {
QString targetName(const QString &name) { return QStringLiteral("Skyrix Code/") + name; }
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
    if (!CryptProtectData(&in, L"Skyrix Code", &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                          &out))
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

#if defined(Q_OS_MACOS)

namespace {
// The login Keychain: one generic password per key, service "Skyrix Code", account = name.
// Only this user can read it; the item never syncs to iCloud.
class MacSecretStore : public ISecretStore {
public:
    bool available() const override { return true; }

    bool write(const QString &name, const QString &secret, QString *error) override
    {
        QByteArray plain = secret.toUtf8();
        CFDataRef data =
            CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(plain.constData()), plain.size());
        std::fill(plain.begin(), plain.end(), '\0');
        CFMutableDictionaryRef query = baseQuery(name);
        CFMutableDictionaryRef change = CFDictionaryCreateMutable(
            nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(change, kSecValueData, data);
        OSStatus status = SecItemUpdate(query, change);
        if (status == errSecItemNotFound) {
            CFDictionarySetValue(query, kSecValueData, data);
            CFDictionarySetValue(query, kSecAttrSynchronizable, kCFBooleanFalse);
            CFDictionarySetValue(query, kSecAttrLabel, CFSTR("Skyrix Code"));
            status = SecItemAdd(query, nullptr);
        }
        CFRelease(change);
        CFRelease(query);
        CFRelease(data);
        if (status != errSecSuccess) {
            if (error)
                *error = QStringLiteral("The Keychain refused the key: %1").arg(message(status));
            return false;
        }
        return true;
    }

    std::optional<QString> read(const QString &name) const override
    {
        CFMutableDictionaryRef query = baseQuery(name);
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
        CFTypeRef result = nullptr;
        const OSStatus status = SecItemCopyMatching(query, &result);
        CFRelease(query);
        if (status != errSecSuccess || !result)
            return std::nullopt;
        std::optional<QString> value;
        if (CFGetTypeID(result) == CFDataGetTypeID()) {
            const auto data = static_cast<CFDataRef>(result);
            value = QString::fromUtf8(reinterpret_cast<const char *>(CFDataGetBytePtr(data)),
                                      int(CFDataGetLength(data)));
        }
        CFRelease(result);
        return value;
    }

    bool remove(const QString &name) override
    {
        CFMutableDictionaryRef query = baseQuery(name);
        const OSStatus status = SecItemDelete(query);
        CFRelease(query);
        return status == errSecSuccess;
    }

private:
    static CFMutableDictionaryRef baseQuery(const QString &name)
    {
        CFMutableDictionaryRef q = CFDictionaryCreateMutable(
            nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
        CFDictionarySetValue(q, kSecAttrService, CFSTR("Skyrix Code"));
        CFStringRef account = name.toCFString();
        CFDictionarySetValue(q, kSecAttrAccount, account);
        CFRelease(account);
        return q;
    }
    static QString message(OSStatus status)
    {
        CFStringRef text = SecCopyErrorMessageString(status, nullptr);
        if (!text)
            return QString::number(int(status));
        const QString out = QString::fromCFString(text);
        CFRelease(text);
        return out;
    }
};
} // namespace

std::unique_ptr<ISecretStore> createPlatformSecretStore()
{
    return std::make_unique<MacSecretStore>();
}

#elif defined(Q_OS_LINUX)

namespace {
// The Secret Service (GNOME Keyring, KWallet) through libsecret, loaded at run time so the app
// starts on systems without it; there the store says it is unavailable and saves nothing.
// The structs below mirror libsecret's and GLib's public, stable ABI.
struct GErrorAbi {
    quint32 domain;
    int code;
    char *message;
};
struct SchemaAttributeAbi {
    const char *name;
    int type; // SECRET_SCHEMA_ATTRIBUTE_STRING = 0
};
struct SchemaAbi {
    const char *name;
    int flags; // SECRET_SCHEMA_NONE = 0
    SchemaAttributeAbi attributes[32];
    int reserved;
    void *reserved1, *reserved2, *reserved3, *reserved4, *reserved5, *reserved6, *reserved7;
};

using StoreFn = int (*)(const SchemaAbi *, const char *collection, const char *label,
                        const char *password, void *cancellable, GErrorAbi **error, ...);
using LookupFn = char *(*)(const SchemaAbi *, void *cancellable, GErrorAbi **error, ...);
using ClearFn = int (*)(const SchemaAbi *, void *cancellable, GErrorAbi **error, ...);
using FreeFn = void (*)(char *);
using ErrorFreeFn = void (*)(GErrorAbi *);

class LinuxSecretStore : public ISecretStore {
public:
    LinuxSecretStore()
    {
        m_schema.name = "app.skyrix.code.Secret";
        m_schema.attributes[0] = {"name", 0};
        QLibrary secret(QStringLiteral("secret-1"), 0);
        QLibrary glib(QStringLiteral("glib-2.0"), 0);
        if (!secret.load() || !glib.load())
            return;
        m_store = reinterpret_cast<StoreFn>(secret.resolve("secret_password_store_sync"));
        m_lookup = reinterpret_cast<LookupFn>(secret.resolve("secret_password_lookup_sync"));
        m_clear = reinterpret_cast<ClearFn>(secret.resolve("secret_password_clear_sync"));
        m_free = reinterpret_cast<FreeFn>(secret.resolve("secret_password_free"));
        m_errorFree = reinterpret_cast<ErrorFreeFn>(glib.resolve("g_error_free"));
    }

    bool available() const override
    {
        return m_store && m_lookup && m_clear && m_free && m_errorFree;
    }

    bool write(const QString &name, const QString &secret, QString *error) override
    {
        if (!available()) {
            if (error)
                *error = QStringLiteral(
                    "Secure key storage needs libsecret and a Secret Service (GNOME Keyring or "
                    "KWallet).");
            return false;
        }
        const QByteArray n = name.toUtf8();
        const QByteArray label = (QStringLiteral("Skyrix Code: ") + name).toUtf8();
        QByteArray plain = secret.toUtf8();
        GErrorAbi *err = nullptr;
        const int ok = m_store(&m_schema, "default", label.constData(), plain.constData(), nullptr,
                               &err, "name", n.constData(), static_cast<char *>(nullptr));
        std::memset(plain.data(), 0, size_t(plain.size()));
        if (!ok || err) {
            if (error)
                *error = QStringLiteral("The Secret Service refused the key: %1")
                             .arg(err && err->message ? QString::fromUtf8(err->message)
                                                      : QStringLiteral("unknown error"));
            if (err)
                m_errorFree(err);
            return false;
        }
        return true;
    }

    std::optional<QString> read(const QString &name) const override
    {
        if (!available())
            return std::nullopt;
        const QByteArray n = name.toUtf8();
        GErrorAbi *err = nullptr;
        char *pw =
            m_lookup(&m_schema, nullptr, &err, "name", n.constData(), static_cast<char *>(nullptr));
        if (err)
            m_errorFree(err);
        if (!pw)
            return std::nullopt;
        const QString value = QString::fromUtf8(pw);
        m_free(pw); // libsecret wipes it
        return value;
    }

    bool remove(const QString &name) override
    {
        if (!available())
            return false;
        const QByteArray n = name.toUtf8();
        GErrorAbi *err = nullptr;
        const int ok =
            m_clear(&m_schema, nullptr, &err, "name", n.constData(), static_cast<char *>(nullptr));
        if (err)
            m_errorFree(err);
        return ok;
    }

private:
    SchemaAbi m_schema{};
    StoreFn m_store = nullptr;
    LookupFn m_lookup = nullptr;
    ClearFn m_clear = nullptr;
    FreeFn m_free = nullptr;
    ErrorFreeFn m_errorFree = nullptr;
};
} // namespace

std::unique_ptr<ISecretStore> createPlatformSecretStore()
{
    return std::make_unique<LinuxSecretStore>();
}

#else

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

#endif

} // namespace skyrix
