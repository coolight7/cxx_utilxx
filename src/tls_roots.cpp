/// 客户端 TLS 信任来源的实现 (OpenSSL 默认路径 + 平台根证书)
///
/// 历史原因: 平台根证书的加载原先只写在 net_hub_tls.cpp 里, 只有插件网络传了额外 CA
/// 时才会建那个上下文。HttpClient 自己的共享上下文只调 set_default_verify_paths(),
/// 而 Windows 上 OpenSSL 没有默认 CA 目录或 bundle, 信任库是空的, 于是所有 https
/// 请求都报 "certificate verify failed"。现在两个入口共用这里的实现。
#include "tls_roots.h"

#include "utilxx_base/asio_error.h"
#include "utilxx_base/log.h"

#include <openssl/err.h>
#include <openssl/ssl.h>

#if (!XX_IS_WIN_D)
#include <unistd.h>
#endif

#if XX_IS_WIN_D
#include <windows.h>
#include <wincrypt.h>
#endif

namespace utilxx::detail {

namespace {

/// 平台根证书
/// - Windows: 系统 ROOT 证书库 (证书库随系统更新, 不需要随包带 bundle)
/// - 其它平台: 各发行版/系统的常见 bundle 文件与证书目录
///
/// 返回加进信任库的条数, 0 表示一个都没找到 (调用方决定要不要告警)。
#if XX_IS_WIN_D
int loadSystemRoots(X509_STORE* store) {
    if (!store) {
        return 0;
    }
    HCERTSTORE raw = ::CertOpenSystemStoreW(0, L"ROOT");
    if (!raw) {
        XX_LOGW("[utilxx] cannot open the Windows root certificate store (error {})", ::GetLastError());
        return 0;
    }
    int            added   = 0;
    PCCERT_CONTEXT context = nullptr;
    while ((context = ::CertEnumCertificatesInStore(raw, context)) != nullptr) {
        const unsigned char* der = context->pbCertEncoded;
        X509* certificate = ::d2i_X509(nullptr, &der, static_cast<long>(context->cbCertEncoded));
        if (!certificate) {
            continue;
        }
        // 重复添加会返回 0, 属于正常情况 (同一个根证书在库里出现多次)
        if (::X509_STORE_add_cert(store, certificate) == 1) {
            ++added;
        }
        ::X509_free(certificate);
    }
    ::CertCloseStore(raw, 0);
    return added;
}
#else
int loadSystemRoots(X509_STORE* store) {
    if (!store) {
        return 0;
    }
    // 各发行版/系统的根证书位置 (文件与目录两种形式; 找不到就跳过)
    static const char* kBundleFiles[] = {
        "/etc/ssl/cert.pem",
        "/etc/ssl/certs/ca-certificates.crt",
        "/etc/pki/tls/certs/ca-bundle.crt",
        "/etc/ssl/ca-bundle.pem",
    };
    static const char* kBundleDirs[] = {
        "/etc/ssl/certs",
        // Android: 系统根证书目录 (hash 命名的 PEM)
        "/system/etc/security/cacerts",
    };
    int added = 0;
    for (const char* file : kBundleFiles) {
        if (::access(file, R_OK) != 0) {
            continue;
        }
        if (::X509_STORE_load_locations(store, file, nullptr) == 1) {
            ++added;
        }
    }
    for (const char* dir : kBundleDirs) {
        if (::access(dir, R_OK) != 0) {
            continue;
        }
        if (::X509_STORE_load_locations(store, nullptr, dir) == 1) {
            ++added;
        }
    }
    return added;
}
#endif

} // namespace

void loadTrustStore(asio::ssl::context& ctx) {
    // 默认路径 (SSL_CERT_FILE / SSL_CERT_DIR / 编译期 openssldir) 可能一个都没有:
    // 失败不算错, 真正的信任来自下面的平台根证书
    utilxx_base::AsioErrorCode ec;
    ctx.set_default_verify_paths(ec);
    ::ERR_clear_error();
    X509_STORE* store = ::SSL_CTX_get_cert_store(ctx.native_handle());
    if (loadSystemRoots(store) == 0) {
        XX_LOGW("[utilxx] no platform root certificates loaded, https sites will likely fail verification");
    }
}

} // namespace utilxx::detail
