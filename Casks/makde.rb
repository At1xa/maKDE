cask "makde" do
  version "27.2.1v1"
  sha256 "e8ea5458116d33671b8cd5b92931dc4c99a11194d2a8ccaba75b0f559641c450"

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
