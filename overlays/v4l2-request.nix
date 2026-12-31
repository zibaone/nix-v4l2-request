# Optimisations reprises du profil HavenOS `kodi-standalone`.
#
# Niveau 1 — ne touchent QUE l'arbre de dépendances de kodi. Aucun service
# système, aucun paquet d'infrastructure : un utilisateur qui consomme
# `packages.kodi` obtient le même kodi, en plus léger.
#
# Ce qui n'est *pas* ici, volontairement (niveau 2, réservé au profil kiosque) :
#  - pipewire élagué (gstreamer, bluez5, libcamera) : c'est un service système,
#    le couper globalement retirerait l'audio Bluetooth à tout le monde ;
#  - wlroots sans XWayland : ne concerne que cage, absent de ce flake ;
#  - ffmpeg-headless : lié à pipewire, pas à kodi.
#
# Chaque entrée indique le gain mesuré dans le profil HavenOS.
#
# Il n'y a plus d'entrée `libavif` ni `python3Packages.pillow` : kodi 21.3 ne
# lie pas libavif (0 occurrence dans sa fermeture, ni aom). Les deux overrides
# ne servaient à rien et fuyaient par une chaîne de *documentation* :
#   libavif → gd → graphviz(-nox) → wayland → wayland-protocols
#           → mesa, vulkan-loader → ffmpeg-headless → pipewire
# soit neuf paquets d'infrastructure reconstruits (mesa en tête, 1 h 30 sous
# émulation) pour zéro octet gagné dans l'image. Mesure : sans eux, `pipewire`
# revient exactement au drv de nixpkgs (`71mvxq2s…` au lieu de `wxq58hhx…`).
#
# Corollaire : ne jamais surcharger un paquet feuille sous prétexte qu'il est
# « dans l'arbre de kodi » — vérifier d'abord qu'il y est vraiment.
final: prev:
let
  # Variante NixOS 26.11 (nixpkgs c8885d2a) : neutraliser les CTest qui
  # échouent/timeout sous qemu-user (sdl3 testprocess, 12 tests sdl2-compat,
  # ~1800 tests FFmpeg 9). Conditionnée à la version pour préserver la parité
  # exacte 26.05 (cd4ea8d5) et le cache de la lignée stable.
  isNixos2611 = prev.lib.versionAtLeast (prev.lib.trivial.release or "0") "26.11";
in
(
  {
    # outil de test OpenGL, tiré par kodi sans être utilisé à l'exécution.
    mesa-demos = prev.runCommand "mesa-demos-stub" { } ''
      mkdir -p $out/bin
      echo "mesa-demos retiré (nix-v4l2-request) — retirer l'overlay pour l'avoir" > $out/README
    '';

    # libdecor : décorations Wayland côté client. Le backend cairo suffit en
    # plein écran ; le plugin GTK est le seul à tirer gtk+3 (~42 Mo).
    libdecor = prev.libdecor.overrideAttrs (old: {
      mesonFlags = (old.mesonFlags or [ ]) ++ [ "-Dgtk=disabled" ];
    });
  }
  // prev.lib.optionalAttrs isNixos2611 {
    sdl3 = prev.sdl3.overrideAttrs (_: {
      doCheck = false;
    });
    sdl2-compat = prev.sdl2-compat.overrideAttrs (_: {
      doCheck = false;
    });
    ffmpeg = prev.ffmpeg.overrideAttrs (_: {
      doCheck = false;
    });
    # FFmpeg 9.0.2 attend l'API openapv 0.2.x (oapvm_create(cdesc)) ;
    # nixpkgs 26.11 est passé à openapv 1.1.2.0 (signature à 2 arguments)
    # et libavcodec/liboapvenc.c ne compile plus. Réépingler la version
    # compatible 0.2.1.3 (recette 26.05) pour la variante 26.11.
    openapv = prev.openapv.overrideAttrs (_: rec {
      version = "0.2.1.3";
      src = prev.fetchFromGitHub {
        owner = "AcademySoftwareFoundation";
        repo = "openapv";
        tag = "v${version}-fix";
        hash = "sha256-lc/x2dWh6T8c63siHB32ka+SPVYTTyaO4YrQ12EbGqw=";
      };
    });
  }
)
