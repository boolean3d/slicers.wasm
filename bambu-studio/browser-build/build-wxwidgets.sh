# The wasm wx port (Orca's wx 3.1.5 + the port, /w/owx) built for Orca's GUI, into /w/prefix6.
# Strings are wchar_t, as in the wx Orca ships on the desktop (no --enable-utf8): Orca's code is written for that.
# Everything Orca's GUI uses is switched on here, with the port's own backends: GL canvas (browser-port/wxwidgets-opengl),
# web view, tooltips and secret store (browser-port/wxwidgets-web); media control and web requests use wx's common code.
# b3d-emsdk:6.0.10, run from /w. JOBS = make jobs.
#
# Incremental: the build folder (${BDIR}) is kept between runs, so make recompiles only the wx files whose source or
# headers changed. configure runs again when its inputs change: its arguments, flags, the configure script or any
# template it fills (Makefile.in, which the wx patch edits for the port's source lists, setup.h.in, wx-config.in, ...;
# wx's Makefile does not remake itself). A configure that changes nothing recompiles nothing (setup.h keeps its time).
# Nothing here writes a file whose bytes did not change: the port's backends are copied into the tree only when they
# differ, setup.h is edited only when an edit is missing, and the install goes to a stage folder first, from which only
# the files whose bytes changed are copied into ${PFX}. So the installed headers keep their times, and the slicer's
# objects that include them (nearly all of its GUI: ~550 files) are not recompiled for a change that did not touch them.
# (Before: the build folder and ${PFX} were deleted every run; every header got a new time; the whole GUI recompiled.)
# RESUME (as in the other apps' wx scripts, here on by default): RESUME=0 deletes the build folder and ${PFX} first, as before.
set -e
SRCTREE=${SRCTREE:-owx}; BDIR=${BDIR:-bwx-bambu}; PFX=${PFX:-/w/prefix6}
FL="${FL:--O2 -pthread -fwasm-exceptions -sSUPPORT_LONGJMP=wasm -sWASM_LEGACY_EXCEPTIONS=1}"
cd /w
embuilder build zlib > /dev/null
# put <file> <dir|file>: copy only when the bytes differ (an unchanged file keeps its time)
put() { local d=$2; [ -d "$d" ] && d=$d/$(basename "$1"); cmp -s "$1" "$d" || cp -f "$1" "$d"; }
# the port's extra backends into the tree, and the edits that let wx use them
for f in /w/browser-port/wxwidgets-opengl/include/wx/wasm/glcanvas.h /w/browser-port/wxwidgets-web/include/wx/wasm/*.h; do put $f ${SRCTREE}/include/wx/wasm/; done
for f in /w/browser-port/wxwidgets-opengl/src/wasm/glcanvas.cpp /w/browser-port/wxwidgets-web/src/wasm/*.cpp /w/browser-port/wxwidgets-drawing/src/wasm/graphics.cpp; do put $f ${SRCTREE}/src/wasm/; done
grep -q WXWASM ${SRCTREE}/include/wx/glcanvas.h || sed -i 's|^#elif defined(__WXQT__)$|#elif defined(__WXWASM__)\n    #include "wx/wasm/glcanvas.h"\n#elif defined(__WXQT__)|' ${SRCTREE}/include/wx/glcanvas.h
# (the wx edits are already in patches/wxwidgets.patch)
# Expat for wxXML (wxRichTextCtrl needs it; Bambu builds wx with -DwxUSE_EXPAT=sys over its deps' expat). wx's
# builtin expat configure does not know the emscripten host, so wx's own copy is built with its CMake, as a dep.
GD=/w/ow/prefix-mt
if [ ! -f $GD/lib/libexpat.a ]; then
  rm -rf /w/gdeps/expat && mkdir -p /w/gdeps/expat && (cd /w/gdeps/expat && emcmake cmake /w/${SRCTREE}/src/expat/expat -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=$GD -DEXPAT_SHARED_LIBS=OFF -DEXPAT_BUILD_TOOLS=OFF -DEXPAT_BUILD_EXAMPLES=OFF -DEXPAT_BUILD_TESTS=OFF \
    -DEXPAT_BUILD_DOCS=OFF -DCMAKE_C_FLAGS="$FL" > cfg.log 2>&1 && emmake make -j${JOBS:-24} install > build.log 2>&1) || { tail -30 /w/gdeps/expat/*.log; exit 1; }
fi
export CFLAGS="$FL" CXXFLAGS="$FL" LDFLAGS="$FL -sERROR_ON_UNDEFINED_SYMBOLS=0 -L$GD/lib" CPPFLAGS="-I$GD/include"
CONF="--host=emscripten --prefix=${PFX} --with-cxx=17 --enable-universal \
  --disable-shared --without-libtiff --disable-xlocale \
  --with-libpng=builtin --with-zlib=sys --with-libjpeg=builtin --with-expat=sys --disable-xrc --with-regex=builtin \
  --disable-webview --disable-mediactrl --disable-stc"
# Other configure arguments or compile flags: wx's Makefile does not recompile its objects for those, so the build
# folder starts again from nothing (as every run did before); so does RESUME=0. A build folder without the stamp was
# made by this script before it kept its folder, with the arguments and flags above (unchanged since): it is kept.
FSTAMP=$(echo "$CONF|$CFLAGS|$LDFLAGS|$CPPFLAGS|$(emcc --version | head -1)" | sha256sum | cut -c1-16)
if [ "${RESUME:-1}" != 1 ] || { [ -f ${BDIR}/b3d-flags.stamp ] && [ "$(cat ${BDIR}/b3d-flags.stamp)" != "$FSTAMP" ]; }; then
  echo "wx: from scratch"; rm -rf ${BDIR} ${PFX}
fi
mkdir -p ${BDIR} ${PFX}; cd ${BDIR}; echo "$FSTAMP" > b3d-flags.stamp
# (and config.sub, which the wx patch edits, and this script: its setup.h edits below can only switch an option on, so a
# change to them starts from a fresh setup.h)
CSTAMP=$( { echo "$FSTAMP"; cat ../${SRCTREE}/configure ../${SRCTREE}/*.in ../${SRCTREE}/config.sub "$0"; } | sha256sum | cut -c1-16)
SETUP=$(ls -d lib/wx/include/*/wx/setup.h 2>/dev/null | head -1 || true)
if [ ! -f Makefile ] || [ ! -f "$SETUP" ] || [ "$(cat b3d-configure.stamp 2>/dev/null)" != "$CSTAMP" ]; then
  echo "wx: configure"
  # setup.h.before and how.before stay until configure's result is settled: a run stopped inside configure (which has
  # already rewritten the Makefile) leaves them, and the next run compares against what was there before, not the half
  [ -f setup.h.before ] || { [ -f "$SETUP" ] && cp -p "$SETUP" setup.h.before; }
  # how the Makefile compiles: its variables (less the object and header lists) and its recipes (less each one's
  # source file), so a flag a template change adds is seen, while a source added to a list is not a reason to recompile all
  how() { awk '/^[A-Za-z_][A-Za-z0-9_]* *[:+?]?=/ {v=$1; skip=(v ~ /(OBJECTS|HEADERS)$/)} /^[A-Za-z_][A-Za-z0-9_]* *[:+?]?=/ || cont {if (!skip) print v ": " $0; cont=/\\$/; next} /^\t/ {print}' Makefile |
    sed -E 's/ [^ ]+\.(cpp|c|cc|mm|m)$//' | sort -u; }
  [ -f how.before ] || { [ -f Makefile ] && how > how.before; }
  emconfigure ../${SRCTREE}/configure $CONF > configure.log 2>&1 || { tail -30 configure.log; exit 1; }
  if [ -f how.before ] && ! how | cmp -s - how.before; then
    echo "wx: the Makefile compiles differently now; every object again"; find . -maxdepth 1 \( -name '*.o' -o -name '*.d' \) -delete; rm -rf .deps
  fi
  # the archives are made again from the objects (seconds): an object a template change took out of a list would
  # otherwise stay in its archive, nothing being newer than it (unchanged bytes keep their time in ${PFX} below)
  rm -f lib/*.a
  echo "$CSTAMP" > b3d-configure.stamp; rm -f how.before
fi
# configure knows no wasm backends for these; the port has them (see above)
SETUP=$(ls -d lib/wx/include/*/wx/setup.h)
for f in TOOLTIPS SECRETSTORE WEBVIEW WEBREQUEST MEDIACTRL GLCANVAS OPENGL; do
  grep -q "^#define wxUSE_${f} 1" $SETUP || sed -i "s/^#define wxUSE_${f} .*/#define wxUSE_${f} 1/" $SETUP
  grep -q "^#define wxUSE_${f} 1" $SETUP || { echo "setup.h has no wxUSE_${f}"; exit 1; }
