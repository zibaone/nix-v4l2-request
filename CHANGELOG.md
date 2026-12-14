# Changelog

Toutes les évolutions notables de `nix-v4l2-request` sont consignées ici.

Le format suit [Keep a Changelog](https://keepachangelog.com/fr/1.1.0/) et le
versionnage suit [SemVer](https://semver.org/lang/fr/).

Le contrat vérifié en CI porte sur la **construction** des paquets et sur le
contrat hwaccel (`avcodec_get_hw_config`) ; le décodage sur H618 réel n'est
toujours pas mesuré (voir le README, § État vérifié).

## [Unreleased]

### Added

- **Kodi + FFmpeg : choix AFBC par flux, règle 1:1 (0013 / 0005).** Le choix
  ne repose plus sur des variables d'environnement globales ni sur un seuil de
  largeur. `CDVDVideoCodecDRMPRIME::Open()` publie le mode du CRTC sur le
  hwdevice DRM du flux (`afbc_mode=WxH`, lu par `av_hwdevice_ctx_create()`)
  uniquement quand les dimensions du flux égalent ce mode ; FFmpeg recompare la
  taille **affichée** (`avctx->width/height`, SPS moins la conformance window)
  et ne prend l'AFBC 10 bits (`AS01`, fourcc DRM `YU10`) que dans ce cas, P010
  linéaire sinon. La garde 0010 reste le filet pour le 10 bits linéaire large.
  Le mode vient du CRTC (`GetVideoMode()`), pas de la taille de rendu de la
  GUI : mesuré le 2026-12-06, `GetWidth()` envoyait le 4K 10 bits en P010
  linéaire sans framebuffer, chaque commit échouait en `EBUSY` et la lecture
  s'arrêtait. Variables conservées pour les bancs CLI
  (`V4L2_REQUEST_AFBC_MODE`) et comme veto du seul repli par environnement
  (`V4L2_REQUEST_AFBC=0`). Voir `docs/afbc-h618.md` §7.
- **Kodi 21.3 : sélection de plan DRM sur (format, modificateur)** — backport
  de xbmc/xbmc#24431 « Dynamic Selection of DRM planes with GBM » (fusion
  `bf45dda5`, 2024-10-09), absent de tous les tags 21.x. `CDRMUtils` figeait
  le plan vidéo sur NV12 linéaire à l'initialisation ; un buffer AFBC (`AS01`
  + `DRM_FORMAT_MOD_ARM_AFBC`) était donc refusé par le rendu direct. Les deux
  commits de la PR sont repris (`0006`, `0007`), adaptés à C++17
  (`std::array` au lieu de `std::span`) et gardés par des `grep` de
  `postPatch`. Construit en x86_64 natif et en CI aarch64.
  **Mesuré sur la Zero 3** : lecture 4K50 Main10 en 8,6-9,0 s pour 8 s de
  contenu (400/400 images décodées, IRQ +400) contre 16,7-17,3 s en P010 ; mais
  **aucune image affichée** — aucun plan vidéo sur ce noyau (6 plans RGB,
  `LINEAR` seul) et EGL refuse le modificateur AFBC pour `YU10`. Voir
  `docs/afbc-kodi.md`.
- **Sortie AFBC (`AS01`) compilée dans FFmpeg, et mesurée sur la Zero 3.**
  Les deux entrées AFBC de `v4l2_request_capture_pixelformats[]` étaient sous
  `#if defined(V4L2_PIX_FMT_YUV420_{8,10}_AFBC_16X16_SPLIT)`, fourcc que les
  `linux-headers` de nixpkgs ne définissent pas : le chemin était compilé hors
  de `libavcodec.so` et le décodeur restait sur P010 linéaire. Les valeurs sont
  désormais définies localement avec l'encodage `v4l2_fourcc()` du noyau, et la
  sélection cherche l'AFBC dans l'énumération quand il est demandé (le driver
  liste P010 avant `AS01` pour du Main10). Mesuré : 4K50 HEVC Main10 passe de
  **20,5 à 62,2 img/s** (3 passes, IRQ `video-codec` +1200 chacune), format
  négocié `AS01` (surface 17,2 Mo contre 40,4 Mo en P010) ; H.264 1080p et 4K30
  inchangés (`NV12`, 99,7 / 31,6 img/s). Sélection **opt-in**
  (`V4L2_REQUEST_AFBC=1`) : Kodi 21.3 n'a pas d'import AFBC, donc le défaut ne
  change aucun chemin existant.
- `checks.<system>.afbc-fourcc` : relit `libavcodec.so` et exige `AS01`/`AS12`,
  et `afbc_mode` dans `libavcodec.so` et `libavutil.so`. Un build vert ne
  prouvait rien — c'est précisément ainsi que le chemin AFBC avait disparu sans
  bruit, et une option publiée mais non lue serait aussi silencieuse.
