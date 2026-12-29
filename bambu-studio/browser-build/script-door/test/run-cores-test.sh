#!/bin/bash
# Builds and runs the door's geometry test (cores_test.cpp) against a NATIVE build of Bambu Studio's libslic3r, the
# same 2.09.02.62 tree the browser build uses (patch series applied), configured with SLIC3R_GUI=OFF and built with
# `ninja libslic3r`. usage: bash run-cores-test.sh <that build directory>
# The compile flags are libslic3r's own (ninja's command for Emboss.cpp), so the test sees the program's headers as it does.
set -euo pipefail
BUILD=$(cd "${1:?the native libslic3r build directory}" && pwd)
HERE=$(cd "$(dirname "$0")" && pwd)
FONTS=$(cd "$HERE/../../../shared/fonts" && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "${OUT:?}"' EXIT
cmd=$(cd "$BUILD" && ninja -t commands src/libslic3r/CMakeFiles/libslic3r.dir/Emboss.cpp.o | tail -1)
# the same compiler and flags, this test as the source, an object of its own
SRC=$(echo "$cmd" | grep -o -- '-c [^ ]*Emboss.cpp' | sed 's#^-c ##; s#/libslic3r/Emboss.cpp##')
# this test, and what libslic3r's log needs from the program's slic3r/Utils (Http, BBLUtil) and nanosvg's code
objs=
for src in "$HERE/cores_test.cpp" "$HERE/nanosvg_impl.cpp" "$SRC/slic3r/Utils/Http.cpp" "$SRC/slic3r/Utils/BBLUtil.cpp"; do
  o="$OUT/$(basename "$src" .cpp).o"
  one=$(echo "$cmd" | sed -E "s# -o [^ ]+# -o $o#; s# -c [^ ]+# -c $src#; s# -MF [^ ]+##; s# -MD##; s# -MQ [^ ]+##; s# -MT [^ ]+##")
  (cd "$BUILD" && eval "$one -w")
  objs="$objs $o"
done
libs=$(cd "$BUILD" && find "$PWD/src" -name '*.a' | grep -v -e '/Shiny/' | sort)
# the static libraries twice over: they call each other in both directions
g++ -o "$OUT/t" $objs -Wl,--start-group $libs -Wl,--end-group \
  -lboost_log -lboost_thread -lboost_filesystem -lboost_system -lboost_locale -lboost_iostreams -lboost_chrono -lboost_regex \
  -ltbb -ltbbmalloc -lnlopt -lpng -ljpeg -lz -lexpat -lgmp -lmpfr -lfreetype -lassimp -ldraco /usr/lib/libnoise.so \
  -lopencv_core -lopencv_imgproc -lopencv_imgcodecs -lTKXCAF -lTKXDESTEP -lTKSTEP -lTKBRep -lTKMath -lTKernel -lTKG3d -lTKTopAlgo -lTKMesh -lTKLCAF -lTKXSBase -lTKShHealing -lTKCAF -lTKG2d -lTKGeomBase -lTKGeomAlgo -lTKBO -lTKPrim \
  -lcurl -lssl -lcrypto -lpthread -ldl
"$OUT/t" "$FONTS"
