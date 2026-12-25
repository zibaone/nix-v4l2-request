# SWIG 4.5.1 pour le spike Kodi 22 uniquement.
# Recette identique a `pkgs/by-name/sw/swig/package.nix` de nixpkgs
# c8885d2a398f53541d10ffc942829889bb43c941 (26.11), où `swig.version`
# vaut 4.5.1 contre 4.4.1 dans le pin partage cd4ea8d5.
# Hash SRI verifie : `nix hash convert --hash-algo sha256 --to sri
# "sha256:$(nix-prefetch-url --unpack https://github.com/swig/swig/archive/refs/tags/v4.5.1.tar.gz)"`
# = sha256-4E27t+ut0XGqiu0pEi8mo/rfDdT2Rb2jaiSu1xufZfU= .
{
  lib,
  stdenv,
  fetchFromGitHub,
  autoconf,
  automake,
  libtool,
  bison,
  pcre2,
}:

stdenv.mkDerivation (finalAttrs: {
  pname = "swig";
  version = "4.5.1";

  src = fetchFromGitHub {
    owner = "swig";
    repo = "swig";
    tag = "v${finalAttrs.version}";
    hash = "sha256-4E27t+ut0XGqiu0pEi8mo/rfDdT2Rb2jaiSu1xufZfU=";
  };

  # Nécessaire pour trouver pcre2-config de la cible sans polluer
  # nativeBuildInputs (risque d'échec de liaison en compilation croisée).
  env.PCRE2_CONFIG = "${pcre2.dev}/bin/pcre2-config";
  strictDeps = true;
  nativeBuildInputs = [
    autoconf
    automake
    libtool
    bison
  ];
  buildInputs = [ pcre2 ];

  configureFlags = [ "--without-tcl" ];

  # La documentation ccache exige yodl.
  postPatch = ''
    sed -i '/man1/d' CCache/Makefile.in
  '';

  preConfigure = ''
    ./autogen.sh
  '';

  enableParallelBuilding = true;

  __structuredAttrs = true;

  meta = {
    changelog = "https://github.com/swig/swig/blob/${finalAttrs.src.rev}/CHANGES.current";
    description = "Interface compiler that connects C/C++ code to higher-level languages";
    homepage = "https://swig.org/";
    license = lib.licenses.gpl3Plus;
    maintainers = with lib.maintainers; [ hythera ];
    mainProgram = "swig";
    platforms = with lib.platforms; linux ++ darwin;
  };
})
