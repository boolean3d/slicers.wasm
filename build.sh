#!/bin/bash
# Builds one slicer for the browser from this repository, from scratch:
#   bash build.sh bambu|orca|prusa|snapmaker|anycubic|elegoo|creality <work dir> [jobs] [--only wx|bambu|link]
# Run again on the same work dir, it rebuilds only what changed (each tree is updated in place, file by file; the build
# folders are kept; compiles go through ccache in <work dir>/ccache). --only skips the steps for what did not change,
# on a work dir an earlier full run built:
#   --only wx     only patches/wxwidgets.patch (or the port's wxwidgets-* folders) changed: wx, then the slicer
#                 (the objects that include a changed wx header) and the final link
#   --only bambu  only the slicer's own patches (or browser-build/) changed: no wx, no libraries; the slicer and the link
#                 (any app: "bambu" means the slicer's source, whichever slicer it is)
#   --only link   nothing compiled changed (page scripts, resources, presets): the final step only (the link runs on
#                 every run, so resources and presets are always packed in)
# RESUME, when set, is passed to the wx build: RESUME=0 builds Bambu Studio's wx from nothing (its build folder is kept
# by default); for the apps whose wx script has RESUME, RESUME=1 keeps theirs (theirs start from nothing by default).
# snapmaker, anycubic, elegoo and creality are printer makers' own OrcaSlicer forks (Snapmaker Orca, Anycubic Slicer Next,
# ElegooSlicer, Creality Print): built as OrcaSlicer is, each from its own folder here; ElegooSlicer and Creality Print on wx 3.3.
# Needs Docker, git, curl, unzip and about 40 GB free in <work dir>. Takes about an hour on 24 cores.
# The work dir ends up laid out as the build expects it inside the container (mounted at /w):
#   /w/browser-port  this repository's bambu-studio/, orcaslicer/ or prusaslicer/ folder (browser-build/, shared/,
#                 wxwidgets-opengl/, wxwidgets-web/, wxwidgets-drawing/, patches/)
#   /w/owx        wxWidgets (OrcaSlicer's fork) with patches/wxwidgets.patch; for PrusaSlicer /w/pwx, PrusaSlicer's own
#                 wxWidgets 3.2 fork with prusaslicer/patches/wxwidgets.patch
#   /w/bambu, /w/orca or /w/prusa   the slicer's own source at its release tag (+ patches/bambu-studio.patch or orcaslicer.patch)
#   /w/eng or /w/eng-orca the Muon3D slicer engine at its pinned commit with patches/muon3d-engine.patch (PrusaSlicer builds
#                 its own slicing core and takes only the engine's library scripts, unchanged)
#   /w/ow         the engine's third-party libraries, built by the engine's own scripts
#   /w/gdeps      the GUI-only libraries (OpenSSL, curl, OpenCV, Draco; libharu and FFmpeg for Bambu Studio)
#   /w/occt       OCCT 7.6.0 for Bambu Studio's and OrcaSlicer's STEP import (shared/occt/build-occt.sh; seen in the
#                 container as /occt); PrusaSlicer
#                 builds its own pinned OCCT 7.6.1 into /w/prefix-occt, and its other libraries into the same /w/ow
# Output: <out>/<program>.{html,js,wasm,data} (program = bambustudio, orcaslicer or prusaslicer), wxwebview-sw.js,
# resources/ (out = /w/bgui; PrusaSlicer /w/pgui/prusa/src);
# package/package.mjs then makes the files a web host serves.
set -euo pipefail
ONLY=; ARGS=()
while [ $# -gt 0 ]; do case $1 in --only) [ $# -ge 2 ] || { echo "--only wx, bambu or link"; exit 2; }; ONLY=$2; shift 2 ;; --only=*) ONLY=${1#--only=}; shift ;; *) ARGS+=("$1"); shift ;; esac; done
set -- "${ARGS[@]}"
case $ONLY in ''|wx|bambu|link) ;; *) echo "--only wx, bambu or link"; exit 2 ;; esac
APP=${1:?bambu, orca, prusa, snapmaker, anycubic, elegoo or creality}; W=$(mkdir -p "${2:?work dir}" && cd "$2" && pwd); JOBS=${3:-24}
# step <name>: does this run do that step? (wx: the wx tree and library; src: the slicer's and engine's trees; libs: the
# libraries built once; every run ends with the slicer's own build, which recompiles only what changed, and the link)
step() { case $ONLY:$1 in :*|wx:wx|bambu:src) return 0 ;; *) return 1 ;; esac; }
HERE=$(cd "$(dirname "$0")" && pwd)
WX_URL=https://github.com/SoftFever/Orca-deps-wxWidgets.git; WX_COMMIT=139e4f2; WX_DIR=owx
# Orca's wx 3.3 port (branch v3.3.2): ElegooSlicer and Creality Print build on it
WX33_COMMIT=5b7e8c0cde; ORCA_ENG=cdd8195
# BASE: the program each is built as (orca = an OrcaSlicer tree); SRC_PATCH: this repository's changes to the slicer's source;
# PROG: the program's file name; BUNDLE_ENV: where the program finds its presets bundle; WX_ENV: where its wx build goes
BASE=$APP; SRC_PATCH=; PROG=; BUNDLE_ENV=; WX_ENV=; TARGET=${APP}_app
case $APP in
  bambu) FOLDER=bambu-studio; SRC_URL=https://github.com/bambulab/BambuStudio.git; SRC_TAG=${SLICER_TAG:-v02.09.02.62}; SRC_DIR=bambu; ENG_DIR=eng
         ENG_COMMIT=adaee71fcc81a851075867792bacd234d6bede35; OUT=bgui; SRC_PATCH=bambu-studio.series; PROG=bambustudio ;;
  orca)  FOLDER=orcaslicer; SRC_URL=https://github.com/OrcaSlicer/OrcaSlicer.git; SRC_TAG=v2.3.2; SRC_DIR=orca; ENG_DIR=eng-orca
         ENG_COMMIT=$ORCA_ENG; OUT=bgui; SRC_PATCH=orcaslicer.patch; PROG=orcaslicer ;;
  prusa) FOLDER=prusaslicer; SRC_URL=https://github.com/prusa3d/PrusaSlicer.git; SRC_TAG=version_2.9.6; SRC_DIR=prusa; ENG_DIR=eng
         ENG_COMMIT=adaee71fcc81a851075867792bacd234d6bede35; OUT=pgui/prusa/src
         WX_URL=https://github.com/prusa3d/wxWidgets.git; WX_COMMIT=5462e7d7cf; WX_DIR=pwx ;;
  snapmaker) FOLDER=snapmaker-orca; SRC_URL=https://github.com/Snapmaker/OrcaSlicer.git; SRC_TAG=v2.4.0; SRC_DIR=orca; ENG_DIR=eng-orca
         ENG_COMMIT=$ORCA_ENG; OUT=bgui; BASE=orca; TARGET=orca_app; SRC_PATCH=snapmaker-orca.patch; PROG=snapmakerorca ;;
  # Anycubic Slicer Next has no release tags of its own (its vX tags are OrcaSlicer's): the product is this commit of its
  # develop branch. It also builds Anycubic's open-plugins (develop, at its commit).
  anycubic) FOLDER=anycubic-slicer-next; SRC_URL=https://github.com/ANYCUBIC-3D/AnycubicSlicerNext.git
         SRC_TAG=987a3c2bf9ed13934137326bfd522896c70e5101; SRC_DIR=orca; ENG_DIR=eng-orca; ENG_COMMIT=$ORCA_ENG; OUT=bgui; BASE=orca
         TARGET=orca_app; SRC_PATCH=anycubic-slicer-next.patch; PROG=anycubicslicer
         BUNDLE_ENV="-e B3D_ROOT=/anycubic -e B3D_PRODUCT=AnycubicSlicerNext"
         OP_URL=https://github.com/ANYCUBIC-3D/open-plugins.git; OP_COMMIT=e3bdacc1a11bf925760abcc8b022005780363db6 ;;
  elegoo) FOLDER=elegooslicer; SRC_URL=https://github.com/elegooofficial/ElegooSlicer.git; SRC_TAG=v1.5.3.5; SRC_DIR=orca
         ENG_DIR=eng-orca; ENG_COMMIT=$ORCA_ENG; OUT=bgui; BASE=orca; TARGET=orca_app; SRC_PATCH=elegooslicer.patch; PROG=elegooslicer
         BUNDLE_ENV="-e B3D_ROOT=/elegoo -e B3D_PRODUCT=ElegooSlicer"; WX_COMMIT=$WX33_COMMIT ;;
  creality) FOLDER=crealityprint; SRC_URL=https://github.com/CrealityOfficial/CrealityPrint.git; SRC_TAG=v7.3.0; SRC_DIR=cp
         ENG_DIR=eng; ENG_COMMIT=$ORCA_ENG; OUT=bgui; BASE=orca; TARGET=orca_app; SRC_PATCH=crealityprint.patch; PROG=crealityprint
         WX_COMMIT=$WX33_COMMIT; WX_DIR=owx33; WX_ENV="-e SRCTREE=owx33 -e BDIR=bwx33 -e PFX=/w/prefix33" ;;
  *) echo "bambu, orca, prusa, snapmaker, anycubic, elegoo or creality"; exit 1 ;;
