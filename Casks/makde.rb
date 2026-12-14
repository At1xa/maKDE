cask "makde" do
  version "27.2.1v1"
  sha256 "61288a37c1e3760b4a1e551b1dd661ae1710223f92841477e0bd118d36cd5557"

  url "https://github.com/At1xa/maKDE/releases/download/#{version}/makde-#{version}-macos-arm64e.tar.gz"
  name "maKDE"
  desc "KDE Plasma userspace for macOS"
  homepage "https://github.com/At1xa/maKDE"

  depends_on arch: :arm64
  depends_on formula: "librsvg"
  depends_on formula: "cairo"
  depends_on formula: "ffmpeg"

  binary "bin/mkd"
  manpage "share/man/man1/mkd.1"

  caveats <<~EOS
    Install with --no-quarantine if Gatekeeper blocks the ad-hoc signed binary:
      brew install --cask --no-quarantine At1xa/makde/makde

    maKDE injects into macOS system processes and requires SIP disabled,
    arm64e_preview_abi enabled, and Library Validation disabled.
    See https://github.com/At1xa/maKDE#system-setup for setup steps.

    On first run with no theme installed, `mkd` downloads the default Oxygen
    theme into ~/.local/share/makde/.
  EOS
end
