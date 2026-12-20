CXX ?= g++
CXXFLAGS := -std=c++20 -O3 -Wall -Wextra
LDFLAGS := -lpthread

SRCS := src/main.cpp \
        src/core/guillotine.cpp \
        src/core/maxrects.cpp \
        src/core/optimizer.cpp \
        src/core/vision.cpp \
        src/core/impact.cpp \
        src/data/presets.cpp \
        src/server/http_server.cpp

ifeq ($(OS),Windows_NT)
  TARGET := cutzero.exe
  LDFLAGS := -static -lws2_32 -lpthread
else
  TARGET := cutzero
endif

.PHONY: all test benchmark run clean

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CXX) $(CXXFLAGS) $(SRCS) $(LDFLAGS) -o $(TARGET)

test: $(TARGET)
	./$(TARGET) --test

benchmark: $(TARGET)
	./$(TARGET) --benchmark

run: $(TARGET)
	./$(TARGET) --serve --port 8080

clean:
	rm -f cutzero cutzero.exe
