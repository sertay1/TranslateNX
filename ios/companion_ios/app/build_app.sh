#!/bin/sh
# Xcode projesi olmadan uygulamayı kurar (Mac gerekir):  sh app/build_app.sh iphoneos | iphonesimulator
# iphoneos sonucu build/TranslateNX_iPhone.ipa: imzasız, telefona yüklerken Sideloadly/AltStore imzalar.
set -eu
cd "$(dirname "$0")/.."
sdk=$1
min=17.4
case $sdk in
  iphoneos) target=arm64-apple-ios$min; platform=iPhoneOS; kotlin=iosArm64/releaseFramework; task=linkReleaseFrameworkIosArm64 ;;
  iphonesimulator) target=arm64-apple-ios$min-simulator; platform=iPhoneSimulator; kotlin=iosSimulatorArm64/debugFramework; task=linkDebugFrameworkIosSimulatorArm64 ;;
  *) echo "iphoneos ya da iphonesimulator" >&2; exit 2 ;;
esac
sh ./gradlew "$task" --console=plain

out=build/$sdk/Payload/TranslateNX.app
rm -rf "build/$sdk"
mkdir -p "$out"
xcrun -sdk "$sdk" swiftc -target "$target" -O -parse-as-library -module-name TranslateNX \
  -F "build/bin/$kotlin" -framework Bridge \
  -framework Foundation -framework UIKit -framework WebKit -framework Vision -framework CoreGraphics -framework ImageIO \
  -framework CoreFoundation -framework Security -lc++ \
  app/TranslateNX.swift -o "$out/TranslateNX"

cp app/Info.plist "$out/Info.plist"
xcrun actool app/Assets.xcassets --compile "$out" --platform "$sdk" --minimum-deployment-target $min \
  --app-icon AppIcon --target-device iphone --target-device ipad --output-partial-info-plist "build/$sdk/icon.plist"
plist() { /usr/libexec/PlistBuddy -c "$1" "$out/Info.plist"; }
plist "Merge build/$sdk/icon.plist"
plist "Add :CFBundleSupportedPlatforms array"
plist "Add :CFBundleSupportedPlatforms:0 string $platform"
plist "Add :DTPlatformName string $sdk"
plist "Add :DTSDKName string $sdk$(xcrun -sdk "$sdk" --show-sdk-version)"
plutil -lint "$out/Info.plist"
printf 'APPL????' > "$out/PkgInfo"
cp -R app/i18n "$out/i18n"
cp -R ../companion_pc/ui/dist "$out/web"

if [ "$sdk" = iphoneos ]; then
  strip -x "$out/TranslateNX"
  rm -f build/TranslateNX_iPhone.ipa
  (cd "build/$sdk" && zip -qry ../TranslateNX_iPhone.ipa Payload)
  ls -lh build/TranslateNX_iPhone.ipa
else
  codesign --force -s - "$out"
fi
