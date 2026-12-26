# Protocole A/B — non-libération d'image HEVC sur EPERM (FFmpeg 6.1.6 vs 9.0.2)

> **Statut : protocole livré, exécution synthétique x86 réussie, A/B matériel NON exécuté.**
> Ce document ne conclut pas à une « régression FFmpeg 9 » : l'écart de chemin
> d'erreur entre `hevcdec.c` 6.1.6 et `hevc/hevcdec.c` 9.0.2 est établi par
> lecture de code, mais l'effet sur un EPERM réel (`cedrus`/`vb2`, Kodi
> `CRendererDRMPRIME`) doit être mesuré par l'utilisateur sur le banc `.23`.
> Aucun hôte `.23`, `.28` ou `.55` n'a été touché lors de la préparation.

## 1. Contexte et périmètre

| Élément | Référence |
|---|---|
| Série livrée 6.1.6 | `8a2e7ddd8b963a32a79b1e637dd3fbdfcff42c8e`, `pkgs/ffmpeg-v4l2request/patches/0001..0010` ; déployée sur `.23` (H96 #2, génération `lzqlhm6p…`, 0 EIO/EPERM) |
| Patch 9.0.2 consolidé | `426b92e`, `pkgs/spike-kodi22/ffmpeg9-patches/0001-v4l2-request-ffmpeg-9.0.2.patch` (25 fichiers, fuzz=0, 5 codecs `DRM_PRIME`) |
| Étude Claude (lecture seule) | `~/Téléchargements/Revue critique Kodi 22 FFmpeg 9 et NixOS 26.11 (export).md:9-41` |
| Branche de ce harnais | `spike/hevc-eperm-probe-20261225` depuis `8a2e7dd` |

Chaîne d'erreur relevée dans les sources locales (arbres
`ffmpeg-fuzz0-validate` = 6.1.6 patchée, `ff9-rebase-us` = 9.0.2 patchée) :

- **9.0.2** : `hevc/hevcdec.c:3378` `ff_hevc_output_frames()` pousse l'image
  dans `output_fifo` **avant** `start_frame` (`:3387`) ; `start_frame` appelle
  `ff_v4l2_request_reset_frame()` (`v4l2_request.c:67`, via
  `v4l2_request_hevc.c:457`) qui remet `AVDRMFrameDescriptor` à zéro ;
  `end_frame` (`:3505-3509`) échoue et **ne libère pas** l'image ;
  `receive_frame` (`:3855`,`:3893`) sert la file à l'appel suivant avec
  `nb_layers=0` → `CRendererDRMPRIME` l'écarte
  (`xbmc@d686683a…/RendererDRMPRIME.cpp:218,249`, cité par Claude).
- **6.1.6** : `hevcdec.c:3095` `start_frame`, puis `hevcdec.c:3376-3380`
  `end_frame` échoue et appelle `ff_hevc_unref_frame(s->ref, ~0)` : l'image
  est libérée.
- **Commun** : `MEDIA_REQUEST_IOC_QUEUE` (`v4l2_request.c:507` en 6.1.6,
  `:540` en 9.0.2) échoue en `EPERM` → log `phase=request_queue ... Operation
  not permitted (1)` (`:648` / `:681`), `ctx->failed = 1` définitif ;
  tout appel ultérieur rend `AVERROR_INVALIDDATA` sans ioctl (`:454` / `:487`).
  `@` `v4l2_request.c` ne diffère entre les deux versions que par
  `#include "libavutil/mem.h"` et `%d`→`%zu` (log debug AFBC), vérifié par
  `diff -u` : **l'écart A/B est entièrement dans `hevcdec.c`**.

Conséquence attendue (à confirmer sur matériel) : image figée pendant que
l'audio continue en 9.0.2, rétention temporaire et non fuite permanente,
récupération par fermeture/réouverture du contexte (STREAMOFF +
re-init).

## 2. Contenu du harnais (`tools/hevc-eperm-probe/`)

