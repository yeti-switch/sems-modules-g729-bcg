[![Build Status](https://github.com/yeti-switch/sems-modules-g729-bcg/actions/workflows/build.yml/badge.svg)](https://github.com/yeti-switch/sems-modules-g729-bcg/actions/workflows/build.yml)
[![Made in Ukraine](https://img.shields.io/badge/made_in-ukraine-ffd700.svg?labelColor=0057b7)](https://stand-with-ukraine.pp.ua)

[![Stand With Ukraine](https://raw.githubusercontent.com/vshymanskyy/StandWithUkraine/main/banner-direct-team.svg)](https://stand-with-ukraine.pp.ua)

# libbcg729 codec wrapper for SEMS

## usage

add `module "sems-modules-g729-bcg/g729bcg"{}` in the `modules` section in `sems.conf`:
the module is installed in `/usr/lib/sems/plug-in/sems-modules-g729-bcg/`, a directory of its own as for
every codec module package

optional, the codec build, in the module's section (sems with `amci_configure`):
```
module "sems-modules-g729-bcg/g729bcg" {
    implementation = avx2    # base, sse42, avx2: instead of the best one for the CPU
}
```
A build this CPU cannot run, an unknown one or an unknown option stops sems from starting
(the error is logged). Without it, `G729BCG_IMPL=...` in the environment of sems forces a build (one the
CPU cannot run is ignored, with a warning).

## bcg729

[bcg729] 1.1.2 with local optimizations and fixes is in `third_party/bcg729` (git subtree,
`git diff 24d8436 HEAD:third_party/bcg729` shows the changes, fixes to upstream code are
described in [bcg729-changes.md](bcg729-changes.md)), linked statically.
It is built for x86-64, x86-64-v2 and x86-64-v3; the module picks the best one for the CPU
unless `G729BCG_IMPL` is set.

`sems-bcg729-bench` measures codec capacity (channels per CPU) on the current machine, see `-h`.

## Installation via Package (trixie)
```sh
# echo "deb [arch=amd64] https://deb.yeti-switch.org/debian/1.15 trixie main" > /etc/apt/sources.list.d/yeti.list
# wget http://deb.yeti-switch.org/yeti.gpg -O /etc/apt/trusted.gpg.d/deb.yeti-switch.org.asc
# apt update
# apt install sems-modules-g729-bcg
```
check [Documentation] for additional versions/distributions info

## Building from sources (trixie/forky)

### install prerequisites
```sh
# apt install git cmake clang build-essential devscripts
```

### get sources
```sh
$ git clone git@github.com:yeti-switch/sems-modules-g729-bcg.git
$ cd sems-modules-g729-bcg
```

### install dependencies (run from project directory)
```sh
# apt build-dep .
```

### build package
```sh
$ debian/gen-changelog.sh
$ dpkg-buildpackage -us -uc -b
```
`debian/changelog` is not kept in git: `debian/gen-changelog.sh` writes it from the history (the
build also does, when it is missing): one entry per release tag `vX.Y.Z` with the commit subjects
since the one before, and a snapshot entry `X.Y.ZgitNgHASH` for a commit `N` commits after the
last release (`0.0.0gitNgHASH` before the first one). That is the package version, and the version
the module reports (`core.show.modules`): the commit built. To release, publish a GitHub release
with a new tag `vX.Y.Z` on master: the release workflow builds and uploads the packages of
version `X.Y.Z`.

### run tests
```sh
$ cmake -S . -B build-tests -DG729BCG_BUILD_TESTS=ON
$ cmake --build build-tests -j$(nproc)
$ ctest --test-dir build-tests --output-on-failure
```

[Yeti]:http://yeti-switch.org/
[bcg729]:https://github.com/BelledonneCommunications/bcg729
[Documentation]:https://yeti-switch.org/docs/en/
