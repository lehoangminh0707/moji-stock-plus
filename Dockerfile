# Reproducible XiaoZhi v2.6.0 build environment for Movecall Moji.
# The upstream build helper requires ESP-IDF >= 6.0.0; pin the known v6.0.2 image.
ARG IDF_IMAGE=espressif/idf:v6.0.2
FROM ${IDF_IMAGE}

SHELL ["/bin/bash", "-o", "pipefail", "-c"]
WORKDIR /workspace

# ffmpeg is used only at build time to generate/normalize embedded OGG/Opus assets.
RUN apt-get update && apt-get install -y --no-install-recommends ffmpeg && \
    rm -rf /var/lib/apt/lists/* && \
    git --version && python3 --version && \
    git config --system --add safe.directory '*'

COPY patch/ /opt/moji/
COPY build.sh /usr/local/bin/build-moji-smart-display
RUN chmod +x /usr/local/bin/build-moji-smart-display /opt/moji/apply_moji_smart_display.py /opt/moji/import_moji_voice_assets.sh

ENV SOURCE_TAG=v2.6.0 \
    SOURCE_DIR=/workspace/xiaozhi-esp32 \
    OUTPUT_DIR=/out \
    BOARD=movecall/moji-esp32s3 \
    BUILD_NAME="" \
    LANGUAGE=vi-VN \
    WAKE_WORD=wn9_alexa

ENTRYPOINT ["/bin/bash", "/usr/local/bin/build-moji-smart-display"]