done
# a configure that wrote the same setup.h as before leaves its time as it was
if [ -f setup.h.before ]; then cmp -s setup.h.before $SETUP && touch -r setup.h.before $SETUP; rm -f setup.h.before; fi
emmake make -j${JOBS:-40} > make.log 2>&1 || { grep -n -A6 "error:" make.log | head -60; exit 1; }
# install into a stage folder; then copy into ${PFX} only what changed
STAGE=/w/${BDIR}.stage; rm -rf $STAGE
make install DESTDIR=$STAGE > install.log 2>&1
I=$STAGE${PFX}/include/wx-3.1/wx; L=$STAGE${PFX}/lib; S=/w/${SRCTREE}
# headers the univ install leaves out
cp -n $S/include/wx/generic/*.h $I/generic/
mkdir -p $I/generic/private && cp -n $S/include/wx/generic/private/*.h $I/generic/private/
cp -f $S/include/wx/wasm/*.h $I/wasm/
for h in glcanvas.h webview.h tooltip.h chkconf.h tglbtn.h univ/tglbtn.h; do cp -f $S/include/wx/$h $I/$h; done
# the stage into ${PFX}, all but the libraries (the extras below go into them first): only files whose bytes changed are
# rewritten, the rest keep their times
rsync -rlc --exclude='/lib/*.a' --out-format=%n $STAGE${PFX}/ ${PFX}/ > rsync-1.txt   # (set -e: a failed copy stops here)
N1=$(grep -vc '/$' rsync-1.txt || true)
# the extra backends and libraries (compiled against the installed wx-config and headers in ${PFX}, as before, so the
# header paths their asserts carry are the same; ccache makes repeats instant)
mkdir -p extra && cd extra
CXXF="$(${PFX}/bin/wx-config --cxxflags) -I$S/include $FL -DWXBUILDING -w"
em++ $CXXF -include /w/browser-port/wxwidgets-opengl/legacy-gl-shim.h -c $S/src/common/glcmn.cpp -o glcmn.o
em++ $CXXF -c $S/src/wasm/glcanvas.cpp -o glcanvas.o
emar rcs $L/libwx_wasmunivu_gl-3.1-emscripten.a glcmn.o glcanvas.o
for f in common/webview common/webviewarchivehandler common/webviewfshandler wasm/webview_wasm; do
  em++ $CXXF -c $S/src/$f.cpp -o wv_$(basename $f).o; done
emar rcs $L/libwx_wasmunivu_webview-3.1-emscripten.a wv_*.o
em++ $CXXF -c $S/src/common/mediactrlcmn.cpp -o media.o
emar rcs $L/libwx_wasmunivu_media-3.1-emscripten.a media.o
em++ $CXXF -c $S/src/common/webrequest.cpp -o webrequest.o
emar rcs $L/libwx_baseu_webrequest-3.1-emscripten.a webrequest.o
em++ $CXXF -c $S/src/wasm/tooltip.cpp -o tooltip.o
emar rs $L/libwx_wasmunivu_core-3.1-emscripten.a tooltip.o
# wxGraphicsContext on the 2D canvas (browser-port/wxwidgets-drawing; JavaScript side graphics-context.js)
em++ $CXXF -c $S/src/wasm/graphics.cpp -o graphics_wasm.o
emar rs $L/libwx_wasmunivu_core-3.1-emscripten.a graphics_wasm.o
em++ $CXXF -c $S/src/wasm/utils_wasm.cpp -o utils_wasm.o
em++ $CXXF -c $S/src/wasm/filedlg.cpp -o filedlg_wasm.o
emar rs $L/libwx_wasmunivu_core-3.1-emscripten.a utils_wasm.o filedlg_wasm.o
em++ $CXXF -c $S/src/wasm/secretstore.cpp -o secretstore.o
emar rs $L/libwx_baseu-3.1-emscripten.a secretstore.o
# then the libraries, the same way; files no longer installed are removed
rsync -rlc --delete --out-format=%n $STAGE${PFX}/ ${PFX}/ > rsync-2.txt
N2=$(grep -vc '/$' rsync-2.txt || true)
echo "wx: $((N1 + N2)) installed files changed"
ls ${PFX}/lib | tr '\n' ' '
