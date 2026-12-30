# Spike FFmpeg 9.0.2 + série v4l2-request (NON PROMU, paquet isole).
#
# Reproduit le rebase 3 voies de la série 0001-0010 livree sur 6.1.6
# (8a2e7dd) vers FFmpeg 9.0.2 : 2 conflits triviaux (configure, hwconfig.h)
# resolus en conservant les deux branches, puis adaptation des 6 fichiers
# nouveaux aux structures internes 9.0 (FFHWAccel.start_frame 4 arguments,
# hevc/hevcdec.h, HEVCFrame/SliceHeader, ProgressFrame, MPVPicture, AVFrame.flags,
# libavutil/mem.h). Les 5 hwaccels h264/hevc/mpeg2/vp8/vp9 restent lies sous
# le contrat HW_CONFIG_HWACCEL(1,0,0, DRM_PRIME, DRM, ...).
#
# Aucun paquet livre (ffmpeg-v4l2request, kodi) ni le pin HavenOS n'est touche.
# Voir docs/kodi22-ffmpeg9-rebase-notes.md.
{
  lib,
  stdenv,
  ffmpeg,
  fetchurl,
  pkg-config,
  runCommandLocal,
  udev,
  libdrm,
  linuxHeaders,
  python3,
}:
let
  src = fetchurl {
    url = "https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz";
    hash = "sha256-jDhQKD6yX6AmSCB4oEBR4L4XNHsJ74GghJvsFaluAC4=";
  };

  patched = ffmpeg.overrideAttrs (old: {
    version = "9.0.2";
    inherit src;
    # Les patchs 8.1.2 de nixpkgs ne s'appliquent pas sur 9.0.2 : serie rebasee
    # consolidee en un seul diff, verifie par `patch -p1 --dry-run --fuzz=0`.
    patches = [
      ./ffmpeg9-patches/0001-v4l2-request-ffmpeg-9.0.2.patch
      # Sondes AFBC-DIAG bornees (branche CI de diagnostic, non promue).
      ./ffmpeg9-patches/0002-diag-afbc-probes.patch
      # Correction ciblee : ne pas copier l'image HEVC AFBC dans la FIFO avant end_frame.
      ./ffmpeg9-patches/0003-hevc-v4l2request-defer-fifo-output.patch
      # Surface AFBC AS01 complete + marges transmises en metadonnees a Kodi.
      ./ffmpeg9-patches/0004-hevc-as01-geometry-metadata.patch
    ];
    # Deux options du configure de nixpkgs 8.1.2 ont disparu en 9.0.2
    # (`--disable-libcelt` annonce "Unknown option" par ./configure).
    configureFlags =
      builtins.filter (f: f != "--disable-libcelt" && f != "--disable-libshaderc") (
        old.configureFlags or [ ]
      )
      ++ [
        "--enable-v4l2-request"
        "--enable-libudev"
      ];
    buildInputs = (old.buildInputs or [ ]) ++ [
      udev
      libdrm
    ];
    # Les deux hunks `get_format()` de libavcodec/hevc/hevcdec.c (YUV420P et
    # YUV444P) doivent proposer AV_PIX_FMT_DRM_PRIME : sans eux,
    # HW_CONFIG_HWACCEL suffit a rendre le gate hwconfig vert alors que
    # DRM_PRIME n'est plus propose au decodage HEVC.
    postPatch = (old.postPatch or "") + ''
      n=$(grep -c '^[[:space:]]*\*fmt++ = AV_PIX_FMT_DRM_PRIME;$' libavcodec/hevc/hevcdec.c || true)
      if [ "$n" -ne 2 ]; then
        echo "attendu 2 *fmt++ = AV_PIX_FMT_DRM_PRIME dans libavcodec/hevc/hevcdec.c, trouve $n" >&2
        exit 1
      fi
    '';
  });

  hwconfigTest =
    runCommandLocal "ffmpeg9-v4l2request-hwconfig"
      {
        nativeBuildInputs = [ pkg-config ];
        buildInputs = [ patched ];
      }
      ''
        ${stdenv.cc}/bin/cc -Wall -Wextra -Werror -O2 \
          ${./test-hwconfig.c} -o check \
          $(pkg-config --cflags --libs libavcodec libavutil)
        ./check | tee "$out"
      '';

  # T0-T22 : memes marqueurs `slice_between` et meme template, sans assouplissement.
  v4l2RequestErrorsTest = stdenv.mkDerivation {
    pname = "ffmpeg9-v4l2request-errors-test";
    version = "0";
    inherit (patched) src patches;
    nativeBuildInputs = [
      python3
      linuxHeaders
    ];
    dontConfigure = true;
    buildPhase = ''
      runHook preBuild
      python3 ${../ffmpeg-v4l2request/tests/test-v4l2-request-errors.py} \
        --source libavcodec/v4l2_request.c \
        --template ${../ffmpeg-v4l2request/tests/test-v4l2-request-errors-template.c} \
        --cc ${stdenv.cc}/bin/cc \
        --linux-headers ${linuxHeaders}/include
      runHook postBuild
    '';
    installPhase = ''
      runHook preInstall
      touch "$out"
      runHook postInstall
    '';
  };
in
patched.overrideAttrs (old: {
  passthru = (old.passthru or { }) // {
    tests = (old.passthru.tests or { }) // {
      inherit hwconfigTest;
      v4l2RequestErrors = v4l2RequestErrorsTest;
    };
  };
})