esac
ENG_URL=https://github.com/Muon-3D/muon3d-slicer-engine.git
# The build image is named by its Dockerfile's content: a changed Dockerfile makes (and uses) a new image.
IMAGE=b3d-emsdk:6.0.10-$(sha256sum "$HERE/docker/Dockerfile" | cut -c1-12)
cd "$W"
docker image inspect $IMAGE > /dev/null 2>&1 || docker build -t $IMAGE "$HERE/docker"
# BUILD_CAP: docker limits for a shared machine, e.g. BUILD_CAP="--memory=10g --memory-swap=10g --cpus=12"
# Every compile goes through ccache (emcc's EM_COMPILER_WRAPPER: the build's own command lines stay as they were, so a
# build folder made before keeps its objects), its cache in the work dir: a wx build folder started again, or a non-PCH
# file whose header got a new time without new bytes, then costs cache reads instead of compiles. Files compiled with a
# precompiled header (Bambu Studio's GUI, SLIC3R_PCH) are not cached by it (ccache would need -Xclang -fno-pch-timestamp,
# a change of every command line); for those the saving is the kept build folder and the headers left untouched. The emscripten cache (system and
# port libraries emcc makes on first use) lives in a docker volume per image, filled from the image the first time, at
# the same path as in the image, so nothing compiled against it changes.
CCACHE_ENV="-e EM_COMPILER_WRAPPER=ccache -e CCACHE_DIR=/w/ccache -e CCACHE_MAXSIZE=${CCACHE_MAXSIZE:-10G}
  -e CCACHE_SLOPPINESS=pch_defines,include_file_mtime,include_file_ctime"
