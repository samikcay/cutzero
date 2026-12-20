# Stage 1: Build standalone C++20 binary
FROM gcc:14-bookworm AS builder
WORKDIR /app
COPY src ./src
COPY Makefile ./
RUN g++ -std=c++20 -O3 -Wall -Wextra \
    src/main.cpp \
    src/core/guillotine.cpp \
    src/core/maxrects.cpp \
    src/core/optimizer.cpp \
    src/core/vision.cpp \
    src/core/impact.cpp \
    src/data/presets.cpp \
    src/server/http_server.cpp \
    -static-libstdc++ -static-libgcc -lpthread -o cutzero && \
    ./cutzero --test

# Stage 2: Minimal runtime image (~20 MB app payload)
FROM debian:bookworm-slim
WORKDIR /app
COPY --from=builder /app/cutzero ./cutzero
COPY web ./web

ENV PORT=8080
EXPOSE 8080

CMD ["./cutzero", "--serve", "--host", "0.0.0.0"]
