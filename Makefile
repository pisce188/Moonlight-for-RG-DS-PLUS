# Moonlight RGDS — 交叉编译（zig 自带 glibc/musl 工具链）
# 产物：build/moonlight-rgds（aarch64 glibc 动态链接）

ZIG ?= /tmp/zig-npm/node_modules/@oven/zig/zig
TARGET ?= aarch64-linux-gnu.2.28
CXX := $(ZIG) c++

SRC := $(wildcard src/*.cpp)
OBJ := $(patsubst src/%.cpp,build/%.o,$(SRC))
BIN := build/moonlight-rgds

CXXFLAGS := -target $(TARGET) -O2 -std=c++17 -Wall -Wextra \
            -Ithird_party/include -Ithird_party/include/SDL2 -Isrc
LDFLAGS := -Lthird_party/devlibs \
           -l:libSDL2-2.0.so.0 -l:libSDL2_ttf-2.0.so.0 -l:libfreetype.so.6 \
           -lpthread

all: $(BIN)

$(BIN): $(OBJ)
	@mkdir -p build
	$(CXX) -target $(TARGET) $(OBJ) -o $@ $(LDFLAGS)

build/%.o: src/%.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f build/*.o $(BIN)

.PHONY: all clean
