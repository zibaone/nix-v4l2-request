# Spike FFmpeg 9.0.2 — base nue, SANS série v4l2-request (NON VALIDÉ).
#
# `0001-v4l2-request-ffmpeg-6.1.6.patch` échoue sur 21 hunks de FFmpeg 9.0.2
# (17 rejetés + 4 ignorés) et `libavcodec/hevcdec.c` a disparu (→
# `libavcodec/hevc/hevcdec.c`) ; l'API `FFHWAccel.start_frame` est passée à
# 4 arguments. Tant que P0 n'est pas fait, on ne force aucun patch et on
# n'active pas `--enable-v4l2-request` (option inconnue du configure amont).
# Les patches 8.1.2 de nixpkgs sont écartés.
#
# Voir docs/kodi22-ffmpeg9-port-plan.md §3, §6, §8.
{
  fetchurl,
  ffmpeg,
}:
(ffmpeg.overrideAttrs (old: {
  version = "9.0.2";
  src = fetchurl {
    url = "https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz";
    hash = "sha256-jDhQKD6yX6AmSCB4oEBR4L4XNHsJ74GghJvsFaluAC4=";
  };
  # Deux options de nixpkgs 8.1.2 ont disparu du configure FFmpeg 9.0.2
  # (verifie par ./configure : --disable-libcelt, --disable-libshaderc).
  configureFlags = builtins.filter (
    f: f != "--disable-libcelt" && f != "--disable-libshaderc"
  ) old.configureFlags;
  patches = [ ];
}))
