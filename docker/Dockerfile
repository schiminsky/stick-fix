# devkitA64 + libnx do master (o Atmosphere 1.12.x precisa de funcoes que o libnx 4.12.0 nao tem)
FROM devkitpro/devkita64:latest
RUN git clone --depth 1 https://github.com/switchbrew/libnx.git /tmp/libnx \
 && make -C /tmp/libnx -j$(nproc) install \
 && git -C /tmp/libnx log -1 --format=%h > /opt/devkitpro/libnx/REVISION \
 && rm -rf /tmp/libnx
