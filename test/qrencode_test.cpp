#undef NDEBUG // keep asserts in Release builds
#include <qrencode.hpp>

#include <cassert>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// The wrapper must behave exactly like the C API, above all on bad input. Deliberate differences (fixes):
//  1. Text with an embedded NUL: C silently encodes only the part before it; we return invalid_argument.
//  2. NULL without errno set (internal failure): C leaves errno stale or 0; we return state_not_recoverable.
//     Not reachable from a test.
//  3. From about 2^28 bytes C's int bit count overflows and it copies the input until memory runs out;
//     we return the error C gives for smaller input that is too big. The test never makes that C call.
//  4. Out-of-range EcLevel: rejected before the C call (C++ cannot hold such a QRecLevel without UB),
//     with the same invalid_argument C gives. Compared below.
//  5. encode() is thread-safe; the C encoders are not when built without pthreads (MSVC).

namespace {

int compared = 0, symbols = 0;

// The C side of the comparison: an out-of-range level is formally UB for this unscoped C enum in C++,
// but it is exactly what C callers pass, and MSVC, GCC and Clang keep the int value.
QRecLevel toC(qr::EcLevel level) { return static_cast<QRecLevel>(static_cast<int>(level)); }

// ours must equal the raw C result: the same error (errno) or the same symbol, module by module.
void same(const qr::Result<qr::Code>& ours, QRcode* raw, int rawErrno)
{
    ++compared;
    if (!raw) {
        assert(!ours && ours.error().code == std::error_code(rawErrno, std::generic_category()) &&
               ours.error().message == ours.error().code.message());
        return;
    }
    ++symbols;
    const std::unique_ptr<QRcode, decltype(&QRcode_free)> guard(raw, QRcode_free);
    assert(ours && ours->version() == raw->version && ours->width() == raw->width);
    for (int y = 0; y < raw->width; ++y)
        for (int x = 0; x < raw->width; ++x)
            assert(ours->isDark(x, y) == static_cast<bool>(raw->data[y * raw->width + x] & 1));
}

void sameText(const std::string& text, qr::EcLevel level, int version)
{
    errno = 0;
    QRcode* raw = QRcode_encodeString(text.c_str(), version, toC(level), QR_MODE_8, 1);
    const int e = errno;
    same(qr::encode(text, level, version), raw, e);
}

void sameData(const std::vector<std::uint8_t>& data, qr::EcLevel level, int version)
{
    errno = 0;
    QRcode* raw = QRcode_encodeData(static_cast<int>(data.size()), data.data(), version, toC(level));
    const int e = errno;
    same(qr::encode(data, level, version), raw, e);
}

qr::EcLevel level(int v) { return static_cast<qr::EcLevel>(v); } // fixed underlying type: no UB

// Rebuilds the module matrix from toSvg()'s path ("M<x> <y>h<run>v1h-<run>z" per dark run).
std::vector<std::string> modulesFromSvg(const std::string& svg, int size)
{
    std::vector<std::string> rows(size, std::string(size, '.'));
    const auto d = svg.find(" d=\"") + 4;
    std::istringstream path(svg.substr(d, svg.find('"', d) - d));
    char m, h, v, z;
    int x, y, run, one, back;
    while (path >> m >> x >> y >> h >> run >> v >> one >> h >> back >> z) {
        assert(m == 'M' && v == 'v' && one == 1 && back == -run && z == 'z');
        for (int i = 0; i < run; ++i)
            rows[y][x + i] = '#';
    }
    return rows;
}

} // namespace

