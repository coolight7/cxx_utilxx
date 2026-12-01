# ===== cxx_utilxx: 重依赖工具库 (HTTP/WS/散列/路由) =====
#
# 定位: 基于 cxx_utilxx_base, 提供网络与散列工具; 依赖 OpenSSL / Boost
# (beast) / fmt / html2md;
# `utilxx/net_hub.h` 是通用网络服务 (按属主 id 划分资源), 不依赖任何框架头文件
# 注: 不需要重依赖库的算法与文本工具 (utilxx/regex.h、utilxx/aho_corasick.h、
# utilxx/diff_util.h) 已移到 cxx_utilxx_base; 数据库 (SQLite) 封装、版本管理与
# 工作树 (git worktree) 一类与具体主程序业务绑定的工具由主程序自行实现, 本库不提供
# 文件异步 I/O 的 io_uring 依赖在 cxx_utilxx_base (见该库 CMakeLists)
# 产物 (命名规则: Release 无后缀, Debug 文件名追加 d):
#   Release: libcxx_utilxx.so        libcxx_utilxx_static.a
#   Debug:   libcxx_utilxxd.so       libcxx_utilxx_staticd.a
#
# 使用 (处理方; 顺序: 先查找条件依赖, 再 find_package 本库):
#   if (XX_LINUX_IO_URING_SUPPORTED)    # cxx_utilxx_base 声明该依赖
#     find_package(PkgConfig REQUIRED)
#     pkg_check_modules(uring REQUIRED IMPORTED_TARGET liburing)
#   endif ()
#   if (CXX_UTILXX_BASE_ENABLE_HYPERSCAN)  # cxx_utilxx_base 声明该依赖
#     pkg_check_modules(hyperscan REQUIRED IMPORTED_TARGET libhs)
#   endif ()
#   find_package(cxx_utilxx REQUIRED)
#   target_link_libraries(<your_target> PRIVATE cxx_utilxx_static)   # 或 _shared
# 理由: 导出接口以目标名 (PkgConfig::hyperscan + 裸库名 hs_runtime / PkgConfig::uring)
# 声明条件依赖, 目标须在 find_package 之前就绪 (见 cmake/cxx_utilxxConfig.cmake.in)

cmake_minimum_required(VERSION 3.10)
cmake_policy(SET CMP0074 NEW)
cmake_policy(SET CMP0091 NEW)
cmake_policy(SET CMP0144 NEW)
cmake_policy(SET CMP0167 OLD)

set(UTILXX_VERSION "0.1.0")
project(cxx_utilxx VERSION ${UTILXX_VERSION} LANGUAGES C CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED OFF)

if (XX_IS_MSVC_D)
  list(PREPEND CMAKE_FIND_LIBRARY_SUFFIXES .lib .a)
else ()
  list(PREPEND CMAKE_FIND_LIBRARY_SUFFIXES .a)
endif ()