| Fichier | Rôle |
|---|---|
| `eperm_ioctl_shim.c` | `LD_PRELOAD` sur `ioctl` : injecte `EPERM` au N-ième `MEDIA_REQUEST_IOC_QUEUE` (défaut 10), trace `QUEUE` et `DRM_IOCTL_MODE_ADDFB2` horodatés |
| `gen_clips.sh` | génère les 2 clips HEVC Main 8 bits 60 images (sans / avec B-frames) + contrôle `ffprobe` |
| `verify_report.py` | vérifie mécaniquement A1, A2, A3 à partir de `kodi.log`, du log shim, du compte de fds Kodi et d'un extrait `dmesg` |
| `synthetic_probe.py` + `hevc-eperm-probe-template.c` | version synthétique x86 : extrait le **vrai** `v4l2_request_queue_decode()` de chaque version (méthode de `pkgs/ffmpeg-v4l2request/tests/test-v4l2-request-errors.py:18-45`), l'exécute avec le **vrai** shim `LD_PRELOAD`, et modélise uniquement la transition `output_fifo` vs `ff_hevc_unref_frame` |
| `Makefile` | `make shim`, `make synthetic` |

Variables du shim :

- `HEVC_EPERM_SHIM_QUEUE_N` (défaut `10`) : rang 1-based du `QUEUE` à faire échouer ;
- `HEVC_EPERM_SHIM_FD` (optionnel) : restreint l'injection à un fd ;
- `HEVC_EPERM_SHIM_LOG` : fichier de trace (une ligne par `QUEUE` et par `DRM_IOCTL_MODE_ADDFB2`) ;
- `HEVC_EPERM_SHIM_PHASE` : étiquette (`run1` / `reopen`) pour séparer la session d'échec de la réouverture ;
- `HEVC_EPERM_SHIM_SYNTHETIC=1` : réservé au harnais x86 sans noyau V4L2.

## 3. Résultat réel de l'exécution synthétique (local x86, sans matériel)

Commande exécutée dans le worktree `wt-hevc-eperm-probe` :

```bash
python3 tools/hevc-eperm-probe/synthetic_probe.py \
  --source-616 ../ffmpeg-fuzz0-validate/libavcodec/v4l2_request.c \
  --source-902 ../ff9-rebase-us/libavcodec/v4l2_request.c \
  --linux-headers /nix/store/ayar8fgcpaxzai7wq8f7jbgccqmj67fw-linux-headers-7.3/include \
  --out-dir ../hevc-eperm-local-run
```

Sortie réelle (2026-12-26, `RESULT=PASS` pour les deux variantes) :

| Métrique | 6.1.6 | 9.0.2 | Sens |
|---|---|---|---|
| `FAILED_AT` / `QUEUE_N` | 10 / 10 | 10 / 10 | EPERM au 10ᵉ `MEDIA_REQUEST_IOC_QUEUE` |
| `DELIVERED_OK` | 9 | 9 | 9 images servies avant l'échec |
| `EPERM_LINES` | 1 | 1 | **A1** : une seule ligne `phase=request_queue ... Operation not permitted (1)` |
| `QUEUE_AFTER_FAILURE` | 0 | 0 | **A2** : aucun nouvel ioctl `QUEUE` après `ctx->failed` (50 appels `AVERROR_INVALIDDATA`) |
| `shim_addfb2_after` | 0 | 0 | **A2** : aucun `DRM_IOCTL_MODE_ADDFB2` après EPERM (contrôle positif : 1 `AddFB2` avant) |
| `STALE_FRAMES` / `STALE_ZERO_LAYERS` | 0 / 0 | 51 / 51 | écart modélisé : `output_fifo` retenue avec `nb_layers=0` en 9.0.2 |
| `REOPEN_DELIVERED` / `CLOSES` | 9 / 2 | 9 / 2 | **A3** : reprise après `ff_v4l2_request_uninit()` + contexte neuf |

`verify_report.py` a aussi été exercé sur ces logs synthétiques (`A1=A2=A3=PASS`) :
cela valide le **harnais et le vérificateur**, pas le comportement matériel.

Clips générés et vérifiés localement par `gen_clips.sh` (ffmpeg 8.1.2 + libx265) :
`codec_name=hevc`, `profile=Main`, `pix_fmt=yuv420p`, `1280x720`, `nb_frames=60`,
`has_b_frames=0` (`hevc-main60-nob.h265.mp4`) et `has_b_frames=2`
(`hevc-main60-b.h265.mp4`).

