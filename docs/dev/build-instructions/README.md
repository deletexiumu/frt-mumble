# Build Mumble

This documentation is version-specific. The current ``master`` branch contains the unstable code for a future release of Mumble.
If you want to build an already released stable version of Mumble, use the respective branch.


## Prerequisites

A fundamental dependency for building Mumble is [git](https://git-scm.com/), so make sure you have it installed. If you are new to git, make sure to
checkout [this guide](https://guides.github.com/introduction/git-handbook/) on git's basics in order to be able to follow the given instructions.

Furthermore Mumble requires a **Cpp20**-conform compiler.

You'll also need [`python`](https://www.python.org/downloads/). For detailed installation help, see [their Beginner's Guide](https://wiki.python.org/moin/BeginnersGuide(2f)Download.html).

Finally, you will need [`CMake`](https://cmake.org/) v3.28 or later.

## Checkout the code

The first step in building Mumble is to clone this repository and all the submodules via `git clone --depth 1 --recursive https://github.com/deletexiumu/frt-mumble.git`.

_Tip:_ You can also [build a specific version or commit](faq.md#build-a-specific-version-or-commit) of Mumble.


## The Mumble Dependency Provider

Mumble provides its own CMake [dependency provider](https://cmake.org/cmake/help/latest/guide/using-dependencies/index.html#dependency-providers) that
can be used in case automatically downloading and building certain dependencies (instead of requiring them to be installed on your system) is
desirable. For more information, please read the [associated documentation](dependency_provider.md).


## Using the BUILD_NUMBER variable

The third component of the version is the "build" or "patch" number. It is specified via cmake as a variable, e.g. ``-DBUILD_NUMBER=3``. If not
specified, it is ``0``. Releases take it from their tag, see [Updates and releases](../updates.md).


## Specific Instructions

In order to actually build Mumble, you can follow one of the following instruction sets:
- [Build on Windows](build_windows.md)
- [Build on macOS](build_macos.md)
- [Static build](build_static.md)


Furthermore you might find these helpful as well:
- [FAQ](faq.md)
- [Common build errors](common_build_errors.md)
- [List of available cmake options](cmake_options.md)
- [IDE integration](ide_integration.md)
- [Create an installer](build_installer.md)
- [Setup Visual Studio](setup_visual_studio.md)
