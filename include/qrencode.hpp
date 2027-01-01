#pragma once
// C++17/C++23 RAII wrapper for libqrencode 4.1.1 (full-size QR Code only).

#include <qrencode.h>

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace qr::shared {
// Without pthreads (MSVC) libqrencode fills its Reed-Solomon tables lazily with no lock (rsecc.c).
// Outside the variant namespaces below, so C++17 and C++23 code in one program share the lock.
// shortcut: serializes encoding on pthread builds too; use a build flag if parallel throughput matters.
inline std::mutex encodeMutex;
} // namespace qr::shared

// C++23: std::expected and std::span. Older: the header-only tl::expected and span-lite (which
// itself uses std::span in C++20), fetched by CMake and installed next to this header.
// Each variant opens its own inline namespace, so a program mixing C++17 and C++23 targets gets
// distinct symbols instead of one inline function name with two different return types.
#if __has_include(<version>)
#include <version>
#endif
#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
#include <expected>
#include <span>
namespace qr { inline namespace cxx23 {
using std::expected;
using std::span;
using std::unexpected;
#else
#include <nonstd/span.hpp>
#include <tl/expected.hpp>
namespace qr { inline namespace cxx17 {
using nonstd::span;
using tl::expected;
using tl::unexpected;
#endif

// Error correction: L ~7%, M ~15%, Q ~25%, H ~30% of the symbol can be damaged.
enum class EcLevel { L = QR_ECLEVEL_L, M = QR_ECLEVEL_M, Q = QR_ECLEVEL_Q, H = QR_ECLEVEL_H };

// Owns one QRcode*; move-only.
class Code {
public:
    // Takes ownership of a non-null code from any QRcode_encode* function.
    explicit Code(QRcode* code) noexcept : code_(code) {}

    int version() const noexcept { return code_->version; }
    int width() const noexcept { return code_->width; }

    bool isDark(int x, int y) const noexcept
    {
        assert(x >= 0 && y >= 0 && x < width() && y < width());
        return code_->data[y * code_->width + x] & 1;
    }

private:
    struct Free {
        void operator()(QRcode* c) const noexcept { QRcode_free(c); }
    };
    std::unique_ptr<QRcode, Free> code_;
};

// code: compare with std::errc. message: the most specific text (libqrencode has none of its own).
struct Error {
    std::error_code code;
    std::string message;
};

template <class T>
using Result = expected<T, Error>;

// The exception API for every function: throws std::system_error(code, message).
template <class T>
T orThrow(Result<T> r)
{
    if (!r) {
        const Error& e = r.error();
        if (e.message == e.code.message())
            throw std::system_error(e.code); // what() would repeat the same text twice
        throw std::system_error(e.code, e.message);
    }
    if constexpr (!std::is_void_v<T>)
        return std::move(*r);
}

namespace detail {
inline unexpected<Error> fail(std::error_code c) { return unexpected<Error>(Error{c, c.message()}); }
inline unexpected<Error> fail(std::errc e) { return fail(std::make_error_code(e)); }

// Call with errno cleared right before the libqrencode call.
inline Result<Code> wrap(QRcode* code)
{
    if (code)
        return Code(code);
    // A few internal-failure paths return NULL without setting errno; never return a "success" error.
    return fail(errno ? std::error_code(errno, std::generic_category())
                      : std::make_error_code(std::errc::state_not_recoverable));
}

// C++ cannot hold an out-of-range QRecLevel without UB, so reject it here with the error C would give.
inline bool valid(EcLevel level) { return level >= EcLevel::L && level <= EcLevel::H; }

// The largest symbol (40-L) holds 7089 digits, and less of anything else. One more is all C needs to
// report "too big"; from about 2^28 bytes its int bit count overflows and it copies the input without end.
inline constexpr std::size_t tooMany = 7090;
} // namespace detail

// Errors (std::generic_category): invalid_argument (bad version/level, embedded NUL,
// empty data), result_out_of_range (data does not fit in version 40), not_enough_memory.
// version is a minimum: 0 = auto, 1..40; the library picks a larger one if the data does not fit.
// Thread-safe.

// Text: digits/uppercase use the compact modes, everything else (e.g. UTF-8) goes in 8-bit mode.
inline Result<Code> encode(std::string_view text, EcLevel level, int version = 0)
{
    if (!detail::valid(level) || text.find('\0') != std::string_view::npos)
        return detail::fail(std::errc::invalid_argument);
    const std::string s(text.substr(0, detail::tooMany)); // QRcode_encodeString needs a NUL-terminated string
    const std::lock_guard lock(shared::encodeMutex);
    errno = 0;
    return detail::wrap(QRcode_encodeString(s.c_str(), version, static_cast<QRecLevel>(level), QR_MODE_8, 1));
}

// Raw bytes (may contain 0), all in 8-bit mode.
inline Result<Code> encode(span<const std::uint8_t> data, EcLevel level, int version = 0)
{
    if (!detail::valid(level))
        return detail::fail(std::errc::invalid_argument);
    const auto size = static_cast<int>(std::min<std::size_t>(data.size(), detail::tooMany));
    const std::lock_guard lock(shared::encodeMutex);
    errno = 0;
    return detail::wrap(QRcode_encodeData(size, data.data(), version, static_cast<QRecLevel>(level)));
}

// Output with the 4-module light margin (quiet zone) that scanners need.
inline constexpr int quietZone = 4;

// SVG, one unit per module: scale it freely, e.g. <img width="200" src="...">. Dark on white.
inline std::string toSvg(const Code& code)
{
    const int size = code.width() + 2 * quietZone;
    const std::string n = std::to_string(size);
    std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + n + ' ' + n +
                      "\" shape-rendering=\"crispEdges\"><rect width=\"" + n + "\" height=\"" + n +
                      "\" fill=\"#fff\"/><path fill=\"#000\" d=\"";
    for (int y = 0; y < code.width(); ++y)
        for (int x = 0; x < code.width();) {
            if (!code.isDark(x, y)) {
                ++x;
                continue;
            }
            int run = 1; // one rectangle per horizontal run of dark modules
            while (x + run < code.width() && code.isDark(x + run, y))
                ++run;
            svg += 'M' + std::to_string(x + quietZone) + ' ' + std::to_string(y + quietZone) + 'h' +
                   std::to_string(run) + "v1h-" + std::to_string(run) + 'z';
            x += run;
        }
    return svg + "\"/></svg>\n";
}

// Plain text for logs and terminals: "##" dark, "  " light, one line per row.
// Scanners read it only on a light background with dark text.
inline std::string toText(const Code& code)
{
    const int size = code.width() + 2 * quietZone;
    std::string text;
    text.reserve(static_cast<std::size_t>(size) * (2 * size + 1));
    for (int y = -quietZone; y < code.width() + quietZone; ++y) {
        for (int x = -quietZone; x < code.width() + quietZone; ++x) {
            const bool dark = x >= 0 && y >= 0 && x < code.width() && y < code.width() && code.isDark(x, y);
            text += dark ? "##" : "  ";
        }
        text += '\n';
    }
    return text;
}

}} // namespace qr::cxx23 or qr::cxx17
