# Changelog

Toutes les évolutions notables de `nix-v4l2-request` sont consignées ici.

Le format suit [Keep a Changelog](https://keepachangelog.com/fr/1.1.0/) et le
versionnage suit [SemVer](https://semver.org/lang/fr/).

Le contrat vérifié en CI porte sur la **construction** des paquets, le
contrat hwaccel (`avcodec_get_hw_config`) et le harnais synthétique
`v4l2-errors`. Les mesures matérielles H618 et N5 sont décrites dans le
README (§ État vérifié et § Gestion des erreurs de session V4L2) ; la
revalidation matérielle de la révision finale et le cas d'erreur initial sur
N5 restent incomplets.

## [Unreleased]

### Added

- `docs/domaine-alimentation-gpu.md` : le domaine d'alimentation du GPU
  (`sun50i_h6_prcm_ppu`) est un module dans la config sunxi64, et son ordre de
  sonde avec panfrost n'est pas garanti — mesuré : `-110`, pas de
  `renderD128`, donc ni EGL pour Kodi ni hwaccel v4l2-request. Contournement
  par chargement depuis l'initrd, procédure de migration vers
  `CONFIG_SUN50I_H6_PRCM_PPU=y` et pièges à éviter.

### Fixed

- **Boucle EPERM de `CDVDVideoCodecDRMPRIME` sur session V4L2 abandonnée**
  (flux Xtream `56838` sur la N5 : 11 h, ~110 % CPU). Côté FFmpeg,
  `v4l2_request_queue_decode()` lit désormais `V4L2_BUF_FLAG_ERROR` (le TODO
  de la série LibreELEC) et abandonne la frame en `AVERROR_INVALIDDATA` ; sur
  échec d'ioctl après abandon de session, il renvoie aussi
  `AVERROR_INVALIDDATA` au lieu de `-1` (remonté en `AVERROR(EPERM)`), avec un
  journal unique par contexte identifiant la phase et un marqueur `failed`
  terminal pour échouer vite sans nouvel ioctl. La machine d'état suit
  OUTPUT/CAPTURE/requête/déqueues (pas de double déqueue ni de DQBUF/REINIT
  sur une requête encore chez le pilote) ; l'état CAPTURE
  (`V4L2RequestDescriptor.capture_queued`) persiste entre les slices et
  `VIDIOC_STREAMOFF` libère les files encore actives quand `REINIT` ne peut
  pas déqueuer un CAPTURE mis en queue indépendamment de la requête ; les
  états `output_streaming` et `capture_streaming` sont suivis séparément pour
  ne pas refaire STREAMOFF sur une file déjà arrêtée (vb2 renvoie `EINVAL`) ;
  les échecs d'initialisation `VIDIOC_G_FMT`/`VIDIOC_STREAMON` conservent
  leur `errno` (`AVERROR(err)`) au lieu d'être convertis en `EINVAL`.
  `select()` est réessayé sur EINTR, et `v4l2_request_set_drm_descriptor()`
  renvoie `AVERROR_INVALIDDATA` pour un format inconnu. Côté Kodi, le patch `0006`
  réserve `false` à
  `AVERROR(EAGAIN)` dans `AddData()` : toute autre erreur consomme le paquet
  et le journal est limité à la première erreur de la rafale
  (`AVERROR_EOF`/`AVERROR_INVALIDDATA` restent consommés). Mesures et
  non-régressions : voir README, § « Gestion des erreurs de session V4L2 ».
  La capture du flux `56838` montre des erreurs de décodage `bytestream` à la
  source (H.264 tronqué) : pas de patch noyau `meson-amvdec`.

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
