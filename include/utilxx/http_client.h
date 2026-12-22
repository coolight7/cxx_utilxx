#pragma once

#include "asio/awaitable.hpp"
#include "asio/cancel_after.hpp"
#include "asio/ip/tcp.hpp"
#include "asio/redirect_error.hpp"
#include "asio/this_coro.hpp"
#include "asio/use_awaitable.hpp"
#include "utilxx/export.h"
#include "utilxx/http_error.h"
#include "utilxx/http_header.h"
#include "utilxx/cancel.h"
#include "utilxx_base/asio_error.h"
#include "utilxx_base/json.h"
#include "utilxx_base/log.h"
#include "utilxx_base/string_util.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/version.hpp>
#include <cctype>
#include <charconv>
#include <expected>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>

UTILXX_DLL_IFACE_WARN_PUSH

namespace utilxx {

struct UTILXX_API HttpResponse {
    int         status = 0;
    std::string body;
    HeaderMap   headers;
    /// 响应是否允许 keep-alive (HTTP/1.1 默认或显式 Connection: keep-alive)。
    /// - 由 exchange 在解析完整响应后填充 (基于响应版本与 Connection 头)
    /// - 连接池据此决定响应完成后连接是否可归还复用
    bool keepAlive = false;

    /// 正文读到上限就停了（`RequestConfig::truncateToLimit` 为真时才会出现）：
    /// `body` 是已经读到的部分，不是完整响应
    bool truncated = false;

    /// 本次响应之前跟了几次重定向（0 = 没重定向）
    size_t redirects = 0;

    std::string_view findHeader(std::string_view name) const noexcept;

    bool isSuccess() const noexcept;

    std::string contentType() const noexcept;

    static bool isJsonContentType(std::string_view contentType) noexcept;

    static bool isTextContentType(std::string_view contentType) noexcept;

    std::optional<utilxx_base::Json> bodyJson() const;

    std::optional<std::string> bodyText() const;
};

/// 默认最大响应体大小 (10 MB), 防止内存耗尽
inline constexpr uint64_t kDefaultMaxResponseBody = 10 * 1024 * 1024;

/// 一次流式下载 (`HttpClient::downloadAsync`) 的结果
struct UTILXX_API DownloadResult {
    /// HTTP 状态码（只有 2xx 才会成功返回）
    int status = 0;
    /// 实际写入的文件路径（= 调用方传入的路径）
    std::string filePath;
    /// 写入字节数
    uint64_t bytes = 0;
    /// 响应头（`Content-Length` / `Content-Type` 等）
    HeaderMap headers;
};

/// 单次请求配置 (低频定制项)
/// - connectTimeout: DNS 解析 + TCP 连接 + TLS 握手 的总期限。三个阶段共享
///   同一期限, 最坏总耗时恰为 connectTimeout (而不是分段限制的 3 倍)。
///   注意: DNS 解析 (getaddrinfo) 一旦开始无法中断, 因此放到后台协程执行,
///   请求方在此期限到达时放弃等待 (见
///   [http_client.cpp](/agent/lib/src/util/http_client.cpp) startDnsResolve/waitDnsResolve)
/// - sslVerify: 本次请求是否校验 TLS 证书; nullopt 时回退全局默认
///   (见 HttpClient::setSslVerify)
/// - sendTimeout: 写请求体的期限; nullopt 时按请求体大小自动推导
///   (见 HttpClient::calcTimeoutBySize)
/// - readChunkTimeout: 相邻数据块到达间隔的期限; readChunkTimeout 内没有新数据
///   到达视为超时 (每收到新数据计时器重置)。这是"块间"超时, 不是整个响应的
///   总超时 —— 只要数据持续到达, 连接就一直保持
/// - readChunkTimeoutPerRead: 每次读响应体之前取样一次本轮的块间超时; 为空或返回
///   nullopt 时用 readChunkTimeout。用于流中途**收紧**等待上限 (例如上游已给出
///   "生成结束"信号、只差结束标记时, 不必再按完整间隔等)
/// - keepAlive: 启用 HTTP keep-alive + 连接池复用 (见 maxConcurrentConnections)。
///   false (默认) 时请求头带 Connection: close, 每次新建连接、响应后立即关闭。
///   流式 API 等高频长连接端点需显式启用以复用连接池。
/// - maxConcurrentConnections: keepAlive=true 时生效, 每个端点
///   (scheme://host:port + sslVerify) 的最大并发连接数; 默认 5, 0 = 不限制
///   (仍复用空闲连接)。超过上限的并发请求排队等待空闲连接。
struct RequestConfig {
    std::chrono::milliseconds                connectTimeout           = std::chrono::seconds{30};
    std::optional<std::chrono::milliseconds> sendTimeout              = std::nullopt;
    std::chrono::milliseconds                readChunkTimeout         = std::chrono::seconds{30};
    std::optional<bool>                      sslVerify                = std::nullopt;
    size_t                                   followRedirect           = 3;
    bool                                     keepAlive                = false;
    size_t                                   maxConcurrentConnections = 5;
    uint64_t                                 maxResponseBody          = kDefaultMaxResponseBody;