- `docs/afbc-h618.md` : verrou, correctif, preuve du format négocié
  (`pixelformat=` en log debug) et protocole de mesure IRQ. État : compilation
  vérifiée, **mesure carte non faite** (banc injoignable).

- `docs/domaine-alimentation-gpu.md` : le domaine d'alimentation du GPU
  (`sun50i_h6_prcm_ppu`) est un module dans la config sunxi64, et son ordre de
  sonde avec panfrost n'est pas garanti — mesuré : `-110`, pas de
  `renderD128`, donc ni EGL pour Kodi ni hwaccel v4l2-request. Contournement
  par chargement depuis l'initrd, procédure de migration vers
  `CONFIG_SUN50I_H6_PRCM_PPU=y` et pièges à éviter.

### Fixed

- **Zone rose sur un flux AFBC plus court que le tampon (0008).** Le
  `VIDIOC_S_FMT` de capture et le framebuffer DRM gardent la taille du mode,
  mais l'AVFrame portait cette même taille et aucun crop : Kodi mappait
  `SRC_W`/`SRC_H` sur le tampon entier et affichait le padding en image (VOD
  3840x1606 dans un mode 3840x2160). Le hwaccel publie désormais la taille
  visible (`avctx->width/height`) sur `AVFrame.width/height` et le padding en
  `crop_right`/`crop_bottom` — par exemple `crop_bottom=554` pour 1606 dans
  2160, et `crop_bottom=16` pour un HEVC 3840x2160 codé 3840x2176. La sélection
  accepte aussi une picture plus courte que le mode à largeur égale (le
  contraire imposerait le scaler VI et son chroma AFBC à zéro). Le calcul pur
  vit dans `v4l2_request_afbc.h` et est couvert par `checks.<system>.afbc-selection`
  (sans ioctl, x86_64 et aarch64) ; le chemin linéaire et le descripteur DRM
  ne changent pas. **Non mesuré sur le banc** : seule la géométrie userspace
  est vérifiée ici.
- **AFBC jamais sélectionné sur un flux HEVC : comparaison sur la taille codée
  (0005).** HEVC padde la picture au multiple de CTU — un 3840x2160 est codé
  3840x2176, un 1920x1080 est codé 1920x1088 — alors que le mode du CRTC et le
  `hints` de Kodi valent la taille affichée. `v4l2_request_afbc_needed()`
  exigeait `coded_* == mode`, donc la condition ne pouvait jamais être vraie :
  le banc restait en P010 malgré le log « AFBC 1:1 » de 0013. Le test porte
  désormais sur `avctx->width/height` (SPS moins la conformance window) ;
  mesuré sur le banc x86 avec un HEVC 1080p réel (1920x1088 codé / 1920x1080
  affiché) : `needed` passe de 0 à 1, et un `coded_height` forcé à 2176 sur un
  4K reste accepté. Le `VIDIOC_S_FMT` de capture garde la taille codée, qui est
  bien celle du tampon AFBC.
