FROM python:3.12-slim

RUN apt-get update && apt-get install -y --no-install-recommends \
    g++ make cmake procps iproute2 curl \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY . /app

RUN cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j$(nproc)

EXPOSE 8080 9090

CMD ["./build/imgserver", "--disk", "/app/data/disk.img", "--disk-mb", "64", "--workers", "4", "--http-port", "8080", "--tcp-port", "9090", "--web-dir", "/app/web"]