    /// 每次读响应体时取样的块间超时 (见结构体注释); 为空表示始终用 readChunkTimeout
    std::function<std::optional<std::chrono::milliseconds>()> readChunkTimeoutPerRead;

    /// 正文读满 `maxResponseBody` 就停下（默认 false = 超限按失败处理）
    ///
    /// 为真时响应里的 `truncated` 为 true，`body` 是已读到的前面一段。
    bool truncateToLimit = false;

    /// 本次请求专用的 TLS 上下文（为空 = 用进程共享的那两个）
    ///
    /// 用处：插件网络要把“额外信任的 CA”传进来，而共享上下文不能按请求改。
    std::shared_ptr<asio::ssl::context> sslContext;

    /// 是否校验主机名（证书里的 DNS 名 / IP SAN）；默认关闭（沿用库以前的只校链行为）
    bool sslVerifyHost = false;

    /// 覆盖 SNI 与主机名校验用的名字（为空 = 用 URL 里的主机名）
    std::string sslServerName;

    /// 建连（TCP / TLS）失败时是否输出告警日志（默认 true）
    ///
    /// 后台存活探测这类调用把"连不上"当正常结果，设 false 可以只留一条调试日志，
    /// 以免对端退出后每次探测都刷一条 WARN；错误本身仍由返回值交给调用方处理。
    bool logConnectFailure = true;

    /// 流式请求（SSE）的收尾宽限: 应用层在回调里返回 true 表示“流已结束”之后,
    /// HTTP 层继续读到响应正文的结束标记（chunked 的 0 长度块）的最长时间, 读完
    /// 才能把连接还回连接池复用; 读不到就关连接。
    ///
    /// - 这段时间在**后台**进行, 请求本身立即返回, 不影响调用方;
    /// - 0 表示不等（旧行为, 连接直接关掉）;
    /// - 仅对 `keepAlive = true` 的请求生效。
    std::chrono::milliseconds sseFinishGrace = std::chrono::seconds{1};

    /// 外部取消令牌 (为空 = 不响应外部取消)
    ///
    /// 取消后本次请求进行中的建连 / 发送 / 读取立即结束, 抛出
    /// [utilxx::CanceledException] (控制流异常, 由上层按取消处理, 不算请求失败)。
    /// 库内部为每次请求 fork 子令牌并绑定本次请求的执行器, 不会占用或改写调用方
    /// 令牌自己的取消槽, 同一令牌可同时用于多个请求。
    utilxx::CancelTokenPtr cancelToken;
};

class UTILXX_API HttpClient {
public:

    using RequestConfig = utilxx::RequestConfig;

    static std::pair<std::string, std::string> splitUrl(std::string_view url);

    static std::string urlEncode(std::string_view s);

    static std::string urlDecode(std::string_view s);

    static bool respIsSucc(const HttpResponse& resp);

