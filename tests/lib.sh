# Shared helpers for the shell tests: source it, don't run it.

# make_app DIRECTORY NAME BUNDLE_ID BINARY [ENTITLEMENTS.plist]
# Builds DIRECTORY/NAME.app around a copy of BINARY, ad-hoc signed. Prints the
# path of the app's executable.
make_app() {
  local directory=$1 name=$2 identifier=$3 binary=$4 entitlements=${5:-}
  local app="$directory/$name.app" executable
  executable=$(basename "$binary")
  mkdir -p "$app/Contents/MacOS"
  cp "$binary" "$app/Contents/MacOS/$executable"
  cat >"$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>$identifier</string>
  <key>CFBundleName</key><string>$name</string>
  <key>CFBundleExecutable</key><string>$executable</string>
  <key>CFBundlePackageType</key><string>APPL</string>
</dict></plist>
PLIST
  if [[ -n $entitlements ]]; then
    codesign --force --sign - --options runtime --entitlements "$entitlements" "$app" >/dev/null 2>&1
  else
    codesign --force --sign - "$app" >/dev/null 2>&1
  fi
  echo "$app/Contents/MacOS/$executable"
}
