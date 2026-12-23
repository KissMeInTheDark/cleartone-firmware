# syntax=docker/dockerfile:1
FROM node:22-bookworm-slim AS web
WORKDIR /web
COPY flash/package*.json ./
RUN npm ci --no-audit --no-fund
COPY flash/*.js flash/index.html flash/style.css ./
RUN npm test && npm run build

FROM espressif/idf:v6.1.1 AS firmware
WORKDIR /source
COPY CMakeLists.txt VERSION dependencies.lock partitions.csv sdkconfig.defaults LICENSE NOTICE.md ./
COPY main/*.cpp main/*.hpp main/CMakeLists.txt main/idf_component.yml main/Kconfig.projbuild main/
COPY config/audio.ini config/
COPY tools/bundle.py tools/
COPY docs/flash.md docs/flash.en.md docs/
COPY --from=web /web/dist/ flash/dist/
SHELL ["/bin/bash", "-c"]
RUN . "$IDF_PATH/export.sh" && python tools/bundle.py --web-built

FROM scratch AS assets
COPY --from=firmware /source/dist/ /