    static bool isValidUrl(std::string_view url) noexcept;

public:

    static bool isRedirectStatus(int status) noexcept;

    static bool redirectChangesToGet(int status) noexcept;

    static std::string
        resolveRedirectUrl(std::string_view originalUrl, std::string_view location) noexcept;

    /// 默认请求头 (User-Agent / Accept / Accept-Language)
    /// - User-Agent 取当前产品标识 (编译期常量, 见 utilxx_base/version.h 与 productToken)
    /// - 返回的引用在进程内稳定 (产品名不再可改, 默认头只构造一次)
    [[nodiscard]] static const HeaderMap& defaultHeaders();

    // -----------------------------------------------------------------------
    // 共享 SSL context 池 —— 避免每个请求都创建 OpenSSL context
    // (SSL_CTX_new 开销大)。两个惰性初始化的 context: 一个开启证书校验
    // (生产默认), 一个关闭。
    // -----------------------------------------------------------------------
    static asio::ssl::context& sharedSslCtx(bool verify);

    /// TLS 全版本自动协商: 把传入上下文的协议版本范围放宽为
    /// [TLS 1.0, 编译期支持的最高版本] (当前最高 1.3), 握手时由 OpenSSL
    /// 自动选取双方共有的最高版本。
    /// - SSLv2/SSLv3 不在放宽范围 (早已废弃/不安全, 且现代 OpenSSL 构建通常
    ///   已在编译期移除), 需配合 set_options(no_sslv2 | no_sslv3) 使用
    /// - 显式将安全等级设为 level 1: 部分 OpenSSL 构建/发行版默认等级更高,
    ///   其版本回调会直接禁用 < TLS 1.2 的版本, 导致 min_proto_version 放宽
    ///   无效; level 1 仅禁 SSLv3 及以下与低强度套件 (RSA<1024 等)
    /// - 必须在 set_options 之后调用 (set_options 内部经 native_handle 写
    ///   SSL_OP_* 标志, 与本函数的 min/max 版本设置互不覆盖, 但顺序统一
    ///   更易排查)
    static void enableTlsAutoNegotiate(asio::ssl::context& ctx);

private:

    struct ParsedUrl {
        std::string scheme;
        std::string host; // IPv6 字面量不含方括号 (如 "::1"), 便于直接用于 DNS 解析
        uint16_t    port;
        std::string path;
    };

    /// 按 HTTP 规范构造 Host 头: IPv6 字面量需重新加上方括号, 非默认端口附加 ":port"
    static std::string buildHostHeader(const ParsedUrl& parsed);

    static inline std::atomic<bool> sslVerifyEnabled_{false};

    /// 执行一次请求 (重定向循环 + 连接池); 取消令牌的子令牌与协程绑定在
    /// [requestAsync] 里完成, 这里只按传入的配置执行
    static asio::awaitable<std::expected<HttpResponse, std::string>> requestAsyncImpl(
        std::string_view     method,
        std::string_view     url,
        std::string_view     body,
        std::string_view     contentType,
        const HeaderMap&     extraHeaders,
        const RequestConfig& config
    );

public:

    static std::optional<ParsedUrl> parseUrl(std::string_view url);

    static std::chrono::seconds calcTimeoutBySize(size_t bodyBytes);