int main()
{
    using std::errc;
    using qr::EcLevel;

    // --- Fix 5: first calls from many threads at once (lazy table init is the race) ----
    // Smoke test: the race window is narrow, so a missing lock rarely shows here (it did not in 10 runs).
    {
        const auto reference = [] {
            QRcode* c = QRcode_encodeString("THREADS", 0, QR_ECLEVEL_H, QR_MODE_8, 1);
            std::string s(reinterpret_cast<char*>(c->data), static_cast<std::size_t>(c->width * c->width));
            QRcode_free(c);
            return s;
        };
        std::vector<std::string> results(8);
        std::vector<std::thread> threads;
        for (auto& out : results)
            threads.emplace_back([&out] {
                for (int i = 0; i < 20; ++i) {
                    auto c = qr::encode("THREADS", EcLevel::H);
                    assert(c);
                    std::string s;
                    for (int y = 0; y < c->width(); ++y)
                        for (int x = 0; x < c->width(); ++x)
                            s += c->isDark(x, y) ? '1' : '0';
                    out = s;
                }
            });
        for (auto& t : threads)
            t.join();
        std::string want;
        for (char module : reference())
            want += (module & 1) ? '1' : '0';
        for (const auto& got : results)
            assert(got == want);
    }

    // --- Same as the C API: every input x every level x every version ----------------
    const EcLevel levels[] = {level(INT_MIN), level(-1), level(4), level(100), level(INT_MAX),
                              EcLevel::L,     EcLevel::M, EcLevel::Q, EcLevel::H};
    std::vector<int> versions{INT_MIN, -100, -1, 41, 42, 1000, INT_MAX};
    for (int v = 0; v <= 40; ++v)
        versions.push_back(v);

    std::vector<std::uint8_t> all256;
    for (int i = 0; i < 256; ++i)
        all256.push_back(static_cast<std::uint8_t>(i));
    const std::string texts[] = {
        // bad
        "",                       // empty: EINVAL in C
        "\xFF\xFE\x80 not UTF-8", // invalid UTF-8 is just bytes to the library
        std::string(1300, 'x'),   // fits 40-L/M/Q, not 40-H (1273 bytes)
        std::string(2954, 'x'),   // one byte over the 8-bit capacity of 40-L (2953)
        std::string(4297, 'A'),   // one char over the alphanumeric capacity of 40-L (4296)
        std::string(7090, '7'),   // one digit over the numeric capacity of 40-L (7089)
        std::string(20000, 'x'),  // far too big
        // good
        "HELLO WORLD",
        "hello world",
        "0123456789012345678901234567890",
        "za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87 g\xC4\x99\xC5\x9Bl\xC4\x85 ja\xC5\xBA\xC5\x84", // UTF-8
        std::string(2953, 'x'),
        std::string(7089, '7'),
    };
    const std::vector<std::uint8_t> datas[] = {
        // bad
        {},                                     // empty: EINVAL in C
        std::vector<std::uint8_t>(1300, 0xAB),  // too big for 40-H
        std::vector<std::uint8_t>(2954, 0x00),  // one byte over 40-L
        std::vector<std::uint8_t>(20000, 0xFF), // far too big
        // good
        {0x00},
        {0x00, 0xFF, 0x00, 0x42},
        all256,
        std::vector<std::uint8_t>(2953, 0x00),
    };

    for (EcLevel l : levels)
        for (int v : versions) {
            for (const auto& t : texts)
                sameText(t, l, v);
            for (const auto& d : datas)
                sameData(d, l, v);
        }

    // Empty span with a non-null pointer and string_view without data: same as C's empty input.
    const std::uint8_t byte = 0x41;
    errno = 0;
    QRcode* raw = QRcode_encodeData(0, &byte, 0, QR_ECLEVEL_M);
    int rawErrno = errno; // read before qr::encode touches errno
    same(qr::encode(qr::span<const std::uint8_t>(&byte, 0), EcLevel::M), raw, rawErrno);
    errno = 0;
    raw = QRcode_encodeString(nullptr, 0, QR_ECLEVEL_M, QR_MODE_8, 1);
    rawErrno = errno;
    same(qr::encode(std::string_view{}, EcLevel::M), raw, rawErrno);

    std::printf("same as C API: %d cases (%d errors, %d symbols)\n", compared, compared - symbols, symbols);

    // --- Stale errno never leaks into the result -------------------------------------
    errno = EDOM;
    assert(qr::encode("ok", EcLevel::M));
    errno = EDOM;
    auto stale = qr::encode("ok", EcLevel::M, 41);
    assert(!stale && stale.error().code == errc::invalid_argument);

    // --- Fix 1: embedded NUL. C encodes only the part before it; we refuse ------------
    using namespace std::string_view_literals;
    for (std::string_view s : {"a\0b"sv, "\0abc"sv, "abc\0"sv, "\0"sv, "\0\0\0"sv}) {
        const auto ours = qr::encode(s, EcLevel::M);
        assert(!ours && ours.error().code == errc::invalid_argument);
    }
    raw = QRcode_encodeString("a\0b", 0, QR_ECLEVEL_M, QR_MODE_8, 1);
    assert(raw); // C reports success for "a\0b" and drops "b"
    QRcode_free(raw);

    // --- Fix 3: huge input gets the same errors as input one over the limit -------------
    {
        const std::string huge(std::size_t{1} << 28, 'x');
        const qr::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(huge.data()), huge.size());
        for (int v : {0, 1, 40, 41, -1}) {
            const errc want = v == 41 || v == -1 ? errc::invalid_argument : errc::result_out_of_range;
            const auto text = qr::encode(huge, EcLevel::L, v), data = qr::encode(bytes, EcLevel::L, v);
            assert(!text && text.error().code == want);
            assert(!data && data.error().code == want);
        }
    }

    // --- Wrapper basics ----------------------------------------------------------------
    // Version 1 is 21x21; finder patterns: dark outer ring, light inner ring, dark centre.
    auto r = qr::encode("HELLO WORLD", EcLevel::M, 1);
    assert(r);
    assert(r->version() == 1 && r->width() == 21);
    constexpr int dark[][2] = {{0, 0}, {6, 0}, {0, 6}, {6, 6}, {14, 0}, {20, 0}, {0, 14}, {0, 20}, {3, 3}};
    for (auto [x, y] : dark)
        assert(r->isDark(x, y));
    assert(!r->isDark(1, 1) && !r->isDark(7, 7));

    // Move keeps ownership in one place (QRcode_free runs once; checked by the debug CRT and ASan).
    qr::Code moved = std::move(*r);
    assert(moved.width() == 21);

    // Requested version is a minimum: data that does not fit gets a larger symbol.
    auto grown = qr::encode(std::string(100, 'a'), EcLevel::H, 1);
    assert(grown && grown->version() > 1 && grown->width() == 17 + 4 * grown->version());

    // Error codes compare equal to std::errc.
    auto fails = [](const qr::Result<qr::Code>& res, errc want) { return !res && res.error().code == want; };
    assert(fails(qr::encode("x", EcLevel::M, 41), errc::invalid_argument));
    assert(fails(qr::encode("x", level(4)), errc::invalid_argument));
    assert(fails(qr::encode(qr::span<const std::uint8_t>{}, EcLevel::M), errc::invalid_argument));
    auto e = qr::encode(std::vector<std::uint8_t>(3000, 0x41), EcLevel::L);
    assert(fails(e, errc::result_out_of_range));
    std::printf("too big -> %s\n", e.error().message.c_str());

    // --- orThrow: the code, or std::system_error with the same error_code ---------------
    assert(qr::orThrow(qr::encode("HELLO WORLD", EcLevel::M, 1)).width() == 21);
    assert(qr::orThrow(qr::encode(std::vector<std::uint8_t>{1, 2, 3}, EcLevel::L)).version() == 1);
    const auto throws = [](auto call, errc want) {
        try {
            call();
        } catch (const std::system_error& ex) {
            return ex.code() == want;
        }
        return false;
    };
    assert(throws([] { qr::orThrow(qr::encode("x", EcLevel::M, 41)); }, errc::invalid_argument));
    assert(throws([] { qr::orThrow(qr::encode("a\0b"sv, EcLevel::M)); }, errc::invalid_argument));
    assert(throws([] { qr::orThrow(qr::encode(qr::span<const std::uint8_t>{}, level(-1))); }, errc::invalid_argument));
    assert(throws([] { qr::orThrow(qr::encode(std::string(3000, 'x'), EcLevel::L)); }, errc::result_out_of_range));

    // --- toSvg / toText: exactly the modules of the code, inside a 4-module light margin
    for (const auto& c : {qr::orThrow(qr::encode("HELLO WORLD", EcLevel::M, 1)), qr::orThrow(qr::encode(all256, EcLevel::H))}) {
        const int size = c.width() + 2 * qr::quietZone;
        std::vector<std::string> want(size, std::string(size, '.'));
        for (int y = 0; y < c.width(); ++y)
            for (int x = 0; x < c.width(); ++x)
                if (c.isDark(x, y))
                    want[y + qr::quietZone][x + qr::quietZone] = '#';

        const std::string svg = qr::toSvg(c);
        const std::string n = std::to_string(size);
        assert(svg.rfind("<svg ", 0) == 0 && svg.find("viewBox=\"0 0 " + n + ' ' + n + '"') != std::string::npos);
        assert(modulesFromSvg(svg, size) == want);

        std::istringstream text(qr::toText(c));
        std::vector<std::string> got;
        for (std::string line; std::getline(text, line);) {
            assert(line.size() == 2u * size);
            std::string row;
            for (std::size_t i = 0; i < line.size(); i += 2) {
                assert(line.compare(i, 2, "##") == 0 || line.compare(i, 2, "  ") == 0);
                row += line[i] == '#' ? '#' : '.';
            }
            got.push_back(row);
        }
        assert(got == want);
    }

    std::puts("all tests passed");
}
