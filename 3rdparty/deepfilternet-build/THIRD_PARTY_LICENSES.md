# Third-party licenses of DeepFilterNet3

Mumble links the Rust crates below statically when it is built with the `deepfilternet` option. They are the
packages in `Cargo.lock`, so some of them are only used at build time or on other platforms. The license texts are in
the source of each crate, which cargo downloads from crates.io or the listed repository.

The DeepFilterNet3 model that is built in comes with DeepFilterNet and has the same license (MIT OR Apache-2.0).

To update this list after changing `Cargo.lock`, run `cargo metadata --locked --format-version 1` in this directory
and list the name, version and license of each package.

| Crate | Version | License |
| --- | --- | --- |
| adler2 | 2.0.1 | 0BSD OR MIT OR Apache-2.0 |
| adler32furious | 0.1.2 | MIT OR Apache-2.0 |
| ahash | 0.7.9 | MIT OR Apache-2.0 |
| aho-corasick | 1.1.5 | Unlicense OR MIT |
| anyhow | 1.0.105 | MIT OR Apache-2.0 |
| anymap2 | 0.13.0 | MIT/Apache-2.0 |
| ar_archive_writer | 0.5.1 | Apache-2.0 WITH LLVM-exception |
| autocfg | 1.5.2 | Apache-2.0 OR MIT |
| bit-set | 0.5.3 | MIT/Apache-2.0 |
| bit-vec | 0.6.3 | MIT/Apache-2.0 |
| bitflags | 2.13.2 | MIT OR Apache-2.0 |
| byteorder | 1.5.1 | Unlicense OR MIT |
| bytes | 1.12.2 | MIT |
| cc | 1.16.0 | MIT OR Apache-2.0 |
| cfg-if | 1.0.5 | MIT OR Apache-2.0 |
| const-random | 0.1.20 | MIT OR Apache-2.0 |
| const-random-macro | 0.1.18 | MIT OR Apache-2.0 |
| crc32fast | 1.5.6 | MIT OR Apache-2.0 |
| crunchy | 0.2.4 | MIT |
| deep_filter | 0.5.6 | MIT/Apache-2.0 |
| deranged | 0.5.9 | MIT OR Apache-2.0 |
| derive-new | 0.5.9 | MIT |
| dlv-list | 0.5.2 | MIT OR Apache-2.0 |
| downcast-rs | 1.2.1 | MIT/Apache-2.0 |
| dyn-clone | 1.0.20 | MIT OR Apache-2.0 |
| educe | 0.4.23 | MIT |
| either | 1.19.0 | MIT OR Apache-2.0 |
| enum-ordinalize | 3.1.15 | MIT |
| errno | 0.3.15 | MIT OR Apache-2.0 |
| filetime | 0.2.30 | MIT/Apache-2.0 |
| find-msvc-tools | 0.1.18 | MIT OR Apache-2.0 |
| flate2 | 1.2.0 | MIT OR Apache-2.0 |
| getrandom | 0.2.17 | MIT OR Apache-2.0 |
| getrandom | 0.4.4 | MIT OR Apache-2.0 |
| half | 2.7.1 | MIT OR Apache-2.0 |
| hashbrown | 0.11.2 | Apache-2.0/MIT |
| hashbrown | 0.13.2 | MIT OR Apache-2.0 |
| itertools | 0.10.5 | MIT/Apache-2.0 |
| itertools | 0.14.0 | MIT OR Apache-2.0 |
| itoa | 1.0.19 | MIT OR Apache-2.0 |
| kstring | 2.0.2 | MIT OR Apache-2.0 |
| lazy_static | 1.5.1 | MIT OR Apache-2.0 |
| libc | 0.2.192 | MIT OR Apache-2.0 |
| libm | 0.2.16 | MIT |
| linux-raw-sys | 0.12.1 | Apache-2.0 WITH LLVM-exception OR Apache-2.0 OR MIT |
| liquid | 0.26.11 | MIT OR Apache-2.0 |
| liquid-core | 0.26.11 | MIT OR Apache-2.0 |
| liquid-derive | 0.26.10 | MIT OR Apache-2.0 |
| liquid-lib | 0.26.11 | MIT OR Apache-2.0 |
| log | 0.4.35 | MIT OR Apache-2.0 |
| maplit | 1.0.2 | MIT/Apache-2.0 |
| matrixmultiply | 0.3.11 | MIT/Apache-2.0 |
| memchr | 2.8.4 | Unlicense OR MIT |
| memmap2 | 0.5.10 | MIT OR Apache-2.0 |
| minimal-lexical | 0.2.1 | MIT/Apache-2.0 |
| miniz_oxide | 0.9.1 | MIT OR Zlib OR Apache-2.0 |
| ndarray | 0.15.6 | MIT OR Apache-2.0 |
| nom | 7.1.3 | MIT |
| num-bigint | 0.4.8 | MIT OR Apache-2.0 |
| num-complex | 0.4.6 | MIT OR Apache-2.0 |
| num-conv | 0.1.0 | MIT OR Apache-2.0 |
| num-integer | 0.1.47 | MIT OR Apache-2.0 |
| num-traits | 0.2.19 | MIT OR Apache-2.0 |
| object | 0.37.3 | Apache-2.0 OR MIT |
| once_cell | 1.21.4 | MIT OR Apache-2.0 |
| ordered-multimap | 0.6.0 | MIT |
| paste | 1.0.15 | MIT OR Apache-2.0 |
| percent-encoding | 2.3.2 | MIT OR Apache-2.0 |
| pest | 2.9.5 | MIT OR Apache-2.0 |
| pest_derive | 2.9.5 | MIT OR Apache-2.0 |
| pest_generator | 2.9.5 | MIT OR Apache-2.0 |
| pest_meta | 2.9.5 | MIT OR Apache-2.0 |
| pest_stack_guard | 1.0.1 | MIT OR Apache-2.0 |
| powerfmt | 0.2.1 | MIT OR Apache-2.0 |
| ppv-lite86 | 0.2.21 | MIT OR Apache-2.0 |
| primal-check | 0.3.4 | MIT OR Apache-2.0 |
| proc-macro2 | 1.0.113 | MIT OR Apache-2.0 |
| prost | 0.11.9 | Apache-2.0 |
| prost-derive | 0.11.9 | Apache-2.0 |
| psm | 0.1.31 | MIT OR Apache-2.0 |
| quote | 1.0.47 | MIT OR Apache-2.0 |
| r-efi | 7.2.0 | MIT OR Apache-2.0 OR LGPL-2.1-or-later |
| rand | 0.8.8 | MIT OR Apache-2.0 |
| rand_chacha | 0.3.1 | MIT OR Apache-2.0 |
| rand_core | 0.6.4 | MIT OR Apache-2.0 |
| rand_distr | 0.4.3 | MIT OR Apache-2.0 |
| rawpointer | 0.2.1 | MIT/Apache-2.0 |
| realfft | 3.5.1 | MIT |
| regex | 1.13.2 | MIT OR Apache-2.0 |
| regex-automata | 0.4.19 | MIT OR Apache-2.0 |
| regex-syntax | 0.8.12 | MIT OR Apache-2.0 |
| rubato | 0.14.1 | MIT |
| rust-ini | 0.19.0 | MIT |
| rustfft | 6.4.1 | MIT OR Apache-2.0 |
| rustix | 1.1.7 | Apache-2.0 WITH LLVM-exception OR Apache-2.0 OR MIT |
| same-file | 1.0.6 | Unlicense/MIT |
| scan_fmt | 0.2.6 | MIT |
| serde | 1.0.230 | MIT OR Apache-2.0 |
| serde_core | 1.0.230 | MIT OR Apache-2.0 |
| serde_derive | 1.0.230 | MIT OR Apache-2.0 |
| shlex | 2.0.1 | MIT OR Apache-2.0 |
| simd-adler32 | 0.3.10 | MIT |
| sirocco | 0.4.3 | MIT OR Apache-2.0 |
| smallvec | 1.16.7 | MIT OR Apache-2.0 |
| stacker | 0.1.25 | MIT OR Apache-2.0 |
| static_assertions | 1.1.0 | MIT OR Apache-2.0 |
| strength_reduce | 0.2.4 | MIT OR Apache-2.0 |
| string-interner | 0.14.0 | MIT/Apache-2.0 |
| syn | 1.0.109 | MIT OR Apache-2.0 |
| syn | 2.0.119 | MIT OR Apache-2.0 |
| syn | 3.0.12 | MIT OR Apache-2.0 |
| tar | 0.4.47 | MIT OR Apache-2.0 |
| thiserror | 1.0.69 | MIT OR Apache-2.0 |
| thiserror-impl | 1.0.69 | MIT OR Apache-2.0 |
| time | 0.3.45 | MIT OR Apache-2.0 |
| time-core | 0.1.7 | MIT OR Apache-2.0 |
| time-macros | 0.2.25 | MIT OR Apache-2.0 |
| tiny-keccak | 2.0.2 | CC0-1.0 |
| tinyvec | 1.13.3 | Zlib OR Apache-2.0 OR MIT |
| tract-core | 0.19.16 | MIT/Apache-2.0 |
| tract-data | 0.19.16 | MIT/Apache-2.0 |
| tract-hir | 0.19.16 | MIT/Apache-2.0 |
| tract-linalg | 0.19.16 | MIT/Apache-2.0 |
| tract-nnef | 0.19.16 | MIT/Apache-2.0 |
| tract-onnx | 0.19.16 | MIT/Apache-2.0 |
| tract-onnx-opl | 0.19.16 | MIT/Apache-2.0 |
| tract-pulse | 0.19.16 | MIT/Apache-2.0 |
| tract-pulse-opl | 0.19.16 | MIT/Apache-2.0 |
| transpose | 0.2.3 | MIT OR Apache-2.0 |
| ucd-trie | 0.1.8 | MIT OR Apache-2.0 |
| unicode-ident | 1.0.27 | (MIT OR Apache-2.0) AND Unicode-3.0 |
| unicode-normalization | 0.1.26 | (MIT OR Apache-2.0) AND Unicode-3.0 |
| unicode-segmentation | 1.14.0 | MIT OR Apache-2.0 |
| version_check | 0.9.5 | MIT/Apache-2.0 |
| walkdir | 2.5.1 | Unlicense/MIT |
| wasi | 0.11.1+wasi-snapshot-preview1 | Apache-2.0 WITH LLVM-exception OR Apache-2.0 OR MIT |
| winapi-util | 0.1.11 | Unlicense OR MIT |
| windows-link | 0.101.0 | MIT OR Apache-2.0 |
| windows-link | 0.2.1 | MIT OR Apache-2.0 |
| windows-sys | 0.101.0 | MIT OR Apache-2.0 |
| windows-sys | 0.61.2 | MIT OR Apache-2.0 |
| xattr | 1.7.0 | MIT OR Apache-2.0 |
| zerocopy | 0.8.66 | BSD-2-Clause OR Apache-2.0 OR MIT |
| zerocopy-derive | 0.8.66 | BSD-2-Clause OR Apache-2.0 OR MIT |
| zlib-rs | 0.6.10 | Zlib |