    template<typename Stream>
    static asio::awaitable<std::expected<HttpResponse, std::string>> exchange(
        Stream&                                                       stream,
        boost::beast::http::request<boost::beast::http::string_body>& req,
        const RequestConfig&                                          config
    ) {
        namespace http = boost::beast::http;

        auto sendTimeout = config.sendTimeout.value_or(calcTimeoutBySize(req.body().size()));
        co_await http::async_write(
            stream,
            req,
            asio::cancel_after(sendTimeout, asio::use_awaitable)
        );

        boost::beast::flat_buffer                buffer;
        http::response_parser<http::string_body> parser;
        if (config.maxResponseBody > 0) {
            parser.body_limit(config.maxResponseBody);
        }
        // HEAD 响应按 RFC 7231 §4.3.2 只返回头部、不携带 body (但 Content-Length 保留),
        // 解析器不知道请求方法, 必须显式 skip, 否则会一直等待永远不会到达的 body 直到超时
        if (req.method() == http::verb::head) {
            parser.skip(true);
        }
        bool truncated = false;
        // 连接关闭但响应未解析完整时, async_read_some 会抛出 eof 错误 (由调用方捕获),
        // 不会返回截断的 body
        while (!parser.is_done()) {
            try {
                co_await http::async_read_some(
                    stream,
                    buffer,
                    parser,
                    asio::cancel_after(config.readChunkTimeout, asio::use_awaitable)
                );
            } catch (const utilxx_base::AsioSystemError& e) {
                // 调用方给了正文上限并且允许截断: 读满就停, 已读到的部分就是结果
                if (config.truncateToLimit && e.code() == http::error::body_limit) {
                    truncated = true;
                    break;
                }
                // 服务器在响应完整发送前关闭了连接 (Content-Length 偏大 / chunked
                // 编码不完整 / 网关超时掐断), beast 报 partial_message。原始错误信息
                // 只含 "partial message [beast.http:2 ...]" 无任何请求上下文, 甚至
                // 无法区分是响应头还是 body 阶段失败, 这里转换为带状态与已收字节数
                // 的友好提示, 便于上层 (业务/协议层) 诊断与识别瞬时错误。
                // 注意: 该错误是"响应被截断", 不代表请求失败, 服务器可能已处理完
                // 请求, 仅响应在传输中丢失; 幂等/可容忍重复执行的请求可安全重试。
                if (e.code() == http::error::partial_message) {
                    // body().size() = 已接收字节数; Content-Length 头声明值用于
                    // 区分"服务器 Content-Length 写错"与"连接提前断开"
                    auto cl = parser.get()[http::field::content_length];
                    throw std::runtime_error(fmt::format(
                        "HTTP response truncated: server closed connection before sending "
                        "complete response (status {}, {} of {} bytes received)",
                        parser.get().result_int(),
                        parser.get().body().size(),
                        cl.empty() ? std::string{"?"} : std::string{cl}
                    ));
                }
                throw;
            }
        }

        auto         res = parser.release();
        HttpResponse resp;
        resp.status = res.result_int();
        // 服务端是否允许 keep-alive: 连接池据此决定响应完成后连接可否复用
        resp.keepAlive = res.keep_alive();
        for (auto const& field : res) {
            resp.headers.set(field.name_string(), field.value());
        }
        resp.body      = std::move(res.body());
        resp.truncated = truncated;
        co_return std::expected<HttpResponse, std::string>{std::move(resp)};
    }

    /// 判断错误消息是否属于"瞬时传输错误" (响应被截断 / 连接重置 / 对端关闭 /
    /// 超时等)。这类错误通常是网络抖动或服务器/网关行为导致, 重试一次通常
    /// 成功; 但重试可能造成请求重复执行 (如 POST), 是否重试由调用方根据
    /// 幂等性决定, 本函数只负责分类, 不负责重试。
    /// - 匹配的字符串来自本模块 exchange 转换后的错误 ("truncated") 以及
    ///   asio/beast/OpenSSL 稳定的错误消息 (connection reset / end of file /
    ///   stream truncated / timeout 等)
    static bool isTransientError(std::string_view errmsg) noexcept;

    static asio::awaitable<std::expected<HttpResponse, std::string>> requestAsync(
        std::string_view     method,
        std::string_view     url,
        std::string_view     body,
        std::string_view     contentType,
        const HeaderMap&     extraHeaders,
        const RequestConfig& config = {}
    );

