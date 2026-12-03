# smartsightd

## Build (native)

```bash
cmake -S . -B build
cmake --build build
./build/tools/pan-tilt-cli
```

## Build (aarch64 cross-compile)

Requires `aarch64-linux-gnu-g++` (`sudo apt install g++-aarch64-linux-gnu`) and CMake 3.21 or newer.

```bash
cmake -S . -B build-aarch64 --toolchain cmake/toolchain-aarch64-linux-gnu.cmake
cmake --build build-aarch64
```

The binary is `build-aarch64/tools/pan-tilt-cli`. Copy it to the target to run it.

## Clean

Remove build outputs but keep the configuration:

```bash
cmake --build build --target clean
cmake --build build-aarch64 --target clean
```

Remove the build directories entirely (full reset):

```bash
rm -rf build build-aarch64
```