**Limites explicites** : pas de bitstream HEVC décodé par `hevcdec.c`, pas de
driver `cedrus`/`vb2`, pas de DRM/Kodi, pas de mesure de `nb_layers` réel ni
de `DRM_IOCTL_MODE_ADDFB2` issu de `CRendererDRMPRIME`. La transition HEVC y
est un modèle calqué sur les lignes citées au §1.

## 4. Protocole A/B sur le banc `.23` (à exécuter par l'utilisateur)

### 4.1 Préparation commune (une fois)

```bash
# Sur le poste de travail : compiler le shim pour aarch64 (ou directement sur .23 avec cc).
# Exemple avec une toolchain aarch64 :
aarch64-unknown-linux-gnu-gcc -O2 -Wall -Wextra -shared -fPIC \
  tools/hevc-eperm-probe/eperm_ioctl_shim.c -ldl -o /root/hevc-eperm/libhevc_eperm_shim.so
# Alternative sur .23 (natif aarch64) :
#   cc -O2 -Wall -Wextra -shared -fPIC eperm_ioctl_shim.c -ldl -o libhevc_eperm_shim.so
scp /root/hevc-eperm/libhevc_eperm_shim.so root@.23:/root/hevc-eperm/

# Clips HEVC Main 8 bits ~60 images, deux variantes :
tools/hevc-eperm-probe/gen_clips.sh /root/hevc-eperm/clips \
  /nix/store/rr1fzxzzv5pnz5wm6yfcxinnwid64x71-ffmpeg-8.1.2-bin/bin/ffmpeg
scp /root/hevc-eperm/clips/hevc-main60-*.mp4 root@.23:/root/hevc-eperm/clips/
```

Sur `.23`, vérifier le décodage matériel nominal avant injection (contrôle
positif obligatoire) : une ligne `CDVDVideoCodecDRMPRIME::Open - using decoder`
et zéro `send packet failed` pour chaque clip, sinon l'EPERM ne prouve rien.

### 4.2 Variante A — FFmpeg 6.1.6 livrée (`8a2e7dd`)

Génération déployée `lzqlhm6p…` (inchangée) ; aucune modification de paquet.

```bash
ssh root@.23 '
  set -e
  LOG=/var/lib/kodi/.kodi/temp/kodi.log
  SHIMLOG=/root/hevc-eperm/shim-616.log
  : > "$SHIMLOG"
  FD_BEFORE=$(ls /proc/$(pidof kodi)/fd | wc -l)
  systemctl edit --stdin --drop-in=hevc-eperm-probe.conf kodi-gbm.service <<EOF
[Service]
Environment=LD_PRELOAD=/root/hevc-eperm/libhevc_eperm_shim.so
Environment=HEVC_EPERM_SHIM_QUEUE_N=10
Environment=HEVC_EPERM_SHIM_PHASE=run1
Environment=HEVC_EPERM_SHIM_LOG=$SHIMLOG
EOF
  systemctl daemon-reload
  systemctl restart kodi-gbm.service
  echo "FD_BEFORE=$FD_BEFORE"
'
```

Lancer la lecture de `hevc-main60-nob.h265.mp4` via JSON-RPC (port 8080,
utilisateur `kodi`, mot de passe lu **sur la carte** depuis
`/run/agenix/kodi-webserver-password`, jamais collé dans la commande), ou via
l'interface Kodi ; attendre la fin + 5 s ; copier `$LOG` et `$SHIMLOG`.

Puis fermeture / réouverture et reprise :

```bash
ssh root@.23 '
  SHIMLOG=/root/hevc-eperm/shim-616.log
  echo "HEVC_EPERM_REOPEN" >> /var/lib/kodi/.kodi/temp/kodi.log
  sed -i "s/HEVC_EPERM_SHIM_PHASE=run1/HEVC_EPERM_SHIM_PHASE=reopen/" \
    /etc/systemd/system/kodi-gbm.service.d/hevc-eperm-probe.conf
  systemctl daemon-reload
  systemctl restart kodi-gbm.service
  echo "FD_AFTER=$(ls /proc/$(pidof kodi)/fd | wc -l)"
  dmesg | tail -100 > /root/hevc-eperm/dmesg-after-616.log
'
```

Relire le même clip ; copier les logs ; **puis retirer le drop-in** :
`systemctl revert kodi-gbm.service && systemctl daemon-reload && systemctl restart kodi-gbm.service`.

### 4.3 Variante B — FFmpeg 9.0.2 spike (`426b92e`)