- **`V4L2_REQUEST_AFBC=0` neutralisait silencieusement le choix par flux
  (0005).** Le veto était testé avant le mode du hwdevice ; l'unité kiosque du
  banc exporte `V4L2_REQUEST_AFBC=0`, donc Kodi 0013 publiait `afbc_mode` que
  personne ne lisait. Le veto ne s'applique plus qu'au repli par
  `V4L2_REQUEST_AFBC_MODE` ; un mode publié sur le hwdevice est autoritaire.
  Un banc CLI dont l'environnement porte `=0` utilise `env -u
  V4L2_REQUEST_AFBC`.
- **Sélection AFBC observable et négociation vérifiée (0005).** Journal debug
  du fourcc courant, du mode et de sa source, des tailles affichée/codée et de
  la décision ; avertissement si l'AFBC est demandé sans qu'aucun format AFBC
  soit énuméré, ou si le driver ajuste `AS01` en `P010` au `VIDIOC_S_FMT` (le
  descripteur DRM ne peut plus être bâti sur un tampon linéaire avec le
  modificateur AFBC).
- `checks.<system>.afbc-hwdevice-opt` : exécute `av_hwdevice_ctx_create()` avec
  `afbc_mode` (device=NULL, sans `/dev/dri`) et vérifie que
  `AVDRMDeviceContext.afbc_mode` est recopié — le grep dans le `.so` ne
  prouvait pas le transport. Tourne en x86_64 et aarch64.

## [0.2.0] - 2026-10-23

### Added

- `kodi-wayland` et `kodi-kiosk-wayland` : le même Kodi, fenêtré par Wayland,
  pour le jour où un compositeur revient devant le lecteur. Sélection par
  l'argument `windowing` (`"gbm"` par défaut, `"wayland"` en option), un seul
  jeu de patches. `checks.<system>.kodi-wayland-eval` empêche que l'attribut
  pourrisse sans que personne ne s'en aperçoive.
- `docs/fenetrage-kodi-gbm.md` : décision, preuves, état amont et procédure de
  retour à cage.

### Changed

- **Kiosque en GBM direct, sans compositeur.** `kodi` est désormais basé sur
  `kodi-gbm` (et non `kodi-wayland`). Sous cage comme sous weston, Kodi
  demandait le plein écran *avant* le mapping de sa surface (xbmc#20629,
  #27882) ; le compositeur ignorait la requête, Kodi n'obtenait jamais de taille
  valide (mesuré : `3830x2117` au lieu de `3840x2160`) et n'affichait rien —
  écran noir avec une bordure d'un pixel, alors que le GPU, le décodeur et le
  compositeur fonctionnaient (client EGL de même format/modifier/taille
  affiché). Validé sur Orange Pi Zero 3 : interface affichée, `GLES 3.1` sur
  `Mali-G31 (Panfrost)`. Décision, preuves et procédure de retour à cage :
  `docs/fenetrage-kodi-gbm.md`.

## [0.1.0] - 2026-10-22

Première version étiquetée. Base : Kodi 21.3, FFmpeg 6.1.6 + série LibreELEC
`v4l2-request`, nixpkgs `cd4ea8d57de16f4810bc5f14207bac45fbf19f67`.

### Added

- `packages.<system>.kodi-kiosk` : le même Kodi, lié aux paquets système
  élagués de `overlays.kiosk`. Une image qui applique les deux overlays
  n'embarque plus qu'une seule copie de pipewire au lieu de deux
  (`9mcgjgi4…` 674 Mio contre `fmr41nr3…` 525 Mio, 149 Mio de chemins uniques
  avant correction).
- `checks.<system>.formatting` : `nixfmt --check` sur `flake.nix`,
  `overlays/*.nix` et `pkgs/*/default.nix`, exécuté par `nix flake check`.
- `pkgs/kodi/patches/0002-linux-default-useprimedecoder.patch`, avec un
  `postPatch` qui vérifie la valeur finale dans `system/settings/linux.xml`.
- CI : déclenchement sur `pull_request`, `concurrency` (annule le run précédent
  sur la même réf), job `gate-x86_64` sur runner x86 natif.
- CI : contrôle de narinfo après le push Cachix. `cachix-action` a déjà annoncé
  « Pushed » des chemins qu'il n'envoyait pas (404 vérifiés sur
  `havenos.cachix.org`) ; le badge vert ne suffit pas.
- `CHANGELOG.md`.

### Changed

- `checks.<system>.kiosk-closure` construit désormais `cage` et `wireplumber`,
  et plus `sdl3`. `cage` est le compositeur que l'image lance et son narinfo
  était absent du cache (404) ; `wireplumber` manquait aussi alors qu'il est
  dans la fermeture d'exécution ; `sdl3` n'apparaît dans aucune fermeture
  d'image (`withSdl2 = false`) et était donc reconstruit à chaque build.
- `overlays/v4l2-request.nix` ne surcharge plus `libavif` ni
  `python3Packages.pillow`. Kodi 21.3 ne lie pas libavif (zéro occurrence dans
  sa fermeture), et l'override fuyait par une chaîne de documentation :
  `libavif → gd → graphviz → wayland → wayland-protocols → mesa,
  vulkan-loader → ffmpeg-headless → pipewire`. Mesure : `pipewire` revient au
  dérivé exact de nixpkgs.
- README : sections sur `videoplayer.useprimedecoder`, sur `kodi-kiosk`, et
  inventaire exact de ce que construit `kiosk-closure`.

### Fixed

- `videoplayer.useprimedecoder` était `false` (défaut amont) : sans lui,
  `CDVDVideoCodecDRMPRIME::Create()` renvoie `nullptr`, le décodeur n'est jamais
  instancié et Kodi décode en CPU sans le signaler. Le backport xbmc#25467 et le
  hwaccel v4l2-request étaient donc inopérants sur une installation par défaut.
- Le gate `hwconfig` x86_64 était annoncé « passe » sur la foi d'une mesure
  locale : aucune CI ne le construisait. Il a maintenant son job.
- `nixfmt --check` échouait sur `overlays/v4l2-request.nix`,
  `pkgs/ffmpeg-v4l2request/default.nix` et `pkgs/kodi/default.nix`.
- `master` n'était protégé par aucun statut requis.

[Unreleased]: https://github.com/zibaone/nix-v4l2-request/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/zibaone/nix-v4l2-request/releases/tag/v0.1.0
