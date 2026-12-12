#!/usr/bin/env bash
# macOS (Apple Silicon arm64 / Intel x86_64) .app / .dmg 构建脚本
# 用法: ./build_macos.sh [arm64|x86_64]（默认按当前宿主机架构自动识别）
set -euo pipefail

RAW_ARCH="${1:-$(uname -m)}"
case "${RAW_ARCH}" in
    arm64|aarch64) TARGET_ARCH="arm64" ;;
    x86_64|amd64|intel) TARGET_ARCH="x86_64" ;;
    *)
        echo "错误: 不支持的 macOS 架构 '${RAW_ARCH}'，请传 arm64 或 x86_64。" >&2
        exit 1
        ;;
esac

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(dirname "${SCRIPT_DIR}")"
BUILD_DIR="${SCRIPT_DIR}/build-macos-${TARGET_ARCH}"
DIST_DIR="${REPO_ROOT}/dist"

echo "=== Noda macOS (${TARGET_ARCH}) 构建脚本 ==="

if [[ "$(uname -s)" != "Darwin" ]]; then
    echo "错误: 此脚本必须在 macOS 上运行。" >&2
    exit 1
fi

for tool in cmake; do
    if ! command -v "${tool}" &> /dev/null; then
        echo "错误: 未找到 ${tool}，请先安装（例如 brew install cmake）。" >&2
        exit 1
    fi
done

mkdir -p "${BUILD_DIR}" "${DIST_DIR}"

# 利用现有 PNG 图标生成 macOS .icns（macOS 原生自带 iconutil）
ICONS_DIR="${SCRIPT_DIR}/resources/icons"
ICONSET_DIR="${BUILD_DIR}/noda.iconset"
if [[ -f "${ICONS_DIR}/app_256.png" ]] && command -v iconutil &> /dev/null; then
    rm -rf "${ICONSET_DIR}"
    mkdir -p "${ICONSET_DIR}"
    cp "${ICONS_DIR}/app_16.png"  "${ICONSET_DIR}/icon_16x16.png"
    cp "${ICONS_DIR}/app_32.png"  "${ICONSET_DIR}/icon_16x16@2x.png"
    cp "${ICONS_DIR}/app_32.png"  "${ICONSET_DIR}/icon_32x32.png"
    cp "${ICONS_DIR}/app_64.png"  "${ICONSET_DIR}/icon_32x32@2x.png"
    cp "${ICONS_DIR}/app_128.png" "${ICONSET_DIR}/icon_128x128.png"
    cp "${ICONS_DIR}/app_256.png" "${ICONSET_DIR}/icon_128x128@2x.png"
    cp "${ICONS_DIR}/app_256.png" "${ICONSET_DIR}/icon_256x256.png"
    if [[ -f "${ICONS_DIR}/hicolor/512x512/apps/noda.png" ]]; then
        cp "${ICONS_DIR}/hicolor/512x512/apps/noda.png" "${ICONSET_DIR}/icon_256x256@2x.png"
        cp "${ICONS_DIR}/hicolor/512x512/apps/noda.png" "${ICONSET_DIR}/icon_512x512.png"
    fi
    if [[ -f "${ICONS_DIR}/app_master_1024.png" ]]; then
        cp "${ICONS_DIR}/app_master_1024.png" "${ICONSET_DIR}/icon_512x512@2x.png"
    fi
    iconutil -c icns "${ICONSET_DIR}" -o "${BUILD_DIR}/noda.icns"
fi

CMAKE_EXTRA_ARGS=()
if [[ -n "${Qt6_DIR:-}" ]]; then
    CMAKE_EXTRA_ARGS+=("-DQt6_DIR=${Qt6_DIR}")
fi
if [[ -n "${CMAKE_PREFIX_PATH:-}" ]]; then
    CMAKE_EXTRA_ARGS+=("-DCMAKE_PREFIX_PATH=${CMAKE_PREFIX_PATH}")
fi

echo ">>> 配置 CMake (${TARGET_ARCH})..."
cmake -S "${SCRIPT_DIR}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="${TARGET_ARCH}" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-12.0}" \
    ${CMAKE_EXTRA_ARGS[@]+"${CMAKE_EXTRA_ARGS[@]}"}

NCPU="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
echo ">>> 编译 Noda.app (${NCPU} 线程)..."
cmake --build "${BUILD_DIR}" --target noda -- -j"${NCPU}"

APP_BUNDLE="${BUILD_DIR}/Noda.app"
if [[ ! -d "${APP_BUNDLE}" ]]; then
    echo "错误: 未生成 ${APP_BUNDLE}" >&2
    exit 1
fi

# 打包 Qt 运行时动态库与插件
MACDEPLOYQT_BIN="$(command -v macdeployqt || command -v macdeployqt6 || true)"
if [[ -z "${MACDEPLOYQT_BIN}" && -n "${Qt6_DIR:-}" ]]; then
    CANDIDATE="$(dirname "$(dirname "$(dirname "${Qt6_DIR}")")")/bin/macdeployqt"
    [[ -x "${CANDIDATE}" ]] && MACDEPLOYQT_BIN="${CANDIDATE}"
fi

if [[ -n "${MACDEPLOYQT_BIN}" ]]; then
    echo ">>> 运行 ${MACDEPLOYQT_BIN} 打包 Qt 运行时..."
    "${MACDEPLOYQT_BIN}" "${APP_BUNDLE}" -always-overwrite
else
    echo "警告: 未找到 macdeployqt，.app 将依赖本机 Qt 环境。" >&2
fi

# 提取版本号并生成 .dmg（优先从已配置的 CMakeCache.txt 读取 CMAKE_PROJECT_VERSION，避免误匹配 cmake_minimum_required(VERSION ...)）
VERSION=""
if [[ -f "${BUILD_DIR}/CMakeCache.txt" ]]; then
    VERSION="$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "${BUILD_DIR}/CMakeCache.txt" | head -n1)"
fi
if [[ -z "${VERSION}" ]]; then
    VERSION="$(awk '/^project\(Noda/{in_proj=1} in_proj && /VERSION[[:space:]]+[0-9]/{for(i=1;i<=NF;i++) if($i=="VERSION"){print $(i+1); exit}} in_proj && /\)/{in_proj=0}' "${SCRIPT_DIR}/CMakeLists.txt")"
fi
VERSION="${VERSION:-1.0.30}"
DMG_PATH="${DIST_DIR}/Noda-${VERSION}-macos-${TARGET_ARCH}.dmg"
rm -f "${DMG_PATH}"

if command -v hdiutil &> /dev/null; then
    DMG_STAGE="${BUILD_DIR}/dmg-stage"
    rm -rf "${DMG_STAGE}"
    mkdir -p "${DMG_STAGE}"
    cp -R "${APP_BUNDLE}" "${DMG_STAGE}/"
    ln -s /Applications "${DMG_STAGE}/Applications"
    echo ">>> 生成 DMG: ${DMG_PATH}..."
    hdiutil create -volname "Noda ${VERSION}" -srcfolder "${DMG_STAGE}" -ov -format UDZO "${DMG_PATH}"
fi

echo "=== 构建完成 ==="
echo "App: ${APP_BUNDLE}"
[[ -f "${DMG_PATH}" ]] && echo "DMG: ${DMG_PATH}"
