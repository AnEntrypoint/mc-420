ARG ALPINE=3.20@sha256:d9e853e87e55526f6b2917df91a2115c36dd7c696a35be12163d44e6e2a4b6bc
FROM alpine:${ALPINE}
RUN apk add --no-cache build-base cmake samurai pkgconf git ccache bash coreutils curl xz zstd tar file jq \
      alsa-lib-dev lilv lilv-dev lv2-dev zlib-dev linux-headers eudev-dev boost-dev \
      valgrind valgrind-dev perl python3 py3-numpy py3-scipy nodejs
