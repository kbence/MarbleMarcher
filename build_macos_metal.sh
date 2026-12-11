#!/bin/bash
# Build Marble Marcher CE on macOS (Apple Silicon) with the Metal renderer.
# Result: build/MarbleMarcher (run it from inside build/).
set -euo pipefail
cd "$(dirname "$0")"

brew install cmake sfml@2 glm eigen glslang spirv-cross

# AntTweakBar 1.16 is not in Homebrew: fetch and build it as a static library
ATB=deps/AntTweakBar
if [ ! -f "$ATB/lib/libAntTweakBar.a" ]; then
	mkdir -p deps
	curl -sSL -o deps/atb.zip "https://sourceforge.net/projects/anttweakbar/files/AntTweakBar_116.zip/download"
	unzip -q -o deps/atb.zip -d deps
	# newer macOS GL headers declare these two with an extra const
	sed -i '' 's/const GLvoid\* \*indices, GLsizei primcount/const GLvoid* const *indices, GLsizei primcount/; s/const GLchar\* \*string, const GLint \*length/const GLchar* const *string, const GLint *length/' "$ATB/src/LoadOGLCore.h"
	mkdir -p "$ATB/src/obj"
	for f in TwColors TwFonts TwOpenGL TwOpenGLCore TwBar TwMgr LoadOGL LoadOGLCore; do
		clang++ -c -O2 -std=c++11 -fPIC -fno-strict-aliasing -D_MACOSX -ObjC++ -D__PLACEMENT_NEW_INLINE \
			-DGL_SILENCE_DEPRECATION -w -I"$ATB/include" "$ATB/src/$f.cpp" -o "$ATB/src/obj/$f.o"
	done
	ar rcs "$ATB/lib/libAntTweakBar.a" "$ATB"/src/obj/*.o
fi

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j "$(sysctl -n hw.ncpu)"
echo "Built. Run:  cd build && ./MarbleMarcher    (self-check: ./render_check)"
