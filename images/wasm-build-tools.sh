#!/bin/sh
# usage: wasm-build-tools.sh <amd64|arm64> : in images/wasm-build.Containerfile, download wasi-sdk 34, CMake 4.5.1,
# Ninja 1.13.2 and esbuild 0.25.12 for that architecture, check each against its pinned sha256, and unpack them to
# /opt/wasi-sdk, /opt/cmake, /opt/tools/bin/ninja and /opt/tools/bin/esbuild (the toolkits' web parts, paperboat#452:
# the bundler toolkit install uses, its own binary, no Node).
set -eu
case "$1" in
  amd64) sdk=x86_64 sdk_sha=b761e3a0721dbae9c09a0059e5fdb2bf917d1b4a8a7b430fb3b5aafb0984b2c4
         cm=x86_64 cm_sha=83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d
         nj=ninja-linux.zip nj_sha=5749cbc4e668273514150a80e387a957f933c6ed3f5f11e03fb30955e2bbead6
         eb=x64 eb_sha=f7efc127658a108dcda9d4210b01804ee8f5d6b3acbd6d63f20aa51d3b50bd5f ;;
  arm64) sdk=arm64 sdk_sha=f7e243dff54d60bcc576e94d6166b69f410f2500ae4a9ceef34315be10e77971
         cm=aarch64 cm_sha=3bec208f11ed96c173032eeaf97937c54dd246acefee22acd7794a6b4e70d536
         nj=ninja-linux-aarch64.zip nj_sha=fd2cacc8050a7f12a16a2e48f9e06fca5c14fc4c2bee2babb67b58be17a607fc
         eb=arm64 eb_sha=d5e01d210e026823d559e2b82554cdcdab6fd87c4a57b519b392ef183c1f87fd ;;
  *) echo "wasm-build-tools.sh: no pinned tools for $1" >&2; exit 1 ;;
esac
fetch() {  # <url> <sha256> <file>
  curl -sSfL --retry 3 -o "$3" "$1"
  echo "$2  $3" | sha256sum -c - >/dev/null || { echo "$1: sha256 differs from the pinned one" >&2; exit 1; }
}
tmp=$(mktemp -d)
cd "$tmp"
fetch "https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-34/wasi-sdk-34.0-$sdk-linux.tar.gz" "$sdk_sha" sdk.tar.gz
tar -xf sdk.tar.gz && mv "wasi-sdk-34.0-$sdk-linux" /opt/wasi-sdk
fetch "https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-linux-$cm.tar.gz" "$cm_sha" cmake.tar.gz
tar -xf cmake.tar.gz && mv "cmake-4.5.1-linux-$cm" /opt/cmake
fetch "https://github.com/ninja-build/ninja/releases/download/v1.13.2/$nj" "$nj_sha" ninja.zip
mkdir -p /opt/tools/bin && unzip -q ninja.zip -d /opt/tools/bin
fetch "https://registry.npmjs.org/@esbuild/linux-$eb/-/linux-$eb-0.25.12.tgz" "$eb_sha" esbuild.tgz
tar -xzf esbuild.tgz package/bin/esbuild && install -m 755 package/bin/esbuild /opt/tools/bin/esbuild
/opt/tools/bin/esbuild --version >/dev/null
cd / && rm -rf "$tmp"
