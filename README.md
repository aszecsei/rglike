# rglike

> a small roguelike using EnTT and ftxui

[![Code Language](https://img.shields.io/github/languages/top/aszecsei/rglike?style=for-the-badge)](https://github.com/aszecsei/rglike/search?l=c%2B%2B)
[![Code Size](https://img.shields.io/github/languages/code-size/aszecsei/rglike?style=for-the-badge)](https://github.com/aszecsei/rglike)
[![Licence](https://img.shields.io/github/license/aszecsei/rglike?style=for-the-badge)](LICENSE.md)
[![Code Quality](https://img.shields.io/codefactor/grade/github/aszecsei/rglike/main?style=for-the-badge)](https://www.codefactor.io/repository/github/aszecsei/rglike/)
[![Last Commit](https://img.shields.io/github/last-commit/aszecsei/rglike?style=for-the-badge)](https://github.com/aszecsei/rglike/commits/main)

## Getting Started

This project uses CMake as its build system, with no external dependencies.
So long as you have a C++ compiler able to handle C++20, you should be able to
build this project.

```shell
mkdir build && cd build
cmake ..
# if you're using linux makefiles as your cmake generator:
make
# if you're using ninja:
ninja
# etc
cd game
./rglike
```

The game loads `data` from, and writes `logs` to, the directory you run it from.
With Visual Studio and other multi-config generators, the executable is in
`game/Debug` or `game/Release` instead of `game`.

Options:

- `--seed <number>`: use this seed for every new game. The seed of each game is
  written to `logs/engine.log`, so you can use it to replay a map.
- `--data <directory>`: load game data from another directory. For example, use
  the repository's `data` directory to test edits without rebuilding.

To run the tests, run `ctest --output-on-failure` in the `build` directory (add
`-C Debug` for Visual Studio builds).

For use with Visual Studio, open `rglike.sln` (`rglike.slnx` in Visual Studio
2026) in the `build` directory and start debugging.

## Third-Party Libraries

This project uses a number of third-party dependencies which should be managed by
either CMake's FetchContent system or Cargo. Specifically:

- [fmt](https://github.com/fmtlib/fmt)
- [spdlog](https://github.com/gabime/spdlog)
- [CLI11](https://github.com/CLIUtils/CLI11)
- [ftxui](https://github.com/ArthurSonzogni/ftxui)
- [EnTT](https://github.com/skypjack/entt)
- [Lua 5.4](https://github.com/lua/lua) (using the CMake bundle from [marovira](https://github.com/marovira/lua))
  - [sol2](https://github.com/ThePhD/sol2)

Please consider supporting the maintainers of these libraries!
