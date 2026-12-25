{
  description = "Kodi 21.3 + FFmpeg v4l2-request : hwaccel stateless V4L2 pour sunxi H616/H618";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/cd4ea8d57de16f4810bc5f14207bac45fbf19f67";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "aarch64-linux"
        "x86_64-linux"
      ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f (pkgsFor system));

      # Les optimisations de l'arbre kodi (overlays/v4l2-request.nix) sont
      # appliquées à la source : toutes les dépendances en bénéficient
      # (libdecor, cwiid, mesa-demos), pas seulement le paquet kodi.
      pkgsFor =
        system:
        import nixpkgs {
          inherit system;
          overlays = [ self.overlays.default ];
        };

      # Instance nixpkgs réservée à `kodi-22-spike` : overlay local qui
      # remplace UNIQUEMENT `swig` par 4.5.1 (xbmc/interfaces/swig/CMakeLists.txt:8
      # exige >= 4.5.0, le pin partagé cd4ea8d5 fournit 4.4.1). La recette est
      # importée de nixpkgs c8885d2a sans basculer le flake sur 26.11 : le pin
      # global, les paquets livrés 21.3 / FFmpeg 6.1.6 et le cache restent
      # inchangés. `-DENABLE_INTERNAL_SWIG=ON` déclencherait un téléchargement
      # réseau (FindSWIG.cmake:39-64), interdit en sandbox Nix.
      kodi22PkgsFor =
        system:
        import nixpkgs {
          inherit system;
          overlays = [
            self.overlays.default
            (final: prev: {
              swig = final.callPackage ./pkgs/spike-kodi22/swig-4.5.1.nix { };
              # SWIG 4.5.1 a retire la macro interne `%new_copy_array`
              # (typemaps/swigmacros.swg:47) encore utilisee par
              # libapparmor 4.1.7 `swig/SWIG/libapparmor.i:146` pour les
              # bindings Perl/Python : `error: expected expression before '%' token`.
              # `%new_array` + memcpy preserve l'allocation liberee par
              # `%delete_array` du typemap freearg. Override local au spike.
              libapparmor = (prev.libapparmor.override { swig = final.swig; }).overrideAttrs (old: {
                postPatch = (old.postPatch or "") + ''
                  substituteInPlace swig/SWIG/libapparmor.i \
                    --replace-fail '$1 = %new_copy_array(con_ptr, con_len+1, char);' \
                      '$1 = (char *)memcpy(%new_array(con_len+1, char), con_ptr, con_len+1);'
                '';
              });
            })
          ];
        };

      # Paquets système élagués (pipewire, wlroots, v4l-utils, ffmpeg-headless)
      # — même instance que celle de l'image kiosque.
      kioskFor =
        system:
        import nixpkgs {
          inherit system;
          overlays = [
            self.overlays.default
            self.overlays.kiosk
          ];
        };

      mkPackages =
        pkgs:
        let
          ffmpeg = mkFFmpeg pkgs;
        in
        {
          ffmpeg-v4l2request = ffmpeg;
          kodi = pkgs.callPackage ./pkgs/kodi {
            ffmpeg-v4l2request = ffmpeg;
          };
          # Même Kodi, mêmes patches, fenêtrage Wayland : c'est le paquet à
          # consommer si l'on remet un compositeur devant le lecteur (voir
          # docs/fenetrage-kodi-gbm.md).
          kodi-wayland = pkgs.callPackage ./pkgs/kodi {
            ffmpeg-v4l2request = ffmpeg;
            windowing = "wayland";
          };
        };

      # Élagage des encodeurs : jamais utilisés en lecture (x265 ~24 Mo, x264,
      # libvpx, libaom, svt-av1 ~45 Mo au total). Le décodage reste intact,
      # AV1 compris (dav1d).
      mkFFmpeg =
        pkgs:
        pkgs.callPackage ./pkgs/ffmpeg-v4l2request {
          ffmpeg_6 = pkgs.ffmpeg_6.override {
            withX264 = false;
            withX265 = false;
            withVpx = false;
            withAom = false;
            withSvtav1 = false;
            withRav1e = false;
            # ffplay et la sortie SDL n'ont aucun usage dans une image kiosque.
            # Les laisser tire sdl2-compat → sdl3 → zenity → libadwaita → GTK4 :
            # c'est l'essentiel des 1,1 Gio de fermeture mesurés en CI pour un
            # lecteur qui n'existe pas.
            withSdl2 = false;
            buildFfplay = false;
          };
        };
    in
    {
      packages = nixpkgs.lib.genAttrs systems (
        system:
        let
          base = mkPackages (pkgsFor system);
        in
        base
        // {
          # Variante liée aux paquets *système* élagués. C'est elle que
          # l'image kiosque consomme : kodi partage alors sa pipewire avec le
          # système au lieu d'en embarquer une seconde copie (674 Mio de
          # fermeture, dont 149 Mio uniques à la variante non élaguée).
          kodi-kiosk = (mkPackages (kioskFor system)).kodi;
          # Variante élaguée de ffmpeg-headless, identique à celle que
          # l'image kiosque construit via kioskFor. Sans attribut explicite,
          # la CI la compile mais ne la pousse pas : le pin de la cible H96
          # laissait `hyh1lk7...` absent du cache.
          ffmpeg-headless-kiosk = (kioskFor system).ffmpeg-headless;
          # Même variante pour un kiosque à compositeur : ce que l'image
          # consommerait si l'on rebasculait sur cage.
          kodi-kiosk-wayland = (mkPackages (kioskFor system)).kodi-wayland;
          kodi-wayland = base.kodi-wayland;
          default = base.kodi;

          # Amorce de port Kodi 22 + FFmpeg 9.0.2 (branche spike, NON PROMUE).
          # Les paquets livres ci-dessus restent sur 21.3 / FFmpeg 6.1.6.
          # ffmpeg-9-spike est la base nue (sans serie v4l2-request) ;
          # ffmpeg-9-v4l2request-spike porte la serie 0001-0010 rebasee et
          # adaptée aux internes 9.0, avec T0-T22 et le gate hwconfig.
          # kodi-22-spike n'integre que les 7 patchs verifies applicables sur
          # 22.0rc2-Piers. Voir docs/kodi22-ffmpeg9-rebase-notes.md.
          ffmpeg-9-spike = (pkgsFor system).callPackage ./pkgs/spike-kodi22/ffmpeg9.nix { };
          ffmpeg-9-v4l2request-spike =
            (pkgsFor system).callPackage ./pkgs/spike-kodi22/ffmpeg9-v4l2request.nix
              { };
          kodi-22-spike = (kodi22PkgsFor system).callPackage ./pkgs/spike-kodi22 {
            ffmpeg = self.packages.${system}.ffmpeg-9-v4l2request-spike;
          };
        }
      );

      # Contrat hwaccel : h264 et hevc exposent DRM_PRIME / HW_DEVICE_CTX /
      # device_type DRM. C'est ce que FindHWConfig() de Kodi 21.3 exige.
      #
      # `kiosk-closure` n'est pas un test : c'est un prétexte pour que la CI
      # construise les paquets *système* élagués (mesa, pipewire,
      # wireplumber, v4l-utils, ffmpeg-headless). Sans lui, la CI ne voit
      # jamais ces dérivations, le cache ne les contient pas, et l'assemblage
      # d'image les recompile sous émulation — 1 h 30 pour un mesa.
      #
      # `cage` et `wlroots` en sont sortis avec le passage du kiosque en GBM
      # direct (docs/fenetrage-kodi-gbm.md) : aucune fermeture d'image ne les
      # contient plus, les y laisser n'entretenait qu'un cache pour une
      # architecture abandonnée.
      checks = nixpkgs.lib.genAttrs systems (
        system:
        let
          kiosk = kioskFor system;
          pkgs = pkgsFor system;
        in
        {
          hwconfig = self.packages.${system}.ffmpeg-v4l2request.passthru.tests.hwconfigTest;

          # Harnais synthétique T0–T22 : erreurs V4L2 (EPERM/ENOMEM/buffer_error/
          # STREAMON/STREAMOFF) injectées sur le v4l2_request.c patché.
          v4l2-errors = self.packages.${system}.ffmpeg-v4l2request.passthru.tests.v4l2RequestErrors;

          # Le chemin AFBC a déjà été compilé hors du binaire sans que rien ne
          # le signale : les fourcc `AS01`/`AS12` viennent d'un uapi que les
          # linux-headers de nixpkgs ne définissent pas, et les entrées de la
          # table de capture étaient sous `#if defined(...)`. Un build vert ne
          # prouve donc rien ici — on relit la bibliothèque produite. Depuis
          # 0005, le hwdevice DRM lit la clé `afbc_mode` du dictionnaire
          # d'av_hwdevice_ctx_create() : sans elle dans libavutil, Kodi publie
          # un mode que personne ne lit et l'AFBC n'est jamais choisi.
          afbc-fourcc =
            pkgs.runCommand "check-ffmpeg-afbc-fourcc"
              {
                so = pkgs.lib.getLib self.packages.${system}.ffmpeg-v4l2request;
              }
              ''
                found=0
                for f in $so/lib/libavcodec.so.*; do
                  [ -f "$f" ] || continue
                  found=1
                  for cc in AS01 AS12; do
                    if ! grep -aq "$cc" "$f"; then
                      echo "fourcc $cc absent de $f : le chemin AFBC est compilé hors du binaire" >&2
                      exit 1
                    fi
                  done
                done
                if [ "$found" = 0 ]; then
                  echo "aucune libavcodec.so.* dans $so/lib" >&2
                  exit 1
                fi
                found=0
                for f in $so/lib/libavutil.so.*; do
                  [ -f "$f" ] || continue
                  found=1
                  if ! grep -aq "afbc_mode" "$f"; then
                    echo "afbc_mode absent de $f : le hwdevice DRM ne lit pas l'option" >&2
                    exit 1
                  fi
                done
                if [ "$found" = 0 ]; then
                  echo "aucune libavutil.so.* dans $so/lib" >&2
                  exit 1
                fi
                touch $out
              '';

          # Transport de l'option vérifié par exécution, pas par grep :
          # av_hwdevice_ctx_create() doit recopier `afbc_mode` dans
          # AVDRMDeviceContext, sinon Kodi 0013 publie un mode que le hwaccel
          # ne relit jamais. device=NULL : drm_device_create() retourne avant
          # d'ouvrir /dev/dri, donc le test tourne sans matériel, en x86_64
          # comme en aarch64.
          afbc-hwdevice-opt =
            let
              ffmpeg = self.packages.${system}.ffmpeg-v4l2request;
            in
            pkgs.runCommand "check-ffmpeg-afbc-hwdevice-opt"
              {
                nativeBuildInputs = [ pkgs.pkg-config ];
                buildInputs = [ (pkgs.lib.getDev ffmpeg) ];
              }
              ''
                ${pkgs.stdenv.cc}/bin/cc -Wall -Wextra -Werror -O2 \
                  ${./pkgs/ffmpeg-v4l2request/test-afbc-hwdevice.c} -o check \
                  $(pkg-config --cflags --libs libavutil)
                LD_LIBRARY_PATH=${pkgs.lib.getLib ffmpeg}/lib ./check | tee $out
              '';

          # Selection/geometrie AFBC : test PUR de la boucle d'enumeration et
          # du crop, sans /dev/dri. P010 enumere avant AS01 ne doit jamais
          # faire choisir P010 (defaut K2b) ; un VOD 3840x1606 dans un tampon
          # 3840x2160 doit rester en AFBC, donner crop_bottom=554, et refuser
          # une largeur ou une hauteur qui debordent du mode.
          afbc-selection =
            let
              ffmpeg = self.packages.${system}.ffmpeg-v4l2request;
            in
            pkgs.runCommand "check-ffmpeg-afbc-selection"
              {
                nativeBuildInputs = [ pkgs.pkg-config ];
                buildInputs = [
                  (pkgs.lib.getDev ffmpeg)
                  pkgs.libdrm
                ];
              }
              ''
                ${pkgs.stdenv.cc}/bin/cc -Wall -Wextra -Werror -O2 \
                  ${./pkgs/ffmpeg-v4l2request/test-afbc-selection.c} -o check \
                  -I${pkgs.lib.getDev ffmpeg}/include -I${pkgs.libdrm.dev}/include \
                  $(pkg-config --cflags --libs libavutil)
                ./check | tee $out
              '';

          # Gates du port FFmpeg 9.0.2 + serie v4l2-request (spike, NON PROMU).
          # Les memes tests que la ligne 6.1.6, executes sur le paquet 9.0.2 :
          # T0-T22, contrat hwconfig, fourcc AFBC, transport afbc_mode et
          # selection/geometrie AFBC (VOD 3840x1606 dans 3840x2160).
          ffmpeg9-hwconfig = self.packages.${system}.ffmpeg-9-v4l2request-spike.passthru.tests.hwconfigTest;
          ffmpeg9-v4l2-errors =
            self.packages.${system}.ffmpeg-9-v4l2request-spike.passthru.tests.v4l2RequestErrors;
          ffmpeg9-afbc-fourcc =
            let
              ffmpeg9 = self.packages.${system}.ffmpeg-9-v4l2request-spike;
            in
            pkgs.runCommand "check-ffmpeg9-afbc-fourcc"
              {
                so = pkgs.lib.getLib ffmpeg9;
              }
              ''
                found=0
                for f in $so/lib/libavcodec.so.*; do
                  [ -f "$f" ] || continue
                  found=1
                  for cc in AS01 AS12; do
                    grep -aq "$cc" "$f" || { echo "fourcc $cc absent de $f" >&2; exit 1; }
                  done
                done
                [ "$found" = 1 ] || { echo "aucune libavcodec.so.*" >&2; exit 1; }
                found=0
                for f in $so/lib/libavutil.so.*; do
                  [ -f "$f" ] || continue
                  found=1
                  grep -aq "afbc_mode" "$f" || { echo "afbc_mode absent de $f" >&2; exit 1; }
                done
                [ "$found" = 1 ] || { echo "aucune libavutil.so.*" >&2; exit 1; }
                touch $out
              '';
          ffmpeg9-afbc-hwdevice-opt =
            let
              ffmpeg9 = self.packages.${system}.ffmpeg-9-v4l2request-spike;
            in
            pkgs.runCommand "check-ffmpeg9-afbc-hwdevice-opt"
              {
                nativeBuildInputs = [ pkgs.pkg-config ];
                buildInputs = [ (pkgs.lib.getDev ffmpeg9) ];
              }
              ''
                ${pkgs.stdenv.cc}/bin/cc -Wall -Wextra -Werror -O2 \
                  ${./pkgs/ffmpeg-v4l2request/test-afbc-hwdevice.c} -o check \
                  $(pkg-config --cflags --libs libavutil)
                LD_LIBRARY_PATH=${pkgs.lib.getLib ffmpeg9}/lib ./check | tee $out
              '';
          ffmpeg9-afbc-selection =
            let
              ffmpeg9 = self.packages.${system}.ffmpeg-9-v4l2request-spike;
            in
            pkgs.runCommand "check-ffmpeg9-afbc-selection"
              {
                nativeBuildInputs = [ pkgs.pkg-config ];
                buildInputs = [
                  (pkgs.lib.getDev ffmpeg9)
                  pkgs.libdrm
                ];
              }
              ''
                ${pkgs.stdenv.cc}/bin/cc -Wall -Wextra -Werror -O2 \
                  ${./pkgs/ffmpeg-v4l2request/test-afbc-selection.c} -o check \
                  -I${pkgs.lib.getDev ffmpeg9}/include -I${pkgs.libdrm.dev}/include \
                  $(pkg-config --cflags --libs libavutil)
                ./check | tee $out
              '';
          kiosk-closure = kiosk.buildEnv {
            name = "kiosk-closure";
            paths = with kiosk; [
              mesa
              pipewire
              wireplumber
              v4l-utils
              ffmpeg-headless
            ];
          };

          # Les variantes Wayland ne sont pas compilées par la CI (elles
          # doubleraient le build de Kodi), mais leur évaluation est vérifiée :
          # une variante de repli qui n'évalue plus ne se découvrirait qu'au
          # moment précis où l'on en a besoin.
          kodi-wayland-eval = pkgs.runCommand "check-kodi-wayland-eval" { } ''
            echo ${self.packages.${system}.kodi-wayland.drvPath} > $out
            echo ${self.packages.${system}.kodi-kiosk-wayland.drvPath} >> $out
          '';

          # Formatage : `nix flake check` devient le seul gate à retenir.
          # `self` plutôt que `./.` pour que le chemin soit celui du dépôt
          # évalué, pas du répertoire courant.
          formatting = pkgs.runCommand "check-nixfmt" { nativeBuildInputs = [ pkgs.nixfmt ]; } ''
            nixfmt --check ${self}/flake.nix ${self}/overlays/*.nix ${self}/pkgs/*/default.nix \
              ${self}/pkgs/spike-kodi22/swig-4.5.1.nix
            touch $out
          '';
        }
      );

      # Réutilisable par un flake NixOS : mêmes paquets, mêmes optimisations,
      # sans dupliquer les définitions.
      overlays.default = import ./overlays/v4l2-request.nix;

      # Niveau 2, opt-in : élagage des paquets *système* du profil kiosque
      # (pipewire, wlroots, v4l-utils, ffmpeg-headless). Séparé parce que ça
      # change le comportement d'un système, pas seulement l'arbre de kodi.
      overlays.kiosk = import ./overlays/kiosk.nix;

      formatter = forAll (pkgs: pkgs.nixfmt);
    };
}
