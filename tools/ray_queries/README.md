# wgpu-native with ray queries

wgpu can trace with the ray tracing cores of a card, but the C library wgpu-native 29.0.1.1
cannot build or bind the structures that this needs. These patches add that.

| Patch | For |
| --- | --- |
| `wgpu-core-29.0.3-map-read-barrier.patch` | Backport of [wgpu #11270](https://github.com/gfx-rs/wgpu/pull/11270), a missing barrier before a result is read |
| `wgpu-native-29.0.1.1-local-core.patch` | Builds wgpu-native with the patched wgpu-core beside it |
| `wgpu-native-29.0.1.1-acceleration-structures.patch` | The new C functions |

They come from [SmartSpatial/bloodshot](https://github.com/SmartSpatial/bloodshot) and carry
the licence of wgpu, MIT or Apache 2.0.

Building needs git, curl, a C compiler, libclang and Rust 1.93. Run this in an empty folder,
with `BLOODSHOT` set to this repository:

```bash
P=$BLOODSHOT/tools/ray_queries
curl -L https://static.crates.io/crates/wgpu-core/wgpu-core-29.0.3.crate | tar xz
mv wgpu-core-29.0.3 wgpu-core
(cd wgpu-core && git apply $P/wgpu-core-29.0.3-map-read-barrier.patch)
git clone --branch v29.0.1.1 --recurse-submodules https://github.com/gfx-rs/wgpu-native
cd wgpu-native
git apply $P/wgpu-native-29.0.1.1-local-core.patch
git apply $P/wgpu-native-29.0.1.1-acceleration-structures.patch
cargo build --release --locked
mkdir -p ../wgpu/include/webgpu ../wgpu/lib
cp ffi/wgpu.h ffi/webgpu-headers/webgpu.h ../wgpu/include/webgpu/
cp target/release/libwgpu_native.so ../wgpu/lib/
```

Then build and run bloodshot with `WGPU_HOME` set to the new `wgpu` folder and its `lib`
folder in `LD_LIBRARY_PATH`. With the stock library bloodshot builds as before, without
ray queries.
