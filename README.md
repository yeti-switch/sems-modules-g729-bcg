[![Build Status](https://github.com/yeti-switch/sems-modules-g729-bcg/actions/workflows/build.yml/badge.svg)](https://github.com/yeti-switch/sems-modules-g729-bcg/actions/workflows/build.yml)
[![Made in Ukraine](https://img.shields.io/badge/made_in-ukraine-ffd700.svg?labelColor=0057b7)](https://stand-with-ukraine.pp.ua)

[![Stand With Ukraine](https://raw.githubusercontent.com/vshymanskyy/StandWithUkraine/main/banner-direct-team.svg)](https://stand-with-ukraine.pp.ua)

# libbcg729 codec wrapper for SEMS

## usage

add `module "g729bcg"{}` in the `modules` section in `sems.conf`

## bcg729

[bcg729] 1.1.2 is included in `third_party/bcg729` as a git subtree and linked
statically. It is built three times: for any x86-64 CPU, for x86-64-v2 (SSE4.2)
and for x86-64-v3 (AVX2). The module picks the best variant the CPU supports
when it loads and logs it:
```
g729: using bcg729 'v3' implementation
```
All variants produce bit-exact output. To force one, set `G729BCG_IMPL`
(`base`, `v2` or `v3`) in the environment of sems.

### capacity benchmark

`sems-bcg729-bench` (installed with the package) measures the codec on the
current machine: microseconds per 10 ms frame for encoding and decoding, and
the resulting number of two-way G.729 channels per CPU. It covers the codec
only; sems needs CPU per channel for RTP, jitter buffer etc. as well.
```sh
$ sems-bcg729-bench -i all                # every implementation this CPU supports
$ sems-bcg729-bench -c 1000               # 1000 channels with their own state: cache effects
$ sems-bcg729-bench -c 500 -t 0           # one thread per CPU: all-core clock, shared caches
$ sems-bcg729-bench recording.raw         # raw 8 kHz s16 mono input instead of synthetic
```

Local optimizations (bit-exact, verified by the tests below) are kept in the
subtree; `git diff 24d8436 HEAD -- third_party/bcg729` shows them against upstream:
- `src/LSPQuantizationSIMD.h`: SSE4.1/AVX2 L1, L2 and L3 codebook searches
- `src/fixedCodebookSearchSIMD.h`: SSE2 correlation matrix diagonals, with the eq56
  signs and the matrix mirroring folded into the same pass
- `src/utils.c`:
  - `synthesisFilter` with a shorter per-sample dependency chain, also used by
    `LPSynthesisFilter` and for the impulse response in `postFilter`
  - `interpolateExcitation` (SSE2), the adaptative codebook vector interpolation
    shared by the encoder and the decoder
  - `correlateVectors` (SSE2), also used by `fixedCodebookSearch`
- `src/findOpenLoopPitchDelay.c`: SSE2/AVX2 `getCorrelation`
- `src/decoder.c`: `bcg729Decoder` never reads past `bitStreamLength`
  (CVE-2026-71980, BelledonneCommunications/bcg729#23, plus the same flaw on
  G.729 SID and active frames; not fixed upstream as of 1.1.2)

Defining `BCG729_NO_SIMD` builds the plain C code paths only.

Update to a new upstream release:
```sh
$ git subtree pull --prefix=third_party/bcg729 --squash https://github.com/BelledonneCommunications/bcg729.git <tag>
```

## Installation via Package (bullseye)
```sh
# echo "deb [arch=amd64] https://deb.yeti-switch.org/debian/1.14 bookworm main" > /etc/apt/sources.list.d/yeti.list
# wget http://deb.yeti-switch.org/yeti.gpg -O /etc/apt/trusted.gpg.d/deb.yeti-switch.org.asc
# apt update
# apt install sems-modules-g729-bcg
```
check [Documentation] for additional versions/distributions info

## Building from sources (bullseye/bookworm)

### install prerequisites
```sh
# apt install git cmake build-essential devscripts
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
$ dpkg-buildpackage -us -uc -b
```

### run tests
ITU-T test vectors for every variant (vectors from `tests/bcg729-patterns-v1.1.2.zip`)
and a check that all variants produce identical output; variants the CPU cannot
run are skipped.
```sh
$ cmake -S . -B build-tests -DG729BCG_BUILD_TESTS=ON
$ cmake --build build-tests -j$(nproc)
$ ctest --test-dir build-tests --output-on-failure
```

[Yeti]:http://yeti-switch.org/
[bcg729]:https://github.com/BelledonneCommunications/bcg729
[Documentation]:https://yeti-switch.org/docs/en/
