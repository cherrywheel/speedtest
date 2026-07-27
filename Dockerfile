FROM ubuntu:latest as builder

WORKDIR /tmp/src
COPY . .

RUN apt-get update && apt-get install -y \
    g++ \
    cmake \
    make \
    libcurl4-openssl-dev \
    libxml2-dev \
    libssl-dev \
    && cmake -B /tmp/build -S /tmp/src -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /tmp/build --target install

FROM ubuntu:latest
RUN apt-get update && apt-get install -y \
    libxml2 \
    libcurl4 \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

COPY --from=builder /usr/local/bin/SpeedTest /usr/local/bin/SpeedTest

ENTRYPOINT ["/usr/local/bin/SpeedTest"]
