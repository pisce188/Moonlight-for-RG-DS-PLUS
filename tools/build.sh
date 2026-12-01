#!/bin/sh
# 在 fm-build 容器内跑：docker run --platform linux/arm64 -v "$PWD":/work/mlrgds fm-build:latest /work/mlrgds/tools/build.sh
set -e
ROOT=/work/mlrgds
cd "$ROOT"
mkdir -p build third_party/build

# 1. enet
cd third_party/moonlight-common-c
mkdir -p build
for f in enet/*.c; do
  gcc -O2 -fPIC -D_GNU_SOURCE -c "$f" -Ienet/include -o "build/enet_$(basename "$f" .c).o"
done
ar rcs build/libenet.a build/enet_*.o

# 2. moonlight-common-c
for f in src/*.c nanors/rs.c nanors/deps/obl/oblas_common.c nanors/deps/obl/oblas_lite.c; do
  gcc -O2 -fPIC -D_GNU_SOURCE -pthread -c "$f" -Ienet/include -Isrc -Inanors -Inanors/deps/obl \
    -o "build/mlc_$(basename "$f" .c).o"
done
ar rcs build/libmoonlight-common.a build/mlc_*.o

# 3. expat（手写 expat_config.h 在 third_party/expat/lib/）
cd "$ROOT/third_party/expat/lib"
for f in xmlparse.c xmlrole.c xmltok.c xcs.c random_dev_urandom.c random_getentropy.c; do
  gcc -O2 -fPIC -D_GNU_SOURCE -DHAVE_EXPAT_CONFIG_H -c "$f" -I. -I.. \
    -o "$ROOT/third_party/build/expat_$(basename "$f" .c).o"
done
ar rcs "$ROOT/third_party/build/libexpat.a" "$ROOT"/third_party/build/expat_*.o

# 4. libgamestream（已替换 curl 版 http.c，排除 avahi discover.c，uuid 用 compat 实现）
cd "$ROOT/third_party/gamestream"
INC="-I. -I../moonlight-common-c/src -I../h264bitstream -I../compat -I../expat/lib"
for f in client.c http.c mkcert.c sps.c xml.c; do
  gcc -O2 -fPIC -D_GNU_SOURCE -pthread -c "$f" $INC -o "../build/gs_$(basename "$f" .c).o"
done
gcc -O2 -fPIC -D_GNU_SOURCE -c ../h264bitstream/h264_nal.c $INC -o ../build/h264_nal.o
gcc -O2 -fPIC -D_GNU_SOURCE -c ../compat/uuid.c $INC -o ../build/uuid.o
ar rcs ../build/libgamestream.a ../build/gs_*.o ../build/h264_nal.o ../build/uuid.o

# 5. app
cd "$ROOT"
g++ -std=c++17 -O2 -Ithird_party/include -Ithird_party/include/SDL2 -Ithird_party/include/opus -Isrc \
  -Ithird_party/gamestream -Ithird_party/moonlight-common-c/src -Ithird_party/h264bitstream \
  -Ithird_party/compat -Ithird_party/expat/lib \
  src/main.cpp src/ui.cpp src/net.cpp src/config.cpp src/gs.cpp src/stream.cpp src/input.cpp src/audio.cpp \
  -Lthird_party/build -lgamestream -lmoonlight-common -lexpat \
  -Lthird_party/moonlight-common-c/build -lenet \
  -Lthird_party/devlibs -l:libSDL2-2.0.so.0 -l:libSDL2_ttf-2.0.so.0 -l:libfreetype.so.6 -l:libopus.so.0 \
  -lssl -lcrypto -lm -lpthread -Wl,--allow-shlib-undefined -o build/moonlight-rgds

echo "BUILD OK: $(ls -la build/moonlight-rgds)"
