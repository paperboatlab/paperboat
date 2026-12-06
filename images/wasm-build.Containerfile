# The build image (paperboat#300): wasi-sdk, CMake, Ninja and the engine's WebAssembly SDK, every download pinned
# by sha256 (images/wasm-build-tools.sh) and the engine by commit, so a station's module
# (runtimes/wasm-build/lib/build-module.sh) is the same bytes on every machine. The engine's SDK is WebAssembly, the
# same for every architecture: it is built once, on the build machine's own architecture, and copied into each.
# The image is the base, the tools for its architecture and the SDK: no host compiler, no git, no network need.
#
#   podman build --build-arg BASE=docker.io/library/debian@sha256:... --build-arg SIMPLICIAL=<commit> \
#                --build-arg VERSION=0.2.0-dev -f images/wasm-build.Containerfile -t paperboat-runtime-wasm-build:dev .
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
RUN set -eu; test -n "${SIMPLICIAL}"; git init -q /src && cd /src \
    && git fetch -q --depth 1 https://github.com/paperboatlab/simplicial "${SIMPLICIAL}" \
    && git checkout -q FETCH_HEAD && test "$(git rev-parse HEAD)" = "${SIMPLICIAL}" \
    && JOBS=${JOBS:-$(nproc)} scripts/build_wasm_sdk.sh /opt/paperboat/engine \
    && cd / && rm -rf /src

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
ARG SOURCE=https://github.com/paperboatlab/paperboat
ARG COMMIT=unknown
COPY --from=tools /opt/wasi-sdk /opt/wasi-sdk
COPY --from=tools /opt/cmake /opt/cmake
COPY --from=tools /opt/tools/bin/ninja /usr/local/bin/ninja
COPY --from=engine /opt/paperboat/engine /opt/paperboat/engine
COPY runtimes/wasm-build/lib/ /opt/pb/
ENV PATH=/opt/cmake/bin:$PATH \
    WASI_SDK_PREFIX=/opt/wasi-sdk \
    PAPERBOAT_SDK=/opt/paperboat/engine \
    PAPERBOAT_BUILD_IMAGE=paperboat-runtime-wasm-build:${VERSION}-r${REVISION}
LABEL org.opencontainers.image.title="paperboat-runtime-wasm-build" \
      org.opencontainers.image.version="${VERSION}-r${REVISION}" \
      org.opencontainers.image.source="${SOURCE}" \
      org.opencontainers.image.revision="${COMMIT}" \
      org.opencontainers.image.base.name="${BASE}" \
      org.opencontainers.image.licenses="GPL-3.0-only" \
      io.paperboat.protocol="paperboat-runtime/0" \
      io.paperboat.runtime="wasm-build" \
      io.paperboat.engine="${SIMPLICIAL}"
