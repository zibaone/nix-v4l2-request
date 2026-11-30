# AFBC (AS01) côté userspace — H618 / H616

> **Statut** : correctif **compilé et vérifié dans le binaire**, sélection du
> format **raisonnée sur le code du driver**, **non mesurée sur carte** (banc
> injoignable le 2026-11-30 : l'adaptateur Ethernet USB du poste n'est plus sur
> le bus, `ping 10.99.0.119` = 100 % de perte). Aucun chiffre de cet article
> n'est une mesure de décodage.

## 1. Le symptôme

4K50 HEVC Main10 sur Zero 3 (noyau 7.3.6 + série média) : **21,7 img/s** en
`P010_10LE`, soit 43 % du temps réel, et 19 s pour 8 s dans Kodi. Le driver
`cedrus` documente lui-même que la sortie linéaire est « trop lente pour du 4K
à 60 Hz » et que l'AFBC existe pour économiser cette bande passante.

## 2. Le verrou : un fourcc absent des headers de build

`v4l2_request_capture_pixelformats[]` (dans
`pkgs/ffmpeg-v4l2request/patches/0001-v4l2-request-ffmpeg-6.1.6.patch`) décrit
les formats de capture que le décodeur sait exporter, avec le fourcc V4L2, le
format DRM et le modificateur AFBC. Les deux entrées AFBC étaient gardées par
`#if defined(...)` :

```c
#if defined(V4L2_PIX_FMT_YUV420_10_AFBC_16X16_SPLIT)
    { .pixelformat = V4L2_PIX_FMT_YUV420_10_AFBC_16X16_SPLIT, ...
```

Or ces fourcc viennent de la **série média Allwinner** (`videodev2.h`), pas de
l'amont. Vérifié sur ce poste :

```
$ grep -c AFBC /nix/store/25h01lplynxf9s0yh75brdhxzcjv4kzp-linux-headers-6.18.7/include/linux/videodev2.h
0
```

Le chemin AFBC était donc compilé **hors** de `libavcodec.so` : la table ne
contenait que NV12/NV12M/NV15/NV16/NV20/P010, et `select_capture_format()` ne
pouvait retenir que P010 pour un flux 10 bits.

## 3. Correctif