EMCACHE_VOL="-v ${IMAGE/:/-}-emcache:/emsdk/upstream/emscripten/cache"
run() { docker run --rm ${BUILD_CAP:-} -e JOBS=$JOBS ${RESUME:+-e RESUME=$RESUME} $CCACHE_ENV $EMCACHE_VOL "$@" -v "$W":/w -w /w $IMAGE bash -c "$CMD" < /dev/null; }
# --only works on what an earlier full run built
if [ -n "$ONLY" ] && { [ ! -d "${OUT%%/*}" ] || [ ! -d $WX_DIR ] || [ ! -d $SRC_DIR ] || [ ! -f ow/deps-ok ]; }; then
  echo "--only $ONLY: $W has no earlier full build of $APP (${OUT%%/*}, $WX_DIR, $SRC_DIR, ow/deps-ok); run without --only first" >&2; exit 2
fi

# Sources, at their pins, with this repository's changes.
# stamp: what a tree was made from (a pin and the patches to it); aside: a tree set aside as <dir>.old
stamp() { { echo "$1"; shift; for p in "$@"; do [ -e "$p" ] && find "$p" -type f | sort | xargs cat; done; } 2>/dev/null | sha256sum | cut -c1-16; }
aside() { CMD="[ ! -e /w/$1 ] || { rm -rf /w/$1.old; mv /w/$1 /w/$1.old; }"; run; }
# This repository's folder for the app, as /w/browser-port (the container sees only /w). Only files whose bytes changed are
# copied (rsync -c), so the rest keep their times: a fresh copy each run gave every shim header a new time and recompiled
# all of the GUI (~20 min) for a one-file change. Files earlier runs left in there as root are handed back first.
CMD="[ ! -e /w/browser-port ] || chown -R $(id -u):$(id -g) /w/browser-port"; run
rsync -rlc --delete "$HERE/$FOLDER/" browser-port/
# PrusaSlicer's GUI libraries OpenSSL and curl are built by the same script as Bambu Studio's
if [ $APP = prusa ]; then cp "$HERE/bambu-studio/browser-build/build-gui-libraries.sh" browser-port/browser-build/; fi
# in_place <dir> <fn>: <dir> made again beside it (<dir>.next, from <dir>'s own commit, then <fn> <dir>.next applies this
# repository's changes) and only the files whose bytes differ copied over, so every other file keeps its time and the
# build recompiles only what the changed patches touch (setting a whole tree aside recompiled all of Bambu Studio, ~30
# min, for a one-file patch). A file the new patches remove is removed. Submodules are left as they are.
in_place() {
  local d=$1
  rm -rf $d.next && git clone -q --no-checkout $d $d.next && git -C $d.next checkout -q "$(git -C $d rev-parse HEAD)"
  $2 $d.next
  # -z: names as they are (Bambu has non-ASCII ones); a submodule (mode 160000) is not a file to compare, nor is a file
  # the patches delete (still in git's index; rsync stopped on it)
  files() { (cd $d.next && { git ls-files -z --stage | while IFS= read -r -d '' l; do f=${l#*$'\t'}
                               [ "${l%% *}" = 160000 ] || { [ ! -e "$f" ] && [ ! -L "$f" ]; } || printf '%s\0' "$f"; done
                             git ls-files -z --others --exclude-standard; }); }
  local c; c=$(files | rsync -lc --from0 --out-format=%n --files-from=- $d.next/ $d/ | wc -l)
  (cd $d.next && git ls-files -z --deleted) | while IFS= read -r -d '' f; do rm -f "$d/$f"; done
  # prune (wx): a file outside git the new tree no longer has (a port file since removed) goes too, as a fresh tree lacks it
  [ "${3:-}" != prune ] || (cd $d && git ls-files -z --others --exclude-standard) |
    while IFS= read -r -d '' f; do [ -e "$d.next/$f" ] || [ -L "$d.next/$f" ] || { rm -f "$d/$f"; echo "$d: $f removed"; }; done
  local n; n=$(files | rsync -lcn --from0 --out-format=%n --files-from=- $d.next/ $d/ | wc -l)
  [ "$n" = 0 ] || { echo "$d: $n files still differ after the copy" >&2; exit 3; }
  rm -rf $d.next; echo "$d: $c files changed"
}
# wxWidgets carries a stamp too (its commit and patches/wxwidgets.patch). Same commit, another patch: the tree is brought to
# the new patch in place (in_place, with the port's backends and the glcanvas.h edit build-wxwidgets.sh makes, so the
# files that script writes compare equal); another commit sets the tree aside and makes it again. build-wxwidgets.sh keeps
# its build folder and installs only changed files, and the slicer's objects follow wx's headers by their dependency files.
# (the port's wxwidgets-* folders too: build-wxwidgets.sh copies them into the tree, so they are part of what wx is built from)
WX_STAMP="$WX_COMMIT $(stamp "$WX_COMMIT" "$HERE/$FOLDER/patches/wxwidgets.patch" "$HERE/$FOLDER"/wxwidgets-opengl "$HERE/$FOLDER"/wxwidgets-web "$HERE/$FOLDER"/wxwidgets-drawing)"
# --only bambu or link link the wx that was built last: it must be built from today's wx patch (<wx dir>.built is
# written after each wx build; it differs when the patch changed since, or a run stopped between the wx tree and its build)
if [ -n "$ONLY" ] && [ "$ONLY" != wx ] && [ "$(cat $WX_DIR.built 2>/dev/null)" != "$WX_STAMP" ]; then
  echo "--only $ONLY: wx in $W is not built from today's patches/wxwidgets.patch; run with --only wx or without --only" >&2; exit 2
fi
wx_changes() {  # dir: patches/wxwidgets.patch, then what build-wxwidgets.sh puts in the tree
  git -C $1 apply --whitespace=nowarn "$HERE/$FOLDER/patches/wxwidgets.patch"
  local p=browser-port f
  for f in $p/wxwidgets-opengl/include/wx/wasm/glcanvas.h $p/wxwidgets-web/include/wx/wasm/*.h; do [ -f "$f" ] && cp "$f" $1/include/wx/wasm/; done
  for f in $p/wxwidgets-opengl/src/wasm/glcanvas.cpp $p/wxwidgets-web/src/wasm/*.cpp $p/wxwidgets-drawing/src/wasm/graphics.cpp; do [ -f "$f" ] && cp "$f" $1/src/wasm/; done
  grep -q WXWASM $1/include/wx/glcanvas.h || sed -i 's|^#elif defined(__WXQT__)$|#elif defined(__WXWASM__)\n    #include "wx/wasm/glcanvas.h"\n#elif defined(__WXQT__)|' $1/include/wx/glcanvas.h
}
if step wx && [ -d $WX_DIR ] && [ "$(cat $WX_DIR.stamp 2>/dev/null)" != "$WX_STAMP" ] && [ "$(cut -d' ' -f1 $WX_DIR.stamp 2>/dev/null)" = "$WX_COMMIT" ] &&
   git -C $WX_DIR rev-parse -q --verify HEAD > /dev/null; then
  echo "wx: $WX_DIR has another patch; changed files only"
  CMD="chown -R $(id -u):$(id -g) /w/$WX_DIR"; run
  in_place $WX_DIR wx_changes prune; echo "$WX_STAMP" > $WX_DIR.stamp
fi
if step wx && [ -d $WX_DIR ] && [ "$(cat $WX_DIR.stamp 2>/dev/null)" != "$WX_STAMP" ]; then echo "wx: $WX_DIR is not today's; set aside"; aside $WX_DIR; fi
if [ ! -d $WX_DIR ]; then
  git clone -q $WX_URL $WX_DIR && git -C $WX_DIR checkout -q $WX_COMMIT && git -C $WX_DIR apply --whitespace=nowarn "$HERE/$FOLDER/patches/wxwidgets.patch"
  echo "$WX_STAMP" > $WX_DIR.stamp
fi
# wxWidgets' submodules: its configure checks for them (3rdparty/catch) and build-wx.sh uses its own libpng and libjpeg.
[ -f $WX_DIR/3rdparty/catch/include/catch.hpp ] || git -C $WX_DIR submodule update -q --init --depth 1
# at a tag, or at a commit (a full one) when the maker tags no releases
at() {  # url ref dir
  if [[ $2 =~ ^[0-9a-f]{40}$ ]]; then git init -q $3 && git -C $3 fetch -q --depth 1 $1 $2 && git -C $3 checkout -q FETCH_HEAD
  else git clone -q --depth 1 --branch $2 $1 $3; fi
}
# A work dir from an earlier release is brought to this one: each tree carries a stamp of what it was made from (its tag
# or commit and this repository's patches to it); a tree whose stamp differs is set aside as <dir>.old and made again,
# and the build folder with it, so nothing compiled against the old source is linked in.
SRC_STAMP="$SRC_TAG $(stamp "$SRC_TAG" "$HERE/$FOLDER/patches/$SRC_PATCH")"
ENG_STAMP="$ENG_COMMIT $(stamp "$ENG_COMMIT" "$HERE/$FOLDER/patches/muon3d-engine.patch")"
# --only wx or link leave the slicer's trees as they are: they must already be today's patches
if [ -n "$ONLY" ] && [ "$ONLY" != bambu ] && { [ "$(cat $SRC_DIR.stamp 2>/dev/null)" != "$SRC_STAMP" ] ||
     { [ $APP != prusa ] && [ "$(cat $ENG_DIR.stamp 2>/dev/null)" != "$ENG_STAMP" ]; }; }; then
  echo "--only $ONLY: the slicer's source in $W is not today's patches; run with --only bambu or without --only" >&2; exit 2
fi
# Same tag, other patches (a patch added or changed): the tree is brought to them in place (in_place, above). Another tag
# still sets the tree and the build folder aside.
apply_patches() {  # dir
  if [ -d "$HERE/$FOLDER/patches/$SRC_PATCH" ]; then
    # a series: one patch per file, applied in the order of its "series" file; the first that no longer applies stops the build by name
    while read -r p; do
      git -C $1 apply --whitespace=nowarn "$HERE/$FOLDER/patches/$SRC_PATCH/$p" ||
        { echo "PATCH NO LONGER APPLIES: $FOLDER/patches/$SRC_PATCH/$p (on $SRC_TAG)" >&2; rm -rf $1; exit 3; }
    done < "$HERE/$FOLDER/patches/$SRC_PATCH/series"
  elif [ -n "$SRC_PATCH" ]; then git -C $1 apply --whitespace=nowarn "$HERE/$FOLDER/patches/$SRC_PATCH"; fi
}
if step src && [ -d $SRC_DIR ] && [ "$(cat $SRC_DIR.stamp 2>/dev/null)" != "$SRC_STAMP" ] && [ "$(cut -d' ' -f1 $SRC_DIR.stamp 2>/dev/null)" = "$SRC_TAG" ] &&
   git -C $SRC_DIR rev-parse -q --verify HEAD > /dev/null; then
  echo "source: $SRC_DIR has other patches; changed files only"
  in_place $SRC_DIR apply_patches; echo "$SRC_STAMP" > $SRC_DIR.stamp
fi
if step src && [ -d $SRC_DIR ] && [ "$(cat $SRC_DIR.stamp 2>/dev/null)" != "$SRC_STAMP" ]; then echo "source: $SRC_DIR is not $SRC_TAG with today's patches; set aside"; aside $SRC_DIR; aside ${OUT%%/*}; fi
if step src && [ -d $ENG_DIR ] && [ $APP != prusa ] && [ "$(cat $ENG_DIR.stamp 2>/dev/null)" != "$ENG_STAMP" ]; then echo "engine: $ENG_DIR is not today's; set aside"; aside $ENG_DIR; aside ${OUT%%/*}; fi
if [ ! -d $SRC_DIR ]; then
  at $SRC_URL $SRC_TAG $SRC_DIR
  apply_patches $SRC_DIR
  echo "$SRC_STAMP" > $SRC_DIR.stamp
fi
if [ $APP = anycubic ] && [ ! -d open-plugins ]; then
  at $OP_URL $OP_COMMIT open-plugins && git -C open-plugins apply --whitespace=nowarn "$HERE/$FOLDER/patches/open-plugins.patch"
fi
if [ ! -d $ENG_DIR ]; then
  git clone -q $ENG_URL $ENG_DIR && git -C $ENG_DIR checkout -q $ENG_COMMIT
  if [ $APP != prusa ]; then git -C $ENG_DIR apply "$HERE/$FOLDER/patches/muon3d-engine.patch"; echo "$ENG_STAMP" > $ENG_DIR.stamp; fi
fi
[ -f $ENG_DIR/orca/cmake/modules/Findlibnoise.cmake ] || git -C $ENG_DIR submodule update -q --init --depth 1 orca

# GUI-only library sources (hash-checked).
mkdir -p gdeps && cd gdeps
fetch() {  # url file sha256 dir
  [ -d "$4" ] && return
  [ -f "$2" ] || curl -sfL -o "$2" "$1"
  echo "$3  $2" | sha256sum -c - > /dev/null
  case $2 in *.zip) unzip -q "$2" ;; *) tar xf "$2" ;; esac
}
fetch https://github.com/openssl/openssl/releases/download/openssl-3.0.15/openssl-3.0.15.tar.gz openssl-3.0.15.tar.gz \
  23c666d0edf20f14249b3d8f0368acaee9ab585b09e1de82107c66e1f3ec9533 openssl-3.0.15
fetch https://curl.se/download/curl-8.10.1.tar.gz curl-8.10.1.tar.gz \
  d15ebab765d793e2e96db090f0e172d127859d78ca6f6391d7eafecfd894bbc0 curl-8.10.1
fetch https://github.com/opencv/opencv/archive/refs/tags/4.6.0.tar.gz opencv-4.6.0.tar.gz \
  1ec1cba65f9f20fe5a41fda1586e01c70ea0c9a6d7b67c9e13edf0cfe2239277 opencv-4.6.0
[ $BASE = orca ] && fetch https://github.com/google/draco/archive/refs/tags/1.5.7.zip draco-1.5.7.zip \
  27b72ba2d5ff3d0a9814ad40d4cb88f8dc89a35491c0866d952473f8f9416b77 draco-1.5.7
cd "$W"

# The engine's third-party libraries (Boost, oneTBB, CGAL, Eigen, ...), by the engine's own scripts, into /w/ow/prefix-mt.
# The scripts' smoke test reads cmake/modules (Findlibnoise, ...; it has no FindEigen3, so Eigen 5 is found by its own config) from the engine's own orca/
# submodule (Muon3D's OrcaSlicer fork), fetched above at the engine's pinned commit. The stamp is written only after the
# smoke test passes (initial-cache.cmake is written before it, so it cannot mark the step done).
CMD="export ORCA_WASM_ROOT=/w/ow ORCA_EMSDK=/emsdk VARIANT=mt; bash /w/$ENG_DIR/engine/deps/fetch-deps.sh && bash /w/$ENG_DIR/engine/deps/build-deps.sh && touch /w/ow/deps-ok"
[ -f ow/deps-ok ] || run

# Bambu Studio and PrusaSlicer include boost/stacktrace.hpp (Boost.Stacktrace, header-only; the engine's Boost build leaves it out).
# The GUI compiles it with BOOST_STACKTRACE_USE_NOOP (wasm has no unwinder), so the headers are all it needs.
# (-u: copied once; a copy every run gave the headers a new time and recompiled the four GUI files that include them)
if [ $BASE != orca ]; then
  CMD="cp -ru /w/ow/deps-src/boost-1.84.0/libs/stacktrace/include/boost/. /w/ow/prefix-mt/include/boost/"; step libs && run
fi
# PrusaSlicer: OpenSSL and curl, then the libraries only it uses (into /w/ow), its own Eigen 3.3.7 and OCCT 7.6.1,
# wxWidgets, then PrusaSlicer.
if [ $APP = prusa ]; then
  CMD="bash /w/browser-port/browser-build/build-gui-libraries.sh && bash /w/browser-port/browser-build/build-prusaslicer-libraries.sh | tee /w/pdeps.log && ! grep -q FAILED /w/pdeps.log"; step libs && run
  CMD="bash /w/browser-port/browser-build/build-eigen.sh"; [ -d prefix-eigen ] || run
  CMD="bash /w/browser-port/browser-build/build-occt-prusaslicer.sh"; [ -f prefix-occt/lib/cmake/opencascade/OpenCASCADEConfig.cmake ] || run
  CMD="bash /w/browser-port/browser-build/build-wxwidgets.sh"; if step wx; then run; cp $WX_DIR.stamp $WX_DIR.built; fi
  CMD="bash /w/browser-port/browser-build/build-slicer.sh | tee /w/pgui.run.log && grep -q BUILD-OK /w/pgui.run.log && ln -sfn ../../../prusa/resources /w/$OUT/resources && cp /w/browser-port/wxwidgets-web/js/wxwebview-sw.js /w/$OUT/"
  run -e TARGETS=PrusaSlicer
  echo "built: $W/$OUT/prusaslicer.html"; exit 0
fi

# The GUI-only libraries, OCCT, wxWidgets, then the slicer.
CMD="bash /w/browser-port/browser-build/build-gui-libraries.sh && bash /w/browser-port/browser-build/build-opencv.sh"; step libs && run
if [ $APP = bambu ]; then CMD="bash /w/browser-port/browser-build/build-gui-libraries-bambu.sh"; step libs && run; fi
# OCCT 7.6.0 (the version both slicers pin, with their 0001-OCCT-fix.patch) for STEP import: /w/occt/prefix-7.6.0, which
# browser-build/CMakeLists.txt reads at /occt.
CMD="OCCT_WORK=/w/occt SLICER_SRC=/w/$SRC_DIR bash /w/browser-port/shared/occt/build-occt.sh"
[ -f occt/prefix-7.6.0/lib/cmake/opencascade/OpenCASCADEConfig.cmake ] || run
CMD="bash /w/browser-port/browser-build/build-wxwidgets.sh"; if step wx; then run $WX_ENV; cp $WX_DIR.stamp $WX_DIR.built; fi
# The vendor presets bundle: one file under resources/b3d-bundle that the program's worker serves the preset files from,
# made from the (patched) profiles; the build preloads it. Rewritten on every run; its js and CMake lines are in browser-port/.
CMD="python3 /w/browser-port/browser-build/presets-bundle/write-presets-bundle.py /w"; run $BUNDLE_ENV
# Then what package.mjs reads next to the build: the slicer's resources/ (its web pages are fetched from the network)
# and the service worker that serves those pages to the in-tab browser. In the container: bgui/ is the container's.
# Bambu Studio's resources/images, web and hms come from browser-build/remove-maker-branding.py's copy (made at configure time into
# bgui/maker-free: no maker logo, no Bambu account sign-in, no store, no telemetry page), every other folder is the tree's.
# OrcaSlicer's maker-free image edits are in patches/orcaslicer.patch, so its resources/ is the tree's.
# Bambu Studio's Filament Manager tab is web/device_page/dist, a React bundle its CMake builds
# with pnpm (src/slic3r/GUI/DeviceWeb/CMakeLists.txt, target device_page_build) and copies to ${CMAKE_SOURCE_DIR}/resources:
# in this build the CMake root is browser-build/, so the copy misses the tree. Taken from where pnpm builds it instead;
# without it the tab asks the host for a page the package does not have. Same for 2.9's web/device_page_html (plain files,
# target device_page_html_build).
if [ $APP = bambu ]; then
  RES='rm -rf /w/bgui/resources && mkdir /w/bgui/resources && for r in /w/bambu/resources/*; do n=$(basename $r);
    if [ -d /w/bgui/maker-free/$n ]; then cp -r /w/bgui/maker-free/$n /w/bgui/resources/$n; else ln -s ../../bambu/resources/$n /w/bgui/resources/$n; fi; done &&
    cp -r /w/bambu/src/slic3r/GUI/DeviceWeb/device_page/dist /w/bgui/resources/web/device_page/dist &&
    cp -r /w/bambu/src/slic3r/GUI/DeviceWeb/DeviceWebHtml/web /w/bgui/resources/web/device_page_html'
elif [ $APP = creality ]; then
  # Creality Print's: a hard-linked copy of the tree's, its web pages kept on our host (no Creality cloud calls from the tab)
  RES="rm -rf /w/bgui/resources && cp -al /w/cp/resources /w/bgui/resources && python3 /w/browser-port/browser-build/web-pages-offline.py /w/bgui/resources"
else
  RES="ln -sfn ../$SRC_DIR/resources /w/bgui/resources"
fi
CMD="bash /w/browser-port/browser-build/build-slicer.sh && $RES && cp /w/browser-port/wxwidgets-web/js/wxwebview-sw.js /w/bgui/"
# The link runs every time, even when no object changed: the preloaded resources and presets bundle are not among
# its inputs (before, it ran every time anyway, because every run recompiled the GUI)
CMD="rm -f /w/bgui/$PROG.html && $CMD"
# Bambu Studio's maker-free copy (images, web, hms) is made by CMake's configure only, which a kept bgui/ does not run
# again: made again here every run, from today's tree, so a patched page or image is not shipped old
if [ $APP = bambu ]; then
  CMD="{ [ ! -d /w/bgui/maker-free ] || python3 /w/browser-port/browser-build/remove-maker-branding.py /w/bambu/resources /w/bgui/maker-free; } && $CMD"
fi
run -e TARGETS=$TARGET -v "$W/occt/prefix-7.6.0":/occt:ro
echo "built: $W/bgui/$PROG.html"