Même procédure, avec la génération Kodi 22 / FFmpeg 9.0.2 construite depuis
`426b92e` (`pkgs/spike-kodi22/ffmpeg9-patches/0001-v4l2-request-ffmpeg-9.0.2.patch`)
et `SHIMLOG=/root/hevc-eperm/shim-902.log` ; exécuter **les deux clips**
(`hevc-main60-nob.h265.mp4` puis `hevc-main60-b.h265.mp4`, en sessions
séparées avec `$SHIMLOG` vidé entre les deux) afin de couvrir les deux chemins
`hevcdec.c`. Ne pas modifier les paquets livrés ni la branche
`spike/kodi22-ffmpeg9-rebase-20261225`.

### 4.4 Assertions et vérification

Pour chaque combinaison (variante × clip), après collecte des logs :

```bash
python3 tools/hevc-eperm-probe/verify_report.py \
  --kodi-log kodi-616-nob.log --shim-log shim-616-nob.log \
  --queue-n 10 --fd-before 42 --fd-after 42 \
  --dmesg-after dmesg-after-616.log
```

Remplacer `42` par les valeurs réelles `FD_BEFORE` / `FD_AFTER` relevées sur
`.23`. Contrôles bruts équivalents :

1. **A1 — une seule ligne EPERM** :
   `grep -c 'phase=request_queue.*Operation not permitted (1)' kodi-*.log` = `1`
   et `grep -c 'result=EPERM' shim-*.log` = `1`, au rang `n=10`.
2. **A2 — pas de `AddFB2` post-échec ni boucle send/receive sans nouveaux paquets** :
   dans la phase `run1` (avant `HEVC_EPERM_REOPEN`), zéro
   `DRM_IOCTL_MODE_ADDFB2` après la ligne `result=EPERM`, zéro nouveau
   `MEDIA_REQUEST_IOC_QUEUE`, une seule ligne `hardware accelerator failed to
   decode picture`, zéro `AddFB2` dans `kodi.log` après l'EPERM.
3. **A3 — reprise après fermeture/réouverture** : `FD_AFTER == FD_BEFORE` ;
   lecture du même clip réussie (lignes `using decoder`, pas de `send packet
   failed`) ; zéro nouvel avertissement `vb2`/`cedrus` dans `dmesg` :
   `grep -Eic '(vb2|cedrus).*(warn|error|fail)' dmesg-after-*.log` = `0`.

### 4.5 Grille d'interprétation (à remplir par l'utilisateur)

| Variante / clip | A1 | A2 | A3 | Image figée observée ? | Conclusion |
|---|---|---|---|---|---|
| 6.1.6 / sans B | à mesurer | à mesurer | à mesurer | à mesurer | — |
| 6.1.6 / avec B | à mesurer | à mesurer | à mesurer | à mesurer | — |
| 9.0.2 / sans B | à mesurer | à mesurer | à mesurer | à mesurer | — |
| 9.0.2 / avec B | à mesurer | à mesurer | à mesurer | à mesurer | — |

- Si A1/A2/A3 passent et que « image figée » n'apparaît que sur 9.0.2 :
  régression amont `hevcdec.c` confirmée sur matériel, rétention temporaire
  (pas de fuite permanente si A3 passe).
- Si « image figée » apparaît aussi sur 6.1.6 : l'écart `hevcdec.c` seul
  n'explique pas le symptôme ; chercher côté `CRendererDRMPRIME` / Kodi.
- Si A2 échoue (nouveaux `QUEUE` ou `AddFB2` après EPERM) : `ctx->failed` ou
  le garde Kodi n'a pas tenu ; investiguer `v4l2_request.c:487`/`:681` et
  `RendererDRMPRIME.cpp:218,249`.

## 5. Sécurité et nettoyage

- Aucune modification des paquets livrés (`8a2e7dd`), de la branche
  `spike/kodi22-ffmpeg9-rebase-20261225` (`426b92e`) ni des secrets.
- Le drop-in systemd est temporaire : `systemctl revert kodi-gbm.service`
  après chaque essai ; supprimer `/root/hevc-eperm/` à la fin.
- Le shim n'injecte qu'un seul `EPERM` par processus ; il ne contourne aucun
  contrôle d'accès et ne touche pas aux autres ioctls.
