# AFBC (AS01) côté userspace — H618 / H616

> **Statut** : correctif **mesuré sur la Zero 3** (noyau 7.3.6 + série média,
> `system-7-link`). 4K50 HEVC Main10 : **AS01 négocié, 62,2 img/s** contre
> 20,5 img/s en P010 linéaire — au-dessus des 50 img/s du temps réel.
> Sélection opt-in (`V4L2_REQUEST_AFBC=1`) ; sans le drapeau, tous les chemins
> sont inchangés (H.264 mesuré identique).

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

## 5. Pourquoi AS01 n'est pas choisi tout seul (mesuré)

Le commentaire du patch Armbian annonce l'AFBC comme format par défaut (« listed
before the plain formats »). C'est vrai dans la série Armbian seule, mais **faux
dans l'arbre du banc** : la série média de nixelec insère P010 *avant* les
entrées AFBC HEVC. Table relue dans l'`Image` du noyau (7.3.6 + 743 patchs +
28 patchs média), entrées de 20 octets, dans l'ordre :

```
S264(src) S265(src) VP8F(src) VP9F(src)
AS01(VP9,10) AS12(VP9,8) P010(10) SVC1(src) AS01(HEVC,10) AS12(HEVC,8) NV12 ST12
```

`cedrus_reset_cap_format()` prend le **premier** format valide pour la
profondeur et le codec ; à 10 bits HEVC c'est P010, pas AS01. Vérifié sur la
carte avec `v4l2-ctl` (même descripteur, sortie S265) :

```
$ v4l2-ctl -d /dev/video0 --set-fmt-video-out=width=3840,height=2160,pixelformat=S265 \
    --get-fmt-video --list-formats
        Pixel Format      : 'AS12' (YUV 4:2:0 (AFBC 16x16))
        Size Image        : 13057056
    [0]: 'AS12' ... [1]: 'NV12' ...
```

À 8 bits le driver choisit donc bien l'AFBC (`AS12`), et P010 disparaît de
l'énumération (il porte `.depth = 10`). À 10 bits, P010 passe devant.

Conséquence : `VIDIOC_G_FMT` renvoie P010, et le raccourci « format courant »
de `v4l2_request_select_capture_format()` réapplique P010. Le correctif
ci-dessus ne suffit donc pas ; quand `V4L2_REQUEST_AFBC` est posé, la fonction
parcourt l'énumération et retient la première entrée AFBC connue, avant ce
raccourci. Le driver ne liste un fourcc AFBC que pour la profondeur et le codec
courants, donc aucun autre flux ne change de chemin.

## 6. Mesures sur la Zero 3

Banc : noyau `7.3.6` + 743 patchs Armbian + 28 patchs média (`system-7-link`),
FFmpeg 6.1.6 construit par la CI aarch64 et copié au store de la carte.
Échantillon `4k_hevc_10b.mp4` : 3840×2160, 50 Hz, 400 images (8 s).

### 6.1 Format réellement négocié

```
$ V4L2_REQUEST_AFBC=1 ffmpeg -loglevel debug -hwaccel drm \
    -hwaccel_output_format drm_prime -i /tmp/4k_hevc_10b.mp4 -f null - 2>&1 \
    | grep -m2 -E "selecting AFBC|pixelformat="
[hevc @ 0xaaaae16742d0] v4l2_request_select_capture_format: selecting AFBC capture format AS01
[V4L2RequestContext @ 0xffff88353f10] v4l2_request_init_context: pixelformat=AS01 width=3840 height=2160 bytesperline=0 sizeimage=17234976
```

Sans le drapeau, même commande :

```
[V4L2RequestContext @ 0xffff98353f10] v4l2_request_init_context: pixelformat=P010 width=3840 height=2160 bytesperline=7680 sizeimage=40435200
```

`AS01`, `bytesperline = 0` (surface compressée) et **17 234 976 octets** de
surface contre **40 435 200** en P010 : la bande passante mémoire par image
tombe à 43 % — c'est l'effet que le commentaire du driver annonce.

