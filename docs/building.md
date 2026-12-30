# Building

Building needs your own disc image too: the build reads the game from it. Tests and debugging: [testing.md](testing.md).

The launcher lives in its own repository, [FrightWorks-launcher](https://github.com/FrightWorks/FrightWorks-launcher),
which is the `launcher/` submodule here. Clone with it:

```sh
git clone --recurse-submodules https://github.com/FrightWorks/FrightWorks-no100f.git
```

In a clone made without it, `git submodule update --init` fetches it (the launcher build scripts do that themselves).
After a pull that moves the launcher, `git submodule update` brings `launcher/` to the commit this repo names.

## Windows

Windows 10/11 x64 with Python 3.8 or newer and Git. The build downloads its own toolchain into the repo.

```powershell
powershell -ExecutionPolicy Bypass -File tools\build-helper.ps1
& "launcher\helper\publish\FrightWorks-No100F.exe" --extract "C:\path\to\game.iso" Disc\DATA
powershell -ExecutionPolicy Bypass -File tools\build-no100f.ps1
powershell -ExecutionPolicy Bypass -File tools\package-scooby.ps1 -Zip          # or -Installer (Velopack)
```

The game builds to `Play\`; packages go to `dist\`. Every build copies the button prompt icons into `Play\`; they
need Python and ImageMagick. No build includes an HD texture pack: players download one in the launcher (**Extras > HD
texture packs**) into `UserData\texture_packs`.

## Linux

x86_64, a native build from source (the release AppImage is built in Docker: [testing.md](testing.md)). Needs:

- clang 18 (14 fails; 15 to 17 untried), Ninja, Python 3 with Pillow
- ImageMagick (7's `magick`, or Ubuntu's ImageMagick 6 with `librsvg2-bin`)
- curl with CA certificates, rsync, and bsdtar (or 7z / unrar)
- the headers SDL3 builds from (X11; ALSA for sound), and SDL3 for the launcher's controller detection
- a Vulkan driver to run the game

CMake and the .NET 10 SDK are downloaded into `toolchain/`. On Ubuntu 24.04:

```sh
sudo apt install clang ninja-build python3 python3-pil imagemagick librsvg2-bin curl ca-certificates rsync \
    libarchive-tools pkg-config libx11-dev libxext-dev libxcursor-dev libxi-dev libxrandr-dev libxss-dev \
    libxtst-dev libasound2-dev
```

Ubuntu 22.04's clang 14 fails on the code's C++20. Add [LLVM's apt repository](https://apt.llvm.org), install
`clang-18 libstdc++-12-dev` instead of `clang`, and point `clang` and `clang++` on PATH at clang-18 (the script calls
them by those names). These packages build SDL3 for X11 only.

```sh
tools/build-no100f-linux.sh /path/to/game.iso   # extracts the disc the first time, then builds the game into Play/
tools/build-helper.sh                           # the game's helper: launcher/helper/publish/FrightWorks-No100F
Play/FrightWorks-No100F-Game                    # start the game
```

## Processors without AVX2

The game is normally built for x86-64-v3: AVX2 and FMA, which Intel Core processors have from 2013 (Haswell) and AMD's
from 2015 (Excavator). A second build of it, for x86-64-v2, needs only SSE4.2 (Intel Core from 2008, AMD from Bulldozer,
2011). The releases have both, and on a processor without AVX2 the normal game starts the other one by itself. Your own
build has only the normal one until you build the second too, after it:

```powershell
powershell -ExecutionPolicy Bypass -File tools\build-no100f.ps1 -CpuLevel 2
```

```sh
FRIGHTWORKS_CPU_LEVEL=2 tools/build-no100f-linux.sh /path/to/game.iso
```

It has its own build folder (`wiicompiled/native-build-v2`, `native-build-linux-v2`) and goes to `Play/` beside the normal
one, as `FrightWorks-No100F-Game-NoAVX2`. Building the normal one again removes it, so the two are never different code.
Keep starting `FrightWorks-No100F-Game`; `NO100F_NO_AVX2=1` makes it take the other one on any processor (for testing).
The game plays the same, bit for bit; it takes more processor time, because the fused multiply-adds are done in software (`wiicompiled/runtime/include/isa/ppc_isa_fma.h`).
