#pragma once

#include "utilxx_base/string_util.h"
#include "utilxx/export.h"

UTILXX_DLL_IFACE_WARN_PUSH

namespace utilxx {

class UTILXX_API HeaderMap {
public:

    using _BaseMap = utilxx_base::IgnoreCaseMap<std::vector<std::string>>;
    _BaseMap data;

    HeaderMap() = default;
    HeaderMap(_BaseMap in_data);

    bool empty() const;

    bool contains(std::string_view name) const noexcept;

    _BaseMap::iterator get(std::string_view name);

    std::string_view getSingle(std::string_view name) const noexcept;

    void set(std::string_view name, const std::vector<std::string>& value);

    void set(std::string_view name, std::string_view value);
};

} // namespace utilxx

UTILXX_DLL_IFACE_WARN_POP