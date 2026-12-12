FROM ghcr.io/extremscorner/libogc2:latest

ENV DEVKITPRO=/opt/devkitpro
ENV DEVKITPPC=${DEVKITPRO}/devkitPPC
ENV DEVKITRICE=/opt/devkitrice
ENV PATH=${DEVKITPRO}/tools/bin:${DEVKITPPC}/bin:${PATH}

# Pinned commits matching Not64 HEAD (d35a7a1, 2026-04-10)
ARG LIBOGC_RICE_REV=bbd897f5d6ed0bf222c94d09efafc67d4fab9d4a
ARG LIBOGC2_REV=87f847afc75c60f5c950026fdf6550b8c72eddad
ARG LIBFAT_REV=b81830c5cf9c071d63967f8b19f8559c6da78321

COPY toolchain/setup_libogc_rice.sh /tmp/setup_libogc_rice.sh
RUN chmod +x /tmp/setup_libogc_rice.sh \
    && /tmp/setup_libogc_rice.sh "${LIBOGC_RICE_REV}" "${LIBOGC2_REV}" "${LIBFAT_REV}" \
    && rm -f /tmp/setup_libogc_rice.sh

WORKDIR /src
