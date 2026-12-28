FROM ubuntu:26.04@sha256:d66b366dac61b575bee2aef07e9c26e8070096fbe84a3d4d3eb0da069b5d76db AS gawk

# This stage builds gawk 5.3.2 from source with the Worlds tracer in gawk/ built in.
# The tracer is active only when WORLDS_FD is set, so the exercise tests run gawk as usual.
ARG GAWK_VERSION=5.3.2
ARG GAWK_SHA256=f8c3486509de705192138b00ef2c00bbbdd0e84c30d5c07d23fc73a9dc4cc9cc

RUN apt-get update                                                              && \
    apt-get install --assume-yes --no-install-recommends                           \
        ca-certificates curl xz-utils gcc make patch libc6-dev                     \
        libmpfr-dev libgmp-dev libreadline-dev libsigsegv-dev

WORKDIR /build
RUN curl --fail --silent --show-error --location --output gawk.tar.xz             \
        "https://ftp.gnu.org/gnu/gawk/gawk-${GAWK_VERSION}.tar.xz"              && \
    echo "${GAWK_SHA256}  gawk.tar.xz" | sha256sum --check --strict             && \
    tar --extract --file gawk.tar.xz --strip-components 1

COPY gawk/ /worlds/

# Every .c file in gawk/ is built into gawk, and every .patch is applied to gawk's source.
RUN cp /worlds/*.c /worlds/*.h .                                                && \
    for patch in /worlds/*.patch; do                                               \
        if [ -f "$patch" ]; then patch --strip 1 --input "$patch"; fi;             \
    done                                                                        && \
    ./configure --prefix=/usr --libdir="/usr/lib/$(gcc -dumpmachine)"              \
        --disable-nls > /dev/null                                               && \
    objects="$(for file in /worlds/*.c; do basename "${file%.c}.o"; done | tr '\n' ' ')" && \
    make --silent --directory support                                           && \
    make --silent gawk am_gawk_OBJECTS="\$(am__objects_1) ${objects}"           && \
    strip gawk

FROM ubuntu:26.04@sha256:d66b366dac61b575bee2aef07e9c26e8070096fbe84a3d4d3eb0da069b5d76db

# gawk  5.3.2, built in the stage above in place of Ubuntu's binary
# jq   v1.8.1
# bats v1.13.0

RUN apt-get update                                                              && \
    apt-get install --assume-yes --no-install-recommends gawk jq bats locales   && \
    sed --in-place '/en_US.UTF-8/s/^# //g' /etc/locale.gen                      && \
    locale-gen                                                                  && \
    apt-get purge --auto-remove --assume-yes                                    && \
    apt-get clean                                                               && \
    rm --recursive --force /var/lib/apt/lists/*

COPY --from=gawk /build/gawk /usr/bin/gawk

ENV LANG=en_US.UTF-8
ENV LANGUAGE=en_US:en
ENV LC_ALL=en_US.UTF-8

WORKDIR /opt/test-runner
COPY . .
ENV BATS_RUN_SKIPPED=true
ENTRYPOINT ["/opt/test-runner/bin/run.sh"]
