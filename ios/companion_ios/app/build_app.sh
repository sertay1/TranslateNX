#!/bin/sh
# Xcode projesi olmadan uygulamayı kurar (Mac gerekir):  sh app/build_app.sh iphoneos | iphonesimulator
# iphoneos sonucu build/TranslateNX_iPhone.ipa: imzasız, telefona yüklerken Sideloadly/AltStore imzalar.
set -eu
cd "$(dirname "$0")/.."
sdk=$1
min=17.4
# Hata ayıklama sürümü, Kotlin'in bildiği en yeni SDK'nın bütün işlevlerini ister ve eski Xcode'da bağlanmaz: hep release
case $sdk in
  iphoneos) target=arm64-apple-ios$min; platform=iPhoneOS; kotlin=iosArm64/releaseFramework; task=linkReleaseFrameworkIosArm64 ;;
  iphonesimulator) target=arm64-apple-ios$min-simulator; platform=iPhoneSimulator; kotlin=iosSimulatorArm64/releaseFramework; task=linkReleaseFrameworkIosSimulatorArm64 ;;
  *) echo "iphoneos ya da iphonesimulator" >&2; exit 2 ;;
esac
mkdir -p build

# Hata, GitHub'da derlemenin sayfasında tek bir not olarak görünsün
report() {
  printf '\n::error title=%s::' "$1"
  grep -vE '^[[:space:]]*$|^> Task|^Download' "$2" | grep -E -A14 -m6 "error:|^e: |Undefined symbols|went wrong" | head -70 | cut -c1-400 |
    awk '{gsub(/%/,"%25"); printf "%s%%0A",$0} END {print ""}'
}

# Swift bölümü, Kotlin bölümü bozuk olsa da denetlenir: Bridge'in yerine yalnızca bildirimleri konur
swift_check() {
  mkdir -p build/stub
  cat > build/stub/Bridge.swift <<'STUB'
import UIKit
@objc public protocol Reply { func send(lines: [String]?) }
@objc public protocol NativeTranslator {
    func languages() -> Int32
    func status(src: String, dst: String, reply: Reply)
    func translate(lines: [String], src: String, dst: String, reply: Reply)
    func install(src: String, dst: String, reply: Reply)
}
public class MainKt { public class func mainController(translator: NativeTranslator) -> UIViewController { UIViewController() } }
STUB
  xcrun -sdk "$sdk" swiftc -target "$target" -parse-as-library -module-name Bridge \
    -emit-module -emit-module-path build/stub/Bridge.swiftmodule build/stub/Bridge.swift &&
  xcrun -sdk "$sdk" swiftc -target "$target" -parse-as-library -module-name TranslateNX -typecheck -I build/stub app/TranslateNX.swift
}
bad=0
swift_check > build/swift.log 2>&1 || { bad=1; cat build/swift.log; report Swift build/swift.log; }
sh ./gradlew "$task" --console=plain > build/kotlin.log 2>&1 || { bad=1; cat build/kotlin.log; report Kotlin build/kotlin.log; }
[ $bad = 0 ] || exit 1

out=build/$sdk/Payload/TranslateNX.app
rm -rf "build/$sdk"
mkdir -p "$out"
xcrun -sdk "$sdk" swiftc -target "$target" -O -parse-as-library -module-name TranslateNX \
  -F "build/bin/$kotlin" -framework Bridge \
  -framework Foundation -framework UIKit -framework WebKit -framework Vision -framework CoreGraphics -framework ImageIO \
  -framework CoreFoundation -framework Security -lc++ \
  app/TranslateNX.swift -o "$out/TranslateNX" > build/link.log 2>&1 || { cat build/link.log; report "Son derleme" build/link.log; exit 1; }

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
