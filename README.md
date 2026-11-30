# Minkar's toolchain

The compilers and build tools that build Minkar
([minkaros/minkar](https://github.com/minkaros/minkar)): LLVM and clang (with lld and
tapi), Swift and swift-build, cctools and ld64, mig, xar, GNU make, unifdef, the CTF
tools, rpcgen, xcbuild, iig, ibtool and lzvndecode. It runs on the build host
(Ubuntu 24.04, x86-64) and targets Minkar on x86-64 and arm64 (`X86;AArch64`, with
x86-64 as the default triple).

Until 30 Nov 2026 this was `Developer/Default.xctoolchain` in Minkar's repository; its
history came here with `git subtree split` (step R1 of Minkar's `Docs/Structure.md`).

## How Minkar uses it

Each release here publishes two files, each pinned by URL and SHA-256 in Minkar's
`tools/toolchain/MANIFEST.bin` and `MANIFEST.src`:

- `minkar-toolchain-<version>-x86_64-linux.tar.xz`: the toolchain built, and the
  host build of LLVM that Minkar's Swift standard library is built against;
- `minkar-toolchain-<version>-src.tar.xz`: this repository at the release's tag.
  Minkar builds its own runtimes from it (compiler-rt, libc++, libunwind, Swift's
  standard library, the image's LLVM tools) and a few host tools (cctools' libmacho and
  libstuff, lzvndecode, the headers in `include/`).

Minkar's build fetches both (`tools/toolchain/fetch.sh`), checks their SHA-256 and the
tools' versions (`tools/manifest.sh check`), and unpacks them; it builds nothing here.

## Building it

The toolchain is built from a Minkar checkout, which some of its parts take sources
from (ld64 compiles xnu's digests; the CTF tools build from Minkar's dtrace; mig and
ld64 read xnu's headers), with this checkout as `TOOLCHAIN_SOURCE`:

```sh
cd minkar
sudo env TOOLCHAIN_SOURCE=/path/to/minkar-toolchain \
    bmake -m $PWD/BSD/share/mk ONLY_STAGE=Developer Developer
```

The host needs clang (not gcc), cmake and ninja; Minkar's `Docs/BUILDING.md` lists the
packages. A release's archives are made with `tools/package.sh` and checked with
`tools/manifest.sh check <toolchain>`: the sources' trees, each tool's version, and
that the same input compiles, links and archives to the same bytes twice.

## Credits

This toolchain comes from [ravynOS](https://github.com/ravynsoft/ravynos)'s own
(`Developer/Default.xctoolchain`), which Minkar took over when it forked ravynOS; much of
its history is ravynOS's. Its contributors up to the fork are listed in
[CREDITS-ravynOS.txt](CREDITS-ravynOS.txt), and ravynOS's license is in
[LICENSE-ravynOS](LICENSE-ravynOS).

## Licenses

Each component keeps its own license; `NOTICE` lists them, with the file that holds
each text. Code written for Minkar is under the BSD 2-Clause license
(`LICENSE-minkar`); code from ravynOS, under its license (`LICENSE-ravynOS`).
