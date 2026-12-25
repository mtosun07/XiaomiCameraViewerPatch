/* A key that is made for the test and thrown away, and files that are signed with it. */
#ifndef SIGN_H
#define SIGN_H
#include "../src/update_info.h"
#include <windows.h>
#include <bcrypt.h>

class TestKey {
public:
    TestKey()
    {
        ULONG n;
        BCryptOpenAlgorithmProvider(&m_algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0);
        BCryptGenerateKeyPair(m_algorithm, &m_key, 256, 0);
        BCryptFinalizeKeyPair(m_key, 0);
        QByteArray blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64, 0);
        BCryptExportKey(m_key, nullptr, BCRYPT_ECCPUBLIC_BLOB, reinterpret_cast<PUCHAR>(blob.data()), ULONG(blob.size()), &n, 0);
        point = blob.right(64);
    }
    ~TestKey() { BCryptDestroyKey(m_key); BCryptCloseAlgorithmProvider(m_algorithm, 0); }
    TestKey(const TestKey &) = delete;
    TestKey &operator=(const TestKey &) = delete;

    QByteArray sign(const QByteArray &text) const
    {
        QByteArray h = update_sha256(text), s(64, 0);
        ULONG n = 0;
        BCryptSignHash(m_key, nullptr, reinterpret_cast<PUCHAR>(h.data()), 32, reinterpret_cast<PUCHAR>(s.data()), 64, &n, 0);
        return s;
    }
    QByteArray line(const QByteArray &text, int number = 1) const { return "signature ecdsa-p256-sha256 " + QByteArray::number(number) + ' ' + sign(text).toBase64(); }
    QByteArray file(const QByteArray &text, int number = 1) const { return line(text, number) + "\n\n" + text; }
    QByteArray point;

private:
    BCRYPT_ALG_HANDLE m_algorithm = nullptr;
    BCRYPT_KEY_HANDLE m_key = nullptr;
};
#endif