### 6.2 Débit 4K50 Main10

3 passes par mode, `-f null`, compteur d'IRQ `video-codec` relevé autour de
chaque série :

| mode | format | passes (s) | img/s | IRQ |
|---|---|---|---|---|
| linéaire (défaut) | `P010` | 19,655 / 19,505 / 19,501 | 20,4 / 20,5 / 20,5 | +1200 |
| AFBC (`V4L2_REQUEST_AFBC=1`) | `AS01` | 6,428 / 6,444 / 6,421 | **62,2 / 62,1 / 62,3** | +1200 |

400 images par passe et +400 IRQ par passe dans les deux modes : le compteur
corrobore bien 400 décodages, pas un pipeline vide.

Référence : **21,7 img/s** en P010 (mesure GStreamer du 30/11). Le même flux en
P010 via FFmpeg donne 20,5 img/s — même ordre, pipelines différents. En AFBC :
**62,2 img/s, soit 124 % du temps réel 4K50** (3,0× le linéaire).

### 6.3 Non-régression 8 bits

Même protocole, une passe par mode (échantillons H.264, aucun format AFBC dans
le driver pour ce codec) :

| échantillon | format (les deux modes) | AFBC=0 | AFBC=1 | IRQ |
|---|---|---|---|---|
| 1080p H.264, 300 img | `NV12` | 99,7 img/s | 99,7 img/s | +300 |
| 4K30 H.264, 240 img | `NV12` | 31,6 img/s | 31,4 img/s | +240 |

Écart nul à 0,6 % près, format identique : le drapeau ne touche pas les flux
sans AFBC. (Les valeurs absolues diffèrent des 142 / 46,8 img/s du banc
GStreamer : pipeline FFmpeg + `-f null`, pas le même chemin.)

### 6.4 Compilation

x86_64 natif (`checks.hwconfig` et `checks.afbc-fourcc`) et aarch64 (CI,
`ffmpeg-only` puis `build`) : `grep -a -c AS01` = 1 à 3 selon l'architecture
dans `libavcodec.so.60`, `AS12` et `V4L2_REQUEST_AFBC` présents, gate `hwconfig`
toujours vert (`h264`/`hevc` → `pix_fmt=drm_prime methods=HW_DEVICE_CTX
device_type=drm`). Contre-épreuve : sur une `libavcodec.so.60` non patchée,
`grep -aq AS01` sort en `1` — le gate sait échouer.

## 7. Reproduire la mesure

Script prêt à l'emploi : `afbc-rate.sh` (hors dépôt, scratch du banc). Il
imprime la ligne `pixelformat=` des deux modes, puis trois passes par mode avec
le delta d'IRQ.

```sh
nix build --system aarch64-linux --no-link --print-out-paths \
  .#packages.aarch64-linux.ffmpeg-v4l2request        # depuis le cache CI
nix copy --no-check-sigs --to ssh://root@<banc> <chemin>-bin
scp samples/*.mp4 root@<banc>:/tmp/
```

`-hwaccel drm` désigne le type de device : les hwaccels de cette série
s'appellent `hevc_v4l2request`/… mais ne figurent pas dans la table du binaire
`ffmpeg(1)`, donc `-hwaccel v4l2request` échoue.

## 8. Réserves

- **Import Kodi** : le backport de la sélection de plan est dans le dépôt et
  mesuré (§9) — le décodeur AFBC fait tenir la lecture au temps réel, mais
  **l'image n'est pas affichée** : le noyau du banc n'expose aucun plan vidéo
  (6 plans RGB, `LINEAR` seul) et EGL refuse le modificateur AFBC. Le service
  kiosque ne doit donc pas poser `V4L2_REQUEST_AFBC` : on échangerait une image
  correcte et lente contre un écran noir rapide.
- **HEVC 8 bits avec le drapeau** : passerait en `AS12` (le driver l'énumère
  pour la profondeur 8). Non mesuré ; c'est le comportement voulu par la série
  Armbian, mais il suppose le même import AFBC que le 10 bits.
- **Kodi temps réel** : non remesuré. Les 62,2 img/s sont le décodeur seul
  (`-f null`) ; le 19 s pour 8 s de Kodi datait du P010 et devrait tomber une
  fois l'import AFBC fait — si le plan peut le porter (§9.3).

## 9. Kodi 21.3 : backport de la sélection de plan (xbmc#24431)

### 9.1 Ce qui manquait

`CDRMUtils::FindPlanes()` (Omega) choisit le plan vidéo **une seule fois**, à
l'initialisation, sur `NV12` linéaire. `CRendererDRMPRIME::Create()` se
contente ensuite de vérifier que **ce** plan accepte le couple
(format, modificateur) du buffer importé. Un buffer AFBC (`AS01`,
`DRM_FORMAT_MOD_ARM_AFBC(16x16 | SPARSE | SPLIT)`) est donc refusé, et le rendu
direct abandonne au lieu de chercher un autre plan.

### 9.2 Le patch

`pkgs/kodi/patches/0006-gbm-dynamic-plane-selection.patch` et
`0007-drmprime-crop-offsets.patch` : backport de la PR xbmc/xbmc#24431
« Dynamic Selection of DRM planes with GBM », fusion
`bf45dda56f7db137303db478073c25e5e0a99cbb` (2024-10-09). Aucun tag 21.x ne la
contient — c'est un backport, pas une montée de version.

Le 0006 sépare `FindGuiPlane()` (qui choisit aussi le CRTC) de
`FindVideoPlane(format, modifier)`, refaite à chaque nouveau format, et
réordonne les `zpos` quand la propriété existe et n'est pas immuable. Le 0007
porte `AVFrame::crop_left/crop_top` sur `SRC_X`/`SRC_Y` et agrandit le
framebuffer de l'offset.

Adaptation Omega (C++17, master est en C++20) : `GetRangePropertyLimits()`
rend un `std::array<uint64_t, 2>` au lieu d'un `std::span`. Le reste des hunks
s'applique tel quel (le 0007 avec une ligne de décalage dans
`DVDVideoCodec.h`).

Les deux patches sont gardés par des `grep` dans `pkgs/kodi/default.nix` :
`FindVideoPlane(format, modifier)` dans `Create()`, `std::array` dans
`DRMObject.h`, `FindGuiPlane` dans `DRMUtils.h`, `m_xOffset` et
`buffer->GetXOffset() << 16`. Un patch qui ne s'appliquerait qu'à moitié
laisserait l'ancien `FindPlanes` en place et compilerait sans bruit.

### 9.3 Ce que le noyau doit annoncer — et n'annonce pas en 7.3

Pour que le rendu direct pose un buffer AFBC, il faut qu'un plan DRM annonce
le modificateur AFBC pour `DRM_FORMAT_YUV420_10BIT`. Dans l'arbre 7.3.6 du
banc, les deux familles de plans (UI et VI) n'annoncent que le linéaire :

```
drivers/gpu/drm/sun4i/sun8i_ui_layer.c:243  sun8i_layer_modifiers[] = { LINEAR, INVALID }
drivers/gpu/drm/sun4i/sun8i_vi_layer.c:383  sun8i_layer_modifiers[] = { LINEAR, INVALID }
```

Le support AFBC d'affichage existe pourtant : `drm-sun4i-de3-Implement-AFBC-support.patch`
(Jernej Skrabec, `sun50i_afbc.c`, 250 lignes) est dans l'archive `sunxi-6.12`
de nixbian. Il n'a pas suivi la réécriture DE33 de la série 7.x
(`drm/sun4i: Add planes driver`, `sun50i_planes.c`) : la série Armbian
`sunxi-7.3` (20 fichiers `patches.drm`) n'en contient aucune trace, et le
`sun50i_planes.c` de 7.3 ne crée aucune propriété `IN_FORMATS`.

Conséquence : `CDRMPlane::FindModifiers()` ne remplit pas de modificateur pour
`YUV420_10BIT`, `FindVideoPlane()` refuse le couple et Kodi journalise
`CDRMUtils::FindVideoPlane - Can not find a Video Plane plane for format …`.
Faire afficher l'AFBC par un plan demande donc un patch noyau (rebaser le
patch 6.12 sur le driver de plans 7.x) — hors périmètre de ce dépôt.

### 9.4 Mesure

Protocole et commandes : `docs/afbc-kodi.md` §3 (Kodi piloté par JSON-RPC,
`V4L2_REQUEST_AFBC=0|1`, capture d'écran par `Input.ExecuteAction`). Mesuré le
2026-11-30 sur la Zero 3, `4k_hevc_10b.mp4` (8 s, 400 images) :

| passe | durée pour 8 s | IRQ `video-codec` | image |
|---|---|---|---|
| P010, GLES (3 passes) | 16,82 / 17,32 / 16,69 s | +288 | mire correcte |
| `AS01`, GLES (3 passes) | **8,67 / 8,95 / 8,64 s** | **+400** | écran noir |
| `AS01`, rendu direct | 8,64 s | +400 | écran noir |

Le décodeur n'est plus le facteur limitant : 400 IRQ pour 400 images et une
lecture au temps réel. Mais **aucune image** : `CEGLImage` refuse
`(ARM_BLOCK_SIZE=16x16, MODE=SPLIT|SPARSE)` pour `YU10`, et il n'y a de toute
façon aucun plan vidéo (`FindVideoPlane` échoue dès l'init sur `NV12` linéaire,
les six plans du device étant RGB seulement) — voir `docs/afbc-kodi.md` §2 et
§4. La valeur « 19 s » de la référence est confirmée en ordre de grandeur
(16,7-17,3 s avec cette méthode).

## 7. Restriction au 10 bits en 1:1 (2026-12-06)

Le décompresseur AFBC du DE33 alimente correctement le mélangeur en 1:1, mais
dès que le **scaler du canal VI** est engagé, la chroma d'un flux AFBC arrive à
zéro : l'image garde sa luminance et devient verte (U = V = 0). Le P010 linéaire
traverse le même scaler sans défaut, ce qui écarte le scaler et le format.

Deux autres constats de la même campagne :

- **AFBC 8 bits** : sur un aplat en mouvement, un rectangle gris devient bruité
  avec du rose. Le linéaire 8 bits est correct et ne coûte rien de plus, donc
  l'AFBC 8 bits n'est pas utilisé.
- **Masques de couleur 10 bits** : `COLOR0`/`COLOR1` doivent valoir
  `0x000003ff` et `0x03ff03ff` (masques de composantes 10 bits). Ils remplissent
  les blocs vides du mode sparse ; une valeur 8 bits laissée en place produit un
  bruit rare et localisé sur la chroma.

Règle retenue : l'AFBC n'est demandé que si **la profondeur est 10 bits** et
**la taille affichée égale le mode du CRTC**. Le choix est **par flux** :
`CDVDVideoCodecDRMPRIME::Open()` publie le mode du CRTC sur le hwdevice DRM
qu'il crée pour ce décodeur (`afbc_mode=WxH`, lu par FFmpeg dans
`av_hwdevice_ctx_create()`), et seulement si les dimensions du flux égales
celles du mode. FFmpeg recompare ensuite la taille **affichée**
(`avctx->width/height`, taille SPS moins la conformance window) à cette valeur,
pas la taille codée : HEVC padde la picture au multiple de CTU (4K = 3840x2176
codé pour 3840x2160 affiché, 1080p = 1920x1088 pour 1920x1080), et comparer le
codé refusait l'AFBC sur tout flux HEVC — c'était le P010 du banc malgré 0013.
Sans option — ou si elle ne correspond pas — il garde le P010 linéaire. C'est le
patch Kodi 0013 et le patch FFmpeg 0005.

Le mode doit venir du **CRTC**, pas de la taille de l'interface :
`CWinSystemBase::GetWidth()` renvoie la taille du rendu GUI (1080p sur un écran
4K). Mesure du 2026-12-06 avec `GetWidth()` : le 4K 10 bits partait en P010
linéaire, le plan restait sans framebuffer et chaque commit échouait en `EBUSY`
(`WARN_ON(!new_plane_state->fb)` dans `drm_atomic_helper_wait_for_fences`), donc
plus aucune lecture. Le patch lit `CDRMUtils::GetVideoMode()`
(`hdisplay`/`vdisplay` du mode courant, faux tant que le mode n'est pas connu) ;
il n'utilise pas `GetCurrentMode()`, qui déréférence `m_mode` sans garde.

Vérification en CLI sur le banc, sans reconstruire Kodi (le banc ne passe pas
par le hwdevice de Kodi : la variable d'environnement porte le même
renseignement) :

```
$ env -u V4L2_REQUEST_AFBC V4L2_REQUEST_AFBC_MODE=3840x2160 ffmpeg -hwaccel drm \
    -hwaccel_output_format drm_prime -i clip_4k10.mp4 -f null -
  v4l2_request_select_capture_format: selecting AFBC capture format AS01
$ V4L2_REQUEST_AFBC_MODE=1920x1080 …   →  pixelformat=P010
```

`V4L2_REQUEST_AFBC=0` ne veto plus que ce repli par variable d'environnement :
un mode publié sur le hwdevice DRM est autoritaire. L'unité kiosque du banc
exporte `=0` ; laisser ce veto gagner neutralisait 0013 sans un seul log. Un
banc CLI dont l'environnement porte déjà `=0` lance donc la commande avec
`env -u V4L2_REQUEST_AFBC`. Sans aucun mode, l'AFBC n'est jamais demandé —
avant 0005, la profondeur seule suffisait dès que `V4L2_REQUEST_AFBC=1` était
posé.

La sélection est tracée en debug (`capture <fourcc>, AFBC mode '<WxH>'
(<hwdevice|environment>), display WxH, coded WxH, AFBC requested|off`) et
avertit si l'AFBC est demandé mais qu'aucun format AFBC n'est énuméré, ou si
le driver ajuste `AS01` en `P010` au `VIDIOC_S_FMT` : le premier cas est un
noyau sans H.265 AFBC, le second un driver qui refuse le format sans échouer.

`AS01` est l'AFBC 10 bits, `AS12` l'AFBC 8 bits dans cette série de patches.

Matrice mesurée sur le banc, verdict visuel à chaque fois :

| Contenu | Chemin | Résultat |
|---|---|---|
| 4K 10 bits | AFBC 1:1 | propre |
| 1080p 10 bits | P010 linéaire + scaler | propre, 29 img/s |
| 1080p 8 bits | linéaire + scaler | propre |
| 4K 8 bits | linéaire | propre |

### Géométrie visible vs tampon (0008)

Le `S_FMT` suit la taille codée, donc le mode du CRTC, et le framebuffer DRM
reste dimensionné sur ce tampon. En revanche l'AVFrame doit décrire la
**picture visible** : quand un flux est plus court que le mode (VOD 3840x1606
dans un tampon 3840x2160), Kodi déduit `SRC_W`/`SRC_H` de l'AVFrame et scanne
sinon les lignes de padding comme de l'image (zone rose). Le hwaccel publie
donc `AVFrame.width/height = avctx->width/height` et
`crop_bottom = capture_height - visible_height` (554 lignes dans l'exemple),
avec `crop_right` symétrique pour un padding horizontal ; le cas HEVC
3840x2160 codé 3840x2176 donne `crop_bottom=16`. Le mode peut dépasser la
hauteur visible (même largeur) : ces lignes sont du padding recadré, pas un
scalage — au-delà du mode, ou à autre largeur, l'AFBC reste refusé pour ne pas
réintroduire le chroma à zéro du scaler VI. Le calcul est pur et testé sans
matériel (`checks.<system>.afbc-selection`) ; l'effet visuel sur le banc reste
à vérifier.
