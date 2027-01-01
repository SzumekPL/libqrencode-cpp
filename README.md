<p align="center">
  <img width="700" src="docs/logo.svg" alt="libqrencode-cpp: qr codes for modern C++">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-17%20%7C%2023-8b5cf6?style=flat-square" alt="C++17 and C++23">
  <img src="https://img.shields.io/badge/libqrencode-4.1.1-f472b6?style=flat-square" alt="libqrencode 4.1.1">
  <img src="https://img.shields.io/badge/wrapper-one%20header-0ea5e9?style=flat-square" alt="the wrapper is one header">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-3fb950?style=flat-square" alt="MIT license"></a>
</p>

<p align="center">
  <a href="#-quick-start">Quick start</a> ·
  <a href="#-api">API</a> ·
  <a href="#-errors">Errors</a> ·
  <a href="#-differences-from-the-c-api">Differences from C</a>
</p>

<h1></h1>

<img align="right" width="50%" src="docs/typed.svg" alt="The same job: 24 lines in C, 6 with libqrencode-cpp">

**The libqrencode you know, without the pain of C.**

A small C++17/C++23 wrapper for [libqrencode](https://github.com/fukuchi/libqrencode) 4.1.1, the C library that makes QR codes.

- **Easy:** text in, QR code out, with ready SVG and text output.
- **Safe:** `QRcode*` is freed for you, and many threads can call it.
- **Clear:** errors are values (`std::expected`), or exceptions with `qr::orThrow`.
- **Small:** one header, C++17 or C++23.
- **Tested:** 9074 cases compared with the C library.

<br clear="right">

## 🚀 Quick start

### Step 1. Add it to your project

<details>
<summary><b>As a subfolder</b></summary>
<br>

```cmake
add_subdirectory(libqrencode-cpp)
target_link_libraries(my_app PRIVATE qrencode_cpp::qrencode_cpp)
```

</details>

<details>
<summary><b>As an installed package</b></summary>
<br>

First `cmake --install build --prefix <folder>`, then:

```cmake
find_package(qrencode_cpp CONFIG REQUIRED) # with -DCMAKE_PREFIX_PATH=<folder>
target_link_libraries(my_app PRIVATE qrencode_cpp::qrencode_cpp)
```

</details>

### Step 2. Use it

```cpp
#include <qrencode.hpp>
#include <cstdio>
#include <fstream>

int main()
{
    auto code = qr::encode("https://example.com", qr::EcLevel::M);
    if (!code) {
        std::fprintf(stderr, "error: %s\n", code.error().message.c_str());
        return 1;
    }
    std::ofstream("qr.svg") << qr::toSvg(*code);
    std::fputs(qr::toText(*code).c_str(), stdout);
}
```

With exceptions instead of `std::expected`:

```cpp
try {
    const qr::Code code = qr::orThrow(qr::encode("https://example.com", qr::EcLevel::M));
    // ...
} catch (const std::system_error& e) {
    // e.code() == std::errc::result_out_of_range and so on
}
```

## 📖 API

| Call | What it does |
|---|---|
| `qr::encode(std::string_view text, qr::EcLevel level, int version = 0)` | Encodes text. Digits and capital letters use compact modes, the rest (e.g. UTF-8) uses the 8-bit mode. |
| `qr::encode(qr::span<const std::uint8_t> data, qr::EcLevel level, int version = 0)` | Encodes any bytes (also `0`) in the 8-bit mode. |
| `qr::orThrow(result)` | Returns the value from `result` or throws `std::system_error` with the same `code` and `message`. |
| `qr::Result<T>` | `qr::expected<T, qr::Error>`; `encode` returns `qr::Result<qr::Code>`. |
| `qr::expected`, `qr::span` | `std::expected` and `std::span` when the standard library has them (C++23, C++20); in C++17 `tl::expected` and `nonstd::span` (span-lite) with almost the same interface. |
| `qr::Error` | `code` (`std::error_code`) to compare and `message` with a text. |
| `Code::width()` | The side of the symbol in modules (21 for version 1, 177 for version 40). |
| `Code::version()` | The version of the symbol, 1–40. |
| `Code::isDark(x, y)` | Is the module dark; `x` and `y` from 0 to `width() - 1`. |
| `qr::toSvg(code)` | An SVG file with a margin of 4 modules, dark on white. One unit for each module, so it scales without blur. |
| `qr::toText(code)` | Text for logs and a terminal: `##` is a dark module, two spaces are a light one, with a margin of 4 modules. A scanner can read it only as dark text on a light background. |

<details>
<summary><b>Good to know: error levels, versions, threads</b></summary>
<br>

- `level` is `qr::EcLevel::L`, `M`, `Q` or `H`: the code survives damage of about 7, 15, 25 or 30%.
- `version` is a minimum: `0` chooses the smallest version that fits. When the data does not fit in the given version, the library chooses a bigger one without an error.
- `qr::Code` frees the symbol itself (`QRcode_free`). You can move it, but you cannot copy it.
- `isDark` does not add a margin: when you draw the code yourself, add 4 light modules on each side (`qr::quietZone`).
- You can call `qr::encode` from many threads at the same time.

</details>

## 🚨 Errors

`code.error()` is a `qr::Error`. Its field `code` is a `std::error_code` in `std::generic_category()` with the `errno` value set by libqrencode. `message` is the text of this code (libqrencode has no messages of its own). Compare `code` with `std::errc`, e.g. `code.error().code == std::errc::invalid_argument`:

| `std::errc` | When |
|---|---|
| `invalid_argument` | a version outside 0–40, a wrong error correction level, empty data, a NUL character in the text |
| `result_out_of_range` | the data does not fit even in version 40 |
| `not_enough_memory` | not enough memory |
| `state_not_recoverable` | an internal error of the library that did not set `errno` |

## 🔍 Differences from the C API

The wrapper returns exactly the same as the C API. The test checks this mostly on bad data: for 9074 combinations of text, data, version and level (7393 of them end with an error) it compares every error code and every module of the symbol. The differences below are there on purpose. They are fixes:

<details>
<summary><b>Show all 5 differences</b></summary>
<br>

1. **A NUL character in the text.** C silently encodes only the part before it. The wrapper returns `invalid_argument`. For data with zeros use the version with `qr::span`.
2. **NULL without `errno`.** In C an old `errno` stays, or `0`, which looks like success. The wrapper returns `state_not_recoverable`.
3. **Very big data.** From about 256 MB, a bit counter of type `int` overflows in C, and the library copies data until there is no memory. The wrapper returns `result_out_of_range`, like C for smaller data that does not fit.
4. **A wrong error correction level.** The wrapper rejects it before it calls C, because in C++ a value outside `QRecLevel` is undefined behavior. The error is the same as in C: `invalid_argument`.
5. **Threads.** A libqrencode built without pthreads (e.g. with MSVC) fills its tables without a lock, so calls at the same time can give a broken code. The wrapper uses a mutex, so the calls go one after another.

</details>

## 🔧 For developers

<details>
<summary><b>Build and test</b></summary>
<br>

You need CMake 3.24 or newer and a compiler with C++17 or newer. CMake downloads libqrencode with FetchContent (git, the release tag from the first `GIT_TAG` in `CMakeLists.txt`) and builds it as a static library. It also downloads two headers that replace missing types in C++17: [tl::expected](https://github.com/TartanLlama/expected) v1.3.1 and [span-lite](https://github.com/martinmoene/span-lite) v0.11.0. C++23 does not use them.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build --config Release
```

```powershell
ctest --test-dir build -C Release --output-on-failure
```

</details>

<details>
<summary><b>CI</b></summary>
<br>

- **CI** (`.github/workflows/ci.yml`) builds the project and runs the tests on every push to `main` and every PR: GCC and Clang on Ubuntu, MSVC on Windows, in Debug and Release (C++23), GCC in C++17, and GCC with ASan and UBSan (leaks, double free, access outside a buffer, undefined behavior). After the tests it installs the package and builds `test/consumer` with `find_package`, like another project would.
- **Upstream** (`.github/workflows/upstream.yml`) checks every Monday if there is a newer libqrencode release tag. If yes, it updates the first `GIT_TAG`, builds, runs the tests and opens an issue `Upstream <tag>: tests passed/failed` with the result and a ready change for `CMakeLists.txt` (one issue for each release). You can also start it by hand (Actions → Upstream → Run workflow).

</details>

## 🚧 Limits

- Not supported: Micro QR, structured append, Kanji mode and ECI/FNC1.
- The mutex makes calls wait for each other also where libqrencode has pthreads. In typical use this does not matter.

## 📄 License

libqrencode uses the LGPL 2.1 or newer and is linked statically here. When you distribute your program, you must meet the conditions of the LGPL, for example make it possible to link the program again with another version of libqrencode. The wrapper itself uses the MIT license (file `LICENSE`). The two C++17 headers installed with the package have their own licenses: tl::expected CC0, span-lite Boost Software License 1.0.

---

🤖 AI model used: Claude Opus 5.6 eXtra
