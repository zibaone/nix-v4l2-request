# Projet — switch de rafraîchissement 50/60 Hz dans Kodi GBM

> **Statut** : proposé, non implémenté. **Date** : 2026-11-28.
> **Cible** : Kodi 21.3 patché (`nix-v4l2-request`), kiosque GBM sur meson GXL/lima.
> **But** : que Kodi bascule le mode d'affichage en 50 Hz pour les flux 50 fps
> et en 60 Hz pour le reste (`adjustrefreshrate`), sans crash EGL.

## 1. Symptôme mesuré (N5, 2026-11-28)

- `videoscreen.resolution = 29` (1920x1080p) ne change que le **format GUI** :
  le log dit `GUI format 1920x1080, Display 1920x1080i @ 50.000000 Hz`. Le mode
  d'affichage reste celui du DRM courant (imposé par le `video=` noyau).
- Le réglage « Refresh rate » n'est pas exposé au JSON-RPC :
  `Settings.GetSettingValue("videoscreen.refreshrate")` → `Invalid params`
  (le réglage existe dans l'UI : options `50.00`/`59.94`/`60.00`, valeur
  `DESKTOP` ; son identifiant réel reste à confirmer dans l'arbre 21.3).
- Le changement de mode **à chaud** casse : `eglSwapBuffers failed
  (EGL_BAD_ALLOC)` → SIGABRT, mode resté 60 Hz (mesure du 2026-11-28 ; le
  kiosque redémarre, l'écran revient en 60p).
- Le 50 Hz fixe ne coûte rien (50,2 flips/s, CPU identique) : le problème est
  uniquement le **choix** et le **changement** de mode.

## 2. Causes probables (à confirmer dans l'arbre Kodi 21.3)

1. **Sélection du mode** : `CDisplaySettings::GetCurrentResolution()` (le
   `videoscreen.resolution`) alimente le rendu GUI, mais la fenêtre GBM
   (`CWinSystemGbm::CreateNewWindow`) part du mode DRM courant ;
   `CDRM::SetMode(const RESOLUTION_INFO &)` retrouve le `drmModeModeInfo` via
   `GetMode(mode.strMode)`, et le `strMode` (« 1920x1080 @ 50.00 ») ne correspond
   pas au `mode->name` DRM (« 1920x1080 » / « 1920x1080i ») — le `SetMode`
   échoue silencieusement et le mode courant est conservé.
2. **Switch à chaud** : `CWinSystemGbm::SetDisplayMode()` change le CRTC mais la
   surface GBM/EGL n'est pas recréée ; le `eglSwapBuffers` suivant renvoie
   `EGL_BAD_ALLOC` sur lima/Mesa et le processus abandonne. Le patch 0003 de
   `nix-v4l2-request` traite une fuite de fence au même endroit, pas ce cas.

## 3. Correctifs proposés

Deux correctifs indépendants ; le second n'est utile que si le premier marche.

1. **Mode d'affichage** : faire que `CDRM::SetMode()` retrouve le mode par ses
   timings (largeur, hauteur, `vrefresh`, **et le drapeau interlace**) au lieu du
   `strMode`, et que le `videoscreen.resolution` sélectionne réellement le mode
   CRTC au démarrage (pas seulement le format GUI). Variante minimale : exposer
   le réglage « Refresh rate » au JSON-RPC pour pouvoir le forcer, puis corriger
   `GetMode`.
2. **Switch EGL** : dans `CWinSystemGbm::SetDisplayMode()`, détruire/recréer la
   surface GBM et le contexte EGL après le changement de CRTC (ou différer le
   changement au prochain `eglSwapBuffers`), pour que lima/Mesa ne voie jamais
   une surface dont le mode a changé sous elle.

Le point 2 seul ne suffit pas (le mode n'est pas sélectionné) ; le point 1 seul
suffit pour un 50 Hz **fixe** au boot (cf. le projet noyau
`nixelec-meson64/docs/projet-1080p50-video-cmdline.md`). Le switch dynamique
n'a de valeur que pour le contenu mixte 50/60.

## 4. Implémentation

**Fichiers**
- Créer : `pkgs/kodi/patches/0006-gbm-display-mode-selection.patch` (point 1).
- Créer : `pkgs/kodi/patches/0007-gbm-recreate-surface-on-mode-change.patch` (point 2).
- Modifier : `pkgs/kodi/default.nix` (la liste `patches`, si elle est explicite —
  vérifier comment 0001..0005 y sont référencés).
- Test : `checks.kodi-closure` / le test d'éval existant ; pas de test unitaire
  Kodi dans ce dépôt, la validation est sur la box.

**Tâches**

1. Récupérer l'arbre Kodi 21.3 utilisé par le paquet (`nix build`/`nix develop`
   ou le tarball amont) et confirmer les deux causes ci-dessus (grep
   `GetMode`, `SetDisplayMode`, `eglSwapBuffers`).
2. Écrire le patch 0006 (sélection du mode) ; le tester d'abord **sans** le
   switch dynamique, en forçant le 1080p50 au démarrage.
3. Écrire le patch 0007 (recréation de surface) ; tester le passage 50 → 60 →
   50 par le réglage Kodi (`Settings.SetSettingValue` du réglage de refresh).
4. Activer `adjustrefreshrate=1` (le kiosque le désactive : `adjustrefreshrate=0`
   dans le profil) et vérifier le comportement sur un flux 50 fps puis 60 fps.
5. Construire et déployer sur la N5 (CI ARM ≈ 1 h par itération ; le Kodi est le
   gros poste, ne pas promettre plus court).

**Vérification**
- 288410 (50 fps) → `Display 1920x1080 @ 50` ; `drm_vblank_event` ≈ 50,2/s.
- YouTube 60 fps → `Display 1920x1080 @ 60` ; ≈ 60,1/s.
- Aucun `EGL_BAD_ALLOC`, aucun `SIGABRT`, aucun redémarrage du kiosque.
- CPU dans la même enveloppe que la mesure fixe (≈ 61 % + 5,5 %).

## 5. Critères d'acceptation

- [ ] Le mode change réellement (pas seulement le format GUI) sur demande.
- [ ] Le switch à chaud 50 ↔ 60 ne crashe pas et ne redémarre pas Kodi.
- [ ] `adjustrefreshrate=1` choisit 50 pour le 50 fps et 60 pour le 60 fps.
- [ ] Le 60p par défaut et le 50p fixe restent disponibles (réglages manuels).
- [ ] Aucune régression sur le décodeur DRMPRIME ni sur le rendu lima.

## 6. Risques et limites

- **Partagé avec `nixelec-sunxi64`** : le Kodi de `nix-v4l2-request` sert les
  deux familles. Les patches 0006/0007 touchent GBM/EGL, donc à la fois lima
  (N5) et panfrost/llvmpipe (H618). La CI de ce dépôt ne fait que l'éval et la
  closure (pas de matériel) : **tester les deux familles** avant merge, comme
  pour le patch 0003 (né du panfrost).
- **Kodi/Mesa** : toucher au chemin de changement de mode est risqué (noir,
  crash, fuite) ; il faut un retour arrière simple (patch désactivable, mode
  fixe conservé).
- **Amont** : ces correctifs sont des candidats amont Kodi (`xbmc`) ; les garder
  petits et documentés pour une soumission.
- **Valeur** : le gain n'existe que pour le contenu mixte. Si tout l'usage est
  IPTV 50 fps, le mode fixe (projet noyau) suffit et ce chantier peut rester
  dormant.

## 7. Références

- Comportement mesuré : `docs/fenetrage-kodi-gbm.md`, section « Modes d'affichage ».
- Mesures détaillées : couche privée, `docs/diagnostics/n5-perf-couches-20261128.md` §11.2.
- Projet noyau associé : `nixelec-meson64/docs/projet-1080p50-video-cmdline.md`.
- Le switch à chaud est déjà connu comme cassé (SIGABRT) ; ne pas activer
  `adjustrefreshrate=1` en production avant le patch 0007.