Les valeurs sont définies localement, avec le même encodage que le noyau (donc
identiques à l'exécution), et les gardes disparaissent :

```c
#ifndef V4L2_PIX_FMT_YUV420_10_AFBC_16X16_SPLIT
#define V4L2_PIX_FMT_YUV420_10_AFBC_16X16_SPLIT v4l2_fourcc('A', 'S', '0', '1')
#endif
#ifndef V4L2_PIX_FMT_YUV420_8_AFBC_16X16_SPLIT
#define V4L2_PIX_FMT_YUV420_8_AFBC_16X16_SPLIT v4l2_fourcc('A', 'S', '1', '2')
#endif
```

Valeurs imposées par la série média (`media-Add-NV12-and-P010-AFBC-compressed-formats.patch`) :

| fourcc | format | profondeur |
|---|---|---|
| `AS01` | `V4L2_PIX_FMT_YUV420_10_AFBC_16X16_SPLIT` | 10 bits |
| `AS12` | `V4L2_PIX_FMT_YUV420_8_AFBC_16X16_SPLIT` | 8 bits |

Le modificateur DRM reste `DRM_FORMAT_MOD_ARM_AFBC(16x16 | SPARSE | SPLIT)`.

### Sélection opt-in

Les entrées portent un drapeau `afbc` et ne sont retenues que si
`V4L2_REQUEST_AFBC=1` (toute valeur sauf `0`). Par défaut, la table se comporte
exactement comme avant : `VIDIOC_G_FMT` renvoie `AS01`/`AS12` sur la Zero 3,
mais l'entrée est ignorée et l'énumération retombe sur P010 ou NV12.

Pourquoi opt-in : Kodi 21.3 de ce dépôt n'a **pas** de patch d'import AFBC
(`pkgs/kodi/patches/` n'en contient aucun, contrairement à LibreELEC). Un
buffer AFBC passé à `drmModeAddFB2` sans le modificateur s'affiche comme du
bruit. Activer AFBC par défaut aurait donc remplacé « 10-bit lent mais
visible » par « 10-bit rapide mais illisible », et cassé le HEVC 8 bits au
passage. Le drapeau permet de mesurer le décodeur seul, puis d'allumer le
kiosque quand l'import est prouvé.

## 4. Côté noyau : le support HEVC existe déjà sur le banc

Le noyau du banc est `7.3.6` + **743 patchs Armbian** `sunxi-7.3`
(tag `v26.11.0-trunk.140`) + 28 patchs média (nixelec `3c633ec`). La base
Armbian contient déjà :

- `patches.media/media-Add-NV12-and-P010-AFBC-compressed-formats.patch` — les
  deux fourcc dans l'uapi ;
- `patches.media/media-cedrus-Implement-AFBC-YUV420-formats-for-H265.patch` —
  entrées de capture `AS01` (depth 10) / `AS12` (depth 8) avec
  `.src_format = V4L2_PIX_FMT_HEVC_SLICE`, taille de buffer AFBC dans
  `cedrus_prepare_format()`, adresse chroma forcée à 0 dans `cedrus_h265.c`,
  et les bits `VE_MODE_COMPRESS_*` dans `cedrus_engine_enable()`.

Le delta média de nixelec (28 patchs) ne couvre que le VP9 : son patch AFBC est
volontairement limité à `.src_format = V4L2_PIX_FMT_VP9_FRAME`. La doc de rebase
(`nixbian/docs/h618-media-7.3-rebase.md`, §5) précise que le patch LibreELEC
`0425` « cedrus: AFBC H.265 » est **sauté parce que déjà dans la série
Armbian** : les deux séries sont complémentaires, pas exclusives.

## 5. Pourquoi AS01 serait choisi sans toucher à la logique de sélection

`cedrus_try_ctrl()` (`V4L2_CID_STATELESS_HEVC_SPS`) renseigne `ctx->bit_depth`
puis appelle `cedrus_reset_cap_format()`, qui remet `dst_fmt.pixelformat = 0`
et reprend le **premier** format de capture valide pour la profondeur et le
codec courants. Les entrées AFBC étant placées avant P010 dans
`cedrus_formats[]`, `VIDIOC_G_FMT` renvoie `AS01` dès que le SPS 10 bits est
posé.

`v4l2_request_select_capture_format()` lit d'abord `VIDIOC_G_FMT` et, si le
format est dans sa table (et autorisé), le réapplique tel quel. Tant que
`AS01` n'était pas dans la table, ce premier passage échouait et la fonction
retombait sur l'énumération, où la première entrée connue est P010 — d'où la
mesure à 21,7 img/s. Une fois l'entrée compilée et autorisée, le premier
passage réussit et `VIDIOC_S_FMT` est appelé avec `AS01`.

Conséquence : **aucune modification de la logique de sélection n'est
nécessaire** (hors le drapeau) ; le correctif est bien la définition des fourcc.

## 6. Ce qui est prouvé, et comment

Compilation (x86_64 natif, `nix build .#checks.x86_64-linux.hwconfig` et
`.#checks.x86_64-linux.afbc-fourcc`) :

```
$ lib=/nix/store/q1n7bq77pg5065nnqrabmjfbc7qw8sin-ffmpeg-6.1.6-lib/lib/libavcodec.so.60
$ grep -a -c AS01 $lib
3
$ grep -a -c AS12 $lib
3
$ grep -a -c V4L2_REQUEST_AFBC $lib
1
```

Contre-épreuve (bibliothèque non patchée) : `grep -aq AS01 ... ; echo $?` →
`1`, donc le gate `afbc-fourcc` sait échouer.

Le gate `hwconfig` passe toujours (`h264` et `hevc` →
`pix_fmt=drm_prime methods=HW_DEVICE_CTX device_type=drm`).

## 7. Preuve du format négocié (à exécuter sur la carte)

`VIDIOC_G_FMT` + `VIDIOC_S_FMT` sont tracés par le patch lui-même dans
`v4l2_request_init_context()` :

```
$ V4L2_REQUEST_AFBC=1 ffmpeg -loglevel debug -hwaccel drm \
    -hwaccel_output_format drm_prime -i /tmp/4k_hevc_10b.mp4 -f null - 2>&1 \
    | grep -m1 "pixelformat="
... v4l2_request_init_context: pixelformat=AS01 width=3840 height=2160 ...
```

(`-hwaccel drm` désigne le type de device : les hwaccels de cette série
s'appellent `hevc_v4l2request`/… mais ne figurent pas dans la table du binaire
`ffmpeg(1)`, donc `-hwaccel v4l2request` échoue.)

C'est le format **réellement négocié** (relu après `S_FMT`), pas une déduction
par le temps. Contre-épreuves : sans `V4L2_REQUEST_AFBC=1` la même ligne
affiche `P010` ; avec un fichier 8 bits elle affiche `AS12` (ou `NV12` sans le
drapeau).

Débit, avec corroboration du compteur d'IRQ (les échantillons sont dans
`/tmp`, un tmpfs qui se vide au reboot) :

```sh
grep -i video-codec /proc/interrupts          # avant
for i in 1 2 3; do
  /usr/bin/time -f "%e s" env V4L2_REQUEST_AFBC=1 ffmpeg -loglevel error \
    -hwaccel drm -hwaccel_output_format drm_prime \
    -i /tmp/4k_hevc_10b.mp4 -f null -
done
grep -i video-codec /proc/interrupts          # après
```

Référence à battre : **21,7 img/s** (P010 linéaire, 3 passes, IRQ VE +400).
Une passe « très rapide » sans progression du compteur d'IRQ est un pipeline qui
n'a rien décodé.

## 8. Réserves

- **Import Kodi** : `layer->planes[0].pitch` vaut 0 pour l'AFBC (le driver le
  fixe ainsi) et `sw_format` reste `AV_PIX_FMT_NONE`. Un consommateur qui crée
  un framebuffer DRM doit utiliser le modificateur AFBC, pas la stride
  linéaire. Kodi 21.3 choisit son plan vidéo sans tenir compte du modificateur
  (`CDRMUtils::GetVideoPlane()` sans argument `modifier`) : c'est l'objet de
  xbmc#24422 / #24431, non repris ici. Si le débit progresse mais que l'image
  est fausse, le correctif est côté Kodi (`docs/fenetrage-kodi-gbm.md`), pas
  côté décodeur.
- **Non-régression 8 bits** : garantie par construction tant que
  `V4L2_REQUEST_AFBC` n'est pas posé (chemin identique). Avec le drapeau, le
  HEVC 8 bits passerait en `AS12` — c'est le comportement voulu par le driver
  Armbian, pas un effet de bord, mais il n'est pas mesuré ici.
- **H.264** : aucun format AFBC (`src_format = HEVC_SLICE`/`VP9_FRAME`
  seulement), donc 1080p et 4K30 H.264 restent inchangés dans tous les cas.