# ===== 平台/编译器/架构宏 (XX_*_D): 只有一份, 在 cxx_utilxx_base 里 =====
# 本库不再自留推导脚本, 按顺序找那一份:
#   1. 调用方传入的 CXX_UTILXX_BASE_PLATFORM_MACROS (或 find_package 给的同名变量);
#   2. 同仓并列的源码目录 (本 superbuild 与"几个仓库并列 clone"的布局都命中)。
# 两者都没有时报错并提示传参 —— 不退回本地复制, 否则判定又会散成多份。
if (NOT DEFINED CXX_UTILXX_BASE_PLATFORM_MACROS
    AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../cxx_utilxx_base/cmake/xx_platform_macros.cmake")
  set(CXX_UTILXX_BASE_PLATFORM_MACROS
      "${CMAKE_CURRENT_SOURCE_DIR}/../cxx_utilxx_base/cmake/xx_platform_macros.cmake")
endif ()
if (NOT CXX_UTILXX_BASE_PLATFORM_MACROS OR NOT EXISTS "${CXX_UTILXX_BASE_PLATFORM_MACROS}")
  message(FATAL_ERROR
    "[cxx_utilxx] 找不到平台/编译器宏脚本: 传 "
    "-DCXX_UTILXX_BASE_PLATFORM_MACROS=<cxx_utilxx_base>/cmake/xx_platform_macros.cmake")
endif ()
include("${CXX_UTILXX_BASE_PLATFORM_MACROS}")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/xx_rpath.cmake")

option(CXX_UTILXX_ENABLE_HYPERSCAN "Use HyperScan for regex (std::regex if off)." OFF)
# 注: Linux io_uring 依赖 (asio 文件异步 I/O) 与 HyperScan (正则) 都已随实现
# 移到 cxx_utilxx_base, 由该库的 CXX_UTILXX_BASE_LINUX_IO_URING_SUPPORTED /
# CXX_UTILXX_BASE_ENABLE_HYPERSCAN 开关处理

if (NOT DEFINED XX_EXEC_INSTALL_PREFIX)
  set(XX_EXEC_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}")
endif ()

find_package(PkgConfig REQUIRED)
# 依赖库的依赖先于依赖库自身查找: cxx_utilxx_base 的导出接口以目标名
# PkgConfig::uring 声明 io_uring (其构建开关 CXX_UTILXX_BASE_LINUX_IO_URING_SUPPORTED
# 与顶层 XX_LINUX_IO_URING_SUPPORTED 同源, superbuild 同时下发给两者)
if (XX_LINUX_IO_URING_SUPPORTED)
  pkg_check_modules(uring REQUIRED IMPORTED_TARGET liburing)
endif ()
find_package(Boost CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(fmt REQUIRED)
find_package(html2md REQUIRED)
# 依赖库本体 (config 内含 find_dependency 链, 但条件依赖目标须已由上方查找就绪)
find_package(cxx_utilxx_base REQUIRED)

# ===== 对外标识 (编译期常量): 与 cxx_utilxx_base 同一套值 =====
# 本库也直接用到产品标识 (HTTP 服务端 Server 头 / HTTP·WS 客户端 User-Agent):
# 名字与版本号由 cxx_utilxx_base 在构建时声明, 并经它的导出目标 (PUBLIC 编译定义)
# 传进来。这里把同样两个变量声明为必需项并与它核对 —— 同一进程里的标识必须一致。
set(XX_PRODUCT_NAME "" CACHE STRING "对外标识的产品名; 必须与 cxx_utilxx_base 一致")
set(XX_VERSION_STRING "" CACHE STRING "发布版本号; 必须与 cxx_utilxx_base 一致")
if (XX_PRODUCT_NAME STREQUAL "" OR XX_VERSION_STRING STREQUAL "")
  message(FATAL_ERROR
    "[cxx_utilxx] 必须声明对外标识: -DXX_PRODUCT_NAME=<名字> -DXX_VERSION_STRING=<版本号>\n"
    "  两者与 cxx_utilxx_base 构建时的取值必须完全一致 (同一进程只应有一份标识)")
endif ()
if (DEFINED cxx_utilxx_base_PRODUCT_NAME
    AND NOT "${XX_PRODUCT_NAME}" STREQUAL "${cxx_utilxx_base_PRODUCT_NAME}")
  message(FATAL_ERROR
    "[cxx_utilxx] XX_PRODUCT_NAME='${XX_PRODUCT_NAME}' 与 cxx_utilxx_base 的 "
    "'${cxx_utilxx_base_PRODUCT_NAME}' 不一致: 两者必须相同")
endif ()
if (DEFINED cxx_utilxx_base_VERSION_STRING
    AND NOT "${XX_VERSION_STRING}" STREQUAL "${cxx_utilxx_base_VERSION_STRING}")
  message(FATAL_ERROR
    "[cxx_utilxx] XX_VERSION_STRING='${XX_VERSION_STRING}' 与 cxx_utilxx_base 的 "
    "'${cxx_utilxx_base_VERSION_STRING}' 不一致: 两者必须相同")
endif ()

set(_CXX_UTILXX_SOURCES
  src/crypto.cpp
  src/http_client.cpp
  src/http_header.cpp
  src/http_server.cpp
  src/net_hub.cpp
  src/net_hub_tls.cpp
  src/tcp.cpp
  src/tls_roots.cpp
  src/udp.cpp
  src/ws_client.cpp
)

# HyperScan (正则加速) 与 io_uring (文件异步 I/O) 都随实现搬到了 cxx_utilxx_base:
# 本库的导出接口只需要 find_dependency(cxx_utilxx_base) 间接带上它们。
set(_CXX_UTILXX_EXTRA_LIBS "")
set(_CXX_UTILXX_EXTRA_DEFS "")
set(_CXX_UTILXX_EXTRA_INCLUDES "")

# ===== 目标: 静态 + 动态同时产出 =====
if (XX_IS_MSVC_D)
  add_library(cxx_utilxx_shared SHARED ${_CXX_UTILXX_SOURCES})
  add_library(cxx_utilxx_static STATIC ${_CXX_UTILXX_SOURCES})
  set(_CXX_UTILXX_TARGETS cxx_utilxx_shared cxx_utilxx_static)
else ()
  add_library(cxx_utilxx_obj OBJECT ${_CXX_UTILXX_SOURCES})
  set_target_properties(cxx_utilxx_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
  add_library(cxx_utilxx_shared SHARED $<TARGET_OBJECTS:cxx_utilxx_obj>)
  add_library(cxx_utilxx_static STATIC $<TARGET_OBJECTS:cxx_utilxx_obj>)
  set(_CXX_UTILXX_TARGETS cxx_utilxx_obj cxx_utilxx_shared cxx_utilxx_static)
endif ()

if (XX_IS_DEBUG_D)
  set_target_properties(cxx_utilxx_shared PROPERTIES OUTPUT_NAME "cxx_utilxxd")
  set_target_properties(cxx_utilxx_static PROPERTIES OUTPUT_NAME "cxx_utilxx_staticd")
else ()
  set_target_properties(cxx_utilxx_shared PROPERTIES OUTPUT_NAME "cxx_utilxx")
  set_target_properties(cxx_utilxx_static PROPERTIES OUTPUT_NAME "cxx_utilxx_static")
endif ()

set_target_properties(${_CXX_UTILXX_TARGETS} PROPERTIES
  PREFIX "lib"
  POSITION_INDEPENDENT_CODE ON
  CXX_STANDARD 26
  CXX_STANDARD_REQUIRED OFF
  LINK_LIBRARIES_STRATEGY "REORDER_MINIMALLY"
)

if (NOT XX_IS_MSVC_D)
  # GCC/Clang: 默认隐藏全部符号, 仅导出头文件中标注 UTILXX_API 的公开 API
  # (该宏在 GCC/Clang 下展开为 visibility("default"))。与本项目其它模块一致
  # (主程序库/插件均用 hidden + 白名单), 让链接器可安全裁剪内部符号
  # (含静态链入的第三方符号与 std 模板实例)。
  set_target_properties(${_CXX_UTILXX_TARGETS} PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
  )
endif ()

if (XX_IS_MSVC_D)
  # 导出面控制 (MSVC): 动态库默认不导出任何符号, 仅导出标注 UTILXX_API 的公开 API。
  # 不能使用 WINDOWS_EXPORT_ALL_SYMBOLS (CMake 自动导出): 该机制要解析每个 .obj 的
  # 符号表生成 .def, 而 /GL (LTO) 产物不含符号表 (dumpbin: "ANONYMOUS OBJECT"),
  # 解析必失败 ("unrecognized file format in 'xxx.obj, 0'"), 即自动导出与 LTO 互斥。
  target_compile_definitions(cxx_utilxx_shared PRIVATE CXX_UTILXX_EXPORTS)
endif ()

# 静态链接本库的使用方走此定义: 头文件中的 UTILXX_API 展开为空 (避免 dllimport)
target_compile_definitions(cxx_utilxx_static PUBLIC CXX_UTILXX_STATIC=1)

set(_CXX_UTILXX_LINK_LIBS
  cxx_utilxx_base_static
  fmt::fmt
  OpenSSL::SSL
  OpenSSL::Crypto
  html2md
)
list(APPEND _CXX_UTILXX_LINK_LIBS ${_CXX_UTILXX_EXTRA_LIBS})

foreach (_t ${_CXX_UTILXX_TARGETS})
  target_compile_definitions(${_t} PUBLIC
    ${XX_PLATFORM_COMPILE_DEFINITIONS}
    BOOST_ASIO_STANDALONE=1
    ASIO_STANDALONE=1
    BOOST_ASIO_NO_DEPRECATED=1
    ASIO_NO_DEPRECATED=1
    BOOST_ASIO_HAS_STD_INVOKE_RESULT=1
    ASIO_HAS_STD_INVOKE_RESULT=1
    BOOST_EXCEPTION_MINI_BOOST=1
    UTILXX_USE_BOOST_ASIO=1
  )
  if (XX_IS_WIN_D)
    target_compile_definitions(${_t} PUBLIC _WIN32_WINNT=0x0A00)
  endif ()
  target_compile_definitions(${_t} PUBLIC ${_CXX_UTILXX_EXTRA_DEFS})
  target_include_directories(${_t} PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
  )
  target_include_directories(${_t} SYSTEM PUBLIC
    "${Boost_INCLUDE_DIRS}"
    "${Boost_INCLUDE_DIRS}/boost/"
  )
  target_include_directories(${_t} SYSTEM PRIVATE
    "${XX_INSTALL_DIR}/include"
    ${_CXX_UTILXX_EXTRA_INCLUDES}
  )
  target_link_directories(${_t} PUBLIC "${XX_INSTALL_DIR}/lib/")
  target_link_libraries(${_t} PUBLIC ${_CXX_UTILXX_LINK_LIBS})
endforeach ()
unset(_t)

cxx_lib_set_own_dir_rpath(cxx_utilxx_shared)

# 只在自己是顶层工程时安装/导出: 被主工程 add_subdirectory 引入时,
# 依赖目标 (fmt / simdjson / uchardet / iconv / html2md) 不在同一个导出集里,
# install(EXPORT) 会报 "requires target ... not in any export set"; 那种用法也不需要安装。
if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  # ===== 安装与导出 =====
  install(TARGETS cxx_utilxx_shared cxx_utilxx_static
    EXPORT cxx_utilxxTargets
    LIBRARY DESTINATION "${XX_EXEC_INSTALL_PREFIX}"
    RUNTIME DESTINATION "${XX_EXEC_INSTALL_PREFIX}"
    ARCHIVE DESTINATION "${XX_EXEC_INSTALL_PREFIX}"
  )
  install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
  install(EXPORT cxx_utilxxTargets
    NAMESPACE ""
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/cxx_utilxx"
  )

  configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cxx_utilxxConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/cxx_utilxxConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/cxx_utilxx"
  )
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/cxx_utilxxConfig.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/cxx_utilxx"
  )
else ()
  message(STATUS "[cxx_utilxx] add_subdirectory 引入: 跳过 install/export")
endif ()
