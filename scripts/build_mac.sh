#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
SDK_DIR="$ROOT_DIR/third_party/ae_sdk"
SHARED_DIR="$ROOT_DIR/shared"
BUILD_DIR="$ROOT_DIR/build"
BUNDLE="$BUILD_DIR/GlassFX.plugin"
CONTENTS="$BUNDLE/Contents"
MACOS="$CONTENTS/MacOS"

rm -rf "$BUNDLE"
mkdir -p "$MACOS"

echo "Compiling GlassFX.plugin (arm64, C++17, -O3)..."
clang++ -std=c++17 -O3 -arch arm64 \
    -bundle \
    -fvisibility=hidden \
    -Wall -Wextra -Wno-unused-parameter -Wno-multichar -Wno-pragma-pack \
    -I"$ROOT_DIR/src" \
    -I"$SHARED_DIR" \
    -I"$SDK_DIR" \
    -I"$SDK_DIR/SP" \
    "$ROOT_DIR/src/GlassFXEngine.cpp" \
    "$ROOT_DIR/src/GlassFX.cpp" \
    -o "$MACOS/GlassFX"

cat > "$CONTENTS/Info.plist" << 'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleDevelopmentRegion</key>
	<string>English</string>
	<key>CFBundleDisplayName</key>
	<string>GlassFX</string>
	<key>CFBundleExecutable</key>
	<string>GlassFX</string>
	<key>CFBundleIdentifier</key>
	<string>com.glassfx.ae.plugin</string>
	<key>CFBundleInfoDictionaryVersion</key>
	<string>6.0</string>
	<key>CFBundleName</key>
	<string>GlassFX</string>
	<key>CFBundlePackageType</key>
	<string>eFKT</string>
	<key>CFBundleShortVersionString</key>
	<string>1.0.0</string>
	<key>CFBundleSignature</key>
	<string>FXTC</string>
	<key>CFBundleSupportedPlatforms</key>
	<array>
		<string>MacOSX</string>
	</array>
	<key>CFBundleVersion</key>
	<string>1.0.0</string>
	<key>LSMinimumSystemVersion</key>
	<string>14.0</string>
</dict>
</plist>
EOF

printf "eFKTFXTC" > "$CONTENTS/PkgInfo"

codesign --force --deep --sign - "$BUNDLE"
echo "Built successfully: $BUNDLE"
nm -gU "$MACOS/GlassFX"
