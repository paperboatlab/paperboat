# The build image (paperboat#300): wasi-sdk, CMake, Ninja and the engine's WebAssembly SDK, every download pinned
# by sha256 (images/wasm-build-tools.sh) and the engine by commit, so a station's module
# (runtimes/wasm-build/lib/build-module.sh) is the same bytes on every machine. The engine's SDK is WebAssembly, the
# same for every architecture: it is built once, on the build machine's own architecture, and copied into each.
# The image is the base, the tools for its architecture and the SDK, with the optional toolkits a station's module links
# (pb#392): no host compiler, no git, no network need.
#
#   podman build --build-arg BASE=docker.io/library/debian@sha256:... --build-arg SIMPLICIAL=<commit> \
#                --build-arg TOOLKITS="optimization=<commit> control=<commit> opencv=<commit>" \
#                --build-arg VERSION=0.2.0 -f images/wasm-build.Containerfile -t paperboat-runtime-wasm-build:dev .
ARG BASE

# The engine's WebAssembly SDK, from simplicial at a pinned commit (its release's once one carries it)
FROM --platform=$BUILDPLATFORM ${BASE} AS engine
ARG BUILDARCH
ARG SIMPLICIAL
ARG JOBS
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl xz-utils unzip git python3 \
    && rm -rf /var/lib/apt/lists/*
COPY images/wasm-build-tools.sh /usr/local/bin/
RUN wasm-build-tools.sh "$BUILDARCH"
ENV PATH=/opt/cmake/bin:/opt/tools/bin:$PATH WASI_SDK_PREFIX=/opt/wasi-sdk
# compiler-rt's builtins for wasm32-wasip1 (libclang_rt.builtins.a), from LLVM at wasi-sdk 34's own commit, built once
# here and copied into every image: the two pinned tarballs ship different ones (the arm64-hosted clang compiled
# multc3.c differently), and a module must link the same bytes on both. The flags are wasi-sdk 34's
# (cmake/wasi-sdk-sysroot.cmake), and the sources sit where wasi-sdk's own build had them (/src/src/llvm-project,
# in the abort messages of __absvsi2 and the like), so the code matches the x86_64 tarball's apart from local
# symbol names in a few objects.
ARG LLVM=895aa2c896ada719451be2e3673c83da8ddf1141
RUN set -eu; git init -q /llvm && cd /llvm \
    && git fetch -q --depth 1 --filter=blob:none https://github.com/llvm/llvm-project "${LLVM}" \
    && git sparse-checkout set compiler-rt cmake llvm/cmake && git checkout -q FETCH_HEAD \
    && test "$(git rev-parse HEAD)" = "${LLVM}" \
    && cmake -S compiler-rt -B /crt-build -G Ninja -DCMAKE_SYSTEM_NAME=WASI -DCMAKE_SYSTEM_VERSION=1 \
         -DCMAKE_SYSTEM_PROCESSOR=wasm32 -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_AR=/opt/wasi-sdk/bin/llvm-ar \
         -DCMAKE_C_COMPILER=/opt/wasi-sdk/bin/clang -DCMAKE_CXX_COMPILER=/opt/wasi-sdk/bin/clang++ \
         -DCMAKE_C_COMPILER_WORKS=ON -DCMAKE_CXX_COMPILER_WORKS=ON \
         -DCMAKE_C_LINKER_DEPFILE_SUPPORTED=OFF -DCMAKE_CXX_LINKER_DEPFILE_SUPPORTED=OFF \
         -DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON -DCOMPILER_RT_BAREMETAL_BUILD=ON -DCOMPILER_RT_INCLUDE_TESTS=OFF \
         -DCOMPILER_RT_HAS_FPIC_FLAG=OFF -DCOMPILER_RT_DEFAULT_TARGET_ONLY=ON -DCOMPILER_RT_BUILD_SANITIZERS=OFF \
         -DCOMPILER_RT_BUILD_XRAY=OFF -DCOMPILER_RT_BUILD_LIBFUZZER=OFF -DCOMPILER_RT_BUILD_PROFILE=OFF \
         -DCOMPILER_RT_BUILD_CTX_PROFILE=OFF -DCOMPILER_RT_BUILD_MEMPROF=OFF -DCOMPILER_RT_BUILD_ORC=OFF \
         -DCOMPILER_RT_BUILD_GWP_ASAN=OFF -DCMAKE_C_COMPILER_TARGET=wasm32-wasip1 \
         "-DCMAKE_C_FLAGS=-mcpu=lime1 -ffile-prefix-map=/llvm=/src/src/llvm-project" "-DCMAKE_ASM_FLAGS=-mcpu=lime1" \
         -DCMAKE_SYSROOT=/opt/wasi-sdk/share/wasi-sysroot -DCMAKE_INSTALL_PREFIX=/opt/compiler-rt \
    && cmake --build /crt-build && cmake --install /crt-build \
    && test -f /opt/compiler-rt/lib/wasm32-unknown-wasip1/libclang_rt.builtins.a \
    && cd / && rm -rf /llvm /crt-build
# The optional toolkits (pb#392), each at its release's commit (TOOLKITS: "<name>=<commit> ...", a toolkit after those
# it needs), built into the SDK as WebAssembly static libraries with their dependencies (OSQP, OpenCV's core, imgproc and
# imgcodecs, NLopt, each pinned by sha256 in simplicial's scripts/build_wasm_deps.sh): /opt/paperboat/engine/toolkits/<name>,
# with its web part beside it, web-dist/ (paperboat#452), which `module build` puts in the paperboat home for the page.
ARG TOOLKITS
RUN set -eu; test -n "${SIMPLICIAL}"; test -n "${TOOLKITS}"; git init -q /src && cd /src \
    && git fetch -q --depth 1 https://github.com/paperboatlab/simplicial "${SIMPLICIAL}" \
    && git checkout -q FETCH_HEAD && test "$(git rev-parse HEAD)" = "${SIMPLICIAL}" \
    && JOBS=${JOBS:-$(nproc)} scripts/build_wasm_sdk.sh /opt/paperboat/engine \
    && JOBS=${JOBS:-$(nproc)} scripts/build_wasm_deps.sh /opt/paperboat/engine osqp opencv nlopt \
    && dirs="" && for t in ${TOOLKITS}; do \
         name=${t%%=*} commit=${t#*=}; git init -q "/toolkits/$name" \
         && git -C "/toolkits/$name" fetch -q --depth 1 "https://github.com/paperboatlab/simplicial-toolkit-$name" "$commit" \
         && git -C "/toolkits/$name" checkout -q FETCH_HEAD && test "$(git -C "/toolkits/$name" rev-parse HEAD)" = "$commit" \
         && dirs="$dirs /toolkits/$name/engine/toolkit/$name" || exit 1; \
       done \
    && ESBUILD=/opt/tools/bin/esbuild JOBS=${JOBS:-$(nproc)} scripts/build_wasm_toolkits.sh /opt/paperboat/engine $dirs \
    && cd / && rm -rf /src /toolkits

# The tools for the image's own architecture
FROM ${BASE} AS tools
ARG TARGETARCH
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl xz-utils unzip \
    && rm -rf /var/lib/apt/lists/*
COPY images/wasm-build-tools.sh /usr/local/bin/
RUN wasm-build-tools.sh "$TARGETARCH"

FROM ${BASE}
ARG BASE
ARG VERSION
ARG REVISION=dev
ARG SIMPLICIAL
ARG TOOLKITS
ARG SOURCE=https://github.com/paperboatlab/paperboat
ARG COMMIT=unknown
COPY --from=tools /opt/wasi-sdk /opt/wasi-sdk
COPY --from=engine /opt/compiler-rt/lib/wasm32-unknown-wasip1/libclang_rt.builtins.a /opt/wasi-sdk/lib/clang/23/lib/wasm32-unknown-wasip1/
COPY --from=tools /opt/cmake /opt/cmake
COPY --from=tools /opt/tools/bin/ninja /usr/local/bin/ninja
COPY --from=engine /opt/paperboat/engine /opt/paperboat/engine
COPY runtimes/wasm-build/lib/ /opt/pb/
ENV PATH=/opt/cmake/bin:$PATH \
    WASI_SDK_PREFIX=/opt/wasi-sdk \
    PAPERBOAT_SDK=/opt/paperboat/engine \
    PAPERBOAT_BUILD_IMAGE=paperboat-runtime-wasm-build:${VERSION}-r${REVISION}
# paperboat/sdk.hpp precompiled for a station's module build: made here, in the published stage, so that the headers and
# the compiler it records are the ones a lease compiles with
RUN sh /opt/paperboat/engine/lib/cmake/Paperboat/station_module/make_pch.sh /opt/paperboat/engine
LABEL org.opencontainers.image.title="paperboat-runtime-wasm-build" \
      org.opencontainers.image.version="${VERSION}-r${REVISION}" \
      org.opencontainers.image.source="${SOURCE}" \
      org.opencontainers.image.revision="${COMMIT}" \
      org.opencontainers.image.base.name="${BASE}" \
      org.opencontainers.image.licenses="GPL-3.0-only" \
      io.paperboat.protocol="paperboat-runtime/0" \
      io.paperboat.runtime="wasm-build" \
      io.paperboat.engine="${SIMPLICIAL}" \
      io.paperboat.toolkits="${TOOLKITS}"