    /// SSE 流式请求: 连接、发送、读取响应头后逐块回调 body 数据。
    /// - 每次收到新数据块时调用 onChunk (分块间隔受 readChunkTimeout 约束)
    /// - onChunk 返回 true 表示流已结束 (如收到 [DONE]/response.completed/message_stop),
    ///   此时立即断开连接并停止读取, 避免对端 keep-alive 不关闭时白等 readChunkTimeout
    /// - HTTP 429 时抛出 utilxx::RateLimitError (解析 retry-after)
    /// - 其他非 2xx 时抛出 std::runtime_error
    /// - 网络/超时错误抛出 utilxx_base::AsioSystemError
    ///
    /// 请求体按值接收 (接住后移动进请求体): 传右值 (如 `std::move(bodyStr)`) 时
    /// 不产生额外拷贝, 传左值时拷贝一份 (与旧签名一致); 请求对象在本次调用内
    /// 构建并持有请求体 (含复用失效连接的内部重试), 调用方无需关心其生命周期
    static asio::awaitable<void> requestSseAsync(
        std::string_view                      method,
        std::string_view                      url,
        std::string                           body,
        std::string_view                      contentType,
        const HeaderMap&                      extraHeaders,
        const RequestConfig&                  config,
        std::function<bool(std::string_view)> onChunk
    );

    /// DNS 解析 (支持超时/取消)。
    /// getaddrinfo 阻塞调用无法被中断 (cancel_after / cancellation_signal 都只能
    /// 标记取消, 真正返回要等系统 DNS 超时), 因此解析放到后台协程执行, 本协程
    /// 在 connectDeadline 前轮询结果:
    /// - 超过 connectDeadline 抛 std::runtime_error (立即返回, 后台解析自行收尾)
    /// - 外部取消经 co_await 传播, 立即中止
    /// http / websocket 客户端统一使用, 避免黑洞 DNS 时请求/连接无限挂起。
    static asio::awaitable<asio::ip::tcp::resolver::results_type> asyncResolveWithDeadline(
        std::string_view                      host,
        std::string_view                      port,
        std::chrono::steady_clock::time_point connectDeadline,
        std::chrono::milliseconds             connectTimeout
    );

    /// 阻塞式下载：把响应体**边读边写**到 `filePath`（不占内存），逐块回调进度
    ///
    /// - 只发 GET；`extraHeaders` 可用来带 `Range` / 鉴权头；重定向跟 `config.followRedirect`
    /// - 正文大小受 `config.maxResponseBody` 限制（超出按失败处理并删除半成品文件）
    /// - 非 2xx / 网络错误 / 取消都返回错误串，且**删除**已写入的部分文件
    /// - 取消：外部用 `asio::co_spawn` 的 cancellation 传播进来即可（与其它 awaitable 一致）
    /// - `onProgress(received, total)`：`total` 为 `Content-Length`（分块传输 / 无该头时为空）
    static asio::awaitable<std::expected<DownloadResult, std::string>> downloadAsync(
        std::string_view                                       url,
        std::string_view                                       filePath,
        const HeaderMap&                                       extraHeaders,
        const RequestConfig&                                   config,
        std::function<void(uint64_t, std::optional<uint64_t>)> onProgress = {}
    );

    /// 启用/禁用 SSL 证书校验 (默认启用)
    /// - 仅建议在自签名证书的测试场景中关闭
    static void setSslVerify(bool enable) noexcept;

    static bool getSslVerify() noexcept;

    // -----------------------------------------------------------------------
    // 连接池 (HTTP keep-alive 复用)
    // - 仅 RequestConfig.keepAlive=true 时启用; 池键 = scheme://host:port + sslVerify
    // - 空闲连接可跨请求复用 (跳过 DNS/TCP/TLS 建连), 复用失效连接时自动重试一次
    // - 同一端点的并发连接数受 RequestConfig.maxConcurrentConnections 限制 (默认 5)
    // - 池为进程级单例, 供测试/调试查询; 空闲连接绑定创建它的 io_context,
    //   该 io_context 存活期间可安全复用
    // -----------------------------------------------------------------------

