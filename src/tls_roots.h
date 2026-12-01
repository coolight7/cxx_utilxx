/// 客户端 TLS 信任来源的加载 (本库内部头文件, 不对外安装)
///
/// 为什么单独放一处: HttpClient 的共享上下文与 net_hub 的 TLS 上下文必须用同一套规则,
/// 否则会出现"插件网络能连、库里其它 https 请求全报证书无效"这种不一致。
#pragma once

// 必须先包含它: 它提供全局别名 `namespace asio = ::boost::asio`
// (以及下面的 asio/... 头需要的 boost.system 定义)
#include "utilxx_base/asio_error.h"

#include <asio/ssl/context.hpp>

namespace utilxx::detail {

/// 给 [ctx] 补齐信任来源, 只在验证打开 (verify_peer) 时调用
///
/// - 先按 OpenSSL 的默认路径加载 (`SSL_CERT_FILE` / `SSL_CERT_DIR` / 编译期 openssldir);
/// - 再补上平台的根证书: Windows 是系统 ROOT 证书库, 其它平台是常见的 bundle 文件与目录。
///
/// Windows 上默认路径通常一个证书都没有 (没有 openssldir 下的 cacert.pem),
/// 只靠默认路径会让所有 https 站点都校验失败, 所以平台证书库是必需的。
void loadTrustStore(asio::ssl::context& ctx);

} // namespace utilxx::detail