    struct PoolStats {
        size_t active      = 0; ///< 当前借出的连接数
        size_t idle        = 0; ///< 当前空闲可复用的连接数
        size_t created     = 0; ///< 累计新建连接数
        size_t reused      = 0; ///< 累计复用连接数
        size_t peakActive  = 0; ///< 历史并发峰值 (验证并发上限用)
        size_t queuedWaits = 0; ///< 累计因并发上限排队等待的次数
    };

    /// 查询指定 URL 对应端点的连接池统计 (未使用过连接池时返回全 0)
    static PoolStats poolStats(std::string_view url);

    /// 关闭并清空所有空闲连接 (测试收尾/io_context 销毁前使用; 不影响借出的连接)
    static void clearConnectionPool();

    /// DNS 缓存统计（进程级）
    struct DnsCacheStats {
        size_t hit   = 0; ///< 命中且未过期
        size_t miss  = 0; ///< 未命中（含已关闭缓存）
        size_t stale = 0; ///< 解析失败/超时后回退到过期结果
    };

    /// 查询 DNS 缓存统计（测试与诊断用）
    static DnsCacheStats dnsCacheStats();

    /// 清空 DNS 缓存（测试用; 统计计数同时归零）
    static void clearDnsCache();

    /// 设置 DNS 缓存有效期（默认 60 秒; 0 = 不缓存, 测试用）
    static void setDnsCacheTtl(std::chrono::milliseconds ttl) noexcept;

    static asio::awaitable<std::expected<HttpResponse, std::string>> getAsync(
        std::string_view     url,
        const HeaderMap&     extraHeaders = {},
        const RequestConfig& config       = {}
    );

    static asio::awaitable<std::expected<HttpResponse, std::string>> headAsync(
        std::string_view     url,
        const HeaderMap&     extraHeaders = {},
        const RequestConfig& config       = {}
    );

    static asio::awaitable<std::expected<HttpResponse, std::string>> postAsync(
        std::string_view         url,
        const utilxx_base::Json& body,
        const HeaderMap&         extraHeaders = {},
        const RequestConfig&     config       = {}
    );

    static asio::awaitable<std::expected<HttpResponse, std::string>> postAsync(
        std::string_view     url,
        std::string_view     body,
        std::string_view     contentType  = "text/plain",
        const HeaderMap&     extraHeaders = {},
        const RequestConfig& config       = {}
    );

    static asio::awaitable<std::expected<HttpResponse, std::string>> putAsync(
        std::string_view     url,
        std::string_view     body,
        std::string_view     contentType  = "text/plain",
        const HeaderMap&     extraHeaders = {},
        const RequestConfig& config       = {}
    );

    static asio::awaitable<std::expected<HttpResponse, std::string>> patchAsync(
        std::string_view     url,
        std::string_view     body,
        std::string_view     contentType  = "text/plain",
        const HeaderMap&     extraHeaders = {},
        const RequestConfig& config       = {}
    );

    static asio::awaitable<std::expected<HttpResponse, std::string>> deleteAsync(
        std::string_view     url,
        const HeaderMap&     extraHeaders = {},
        const RequestConfig& config       = {}
    );

    static asio::awaitable<std::expected<HttpResponse, std::string>> optionsAsync(
        std::string_view     url,
        const HeaderMap&     extraHeaders = {},
        const RequestConfig& config       = {}
    );

    static asio::awaitable<std::expected<std::string, std::string>> fetchMarkdown(
        std::string_view     url,
        const RequestConfig& config = RequestConfig{
            .connectTimeout = std::chrono::seconds{15},
            .readChunkTimeout = std::chrono::seconds{15},
        }
    );

    /// 带自定义请求头的 fetchMarkdown (如 web_fetch_url_markdown / web_search tool 的 header 参数)
    static asio::awaitable<std::expected<std::string, std::string>> fetchMarkdown(
        std::string_view     url,
        const HeaderMap&     extraHeaders,
        const RequestConfig& config = RequestConfig{
            .connectTimeout = std::chrono::seconds{15},
            .readChunkTimeout = std::chrono::seconds{15},
        }
    );
};
} // namespace utilxx

UTILXX_DLL_IFACE_WARN_POP