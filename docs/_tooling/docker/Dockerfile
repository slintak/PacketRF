FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    g++ \
    cmake \
    ninja-build \
    doxygen \
    graphviz \
    python3 \
    python3-jinja2 \
    python3-pygments \
    patch \
    ghostscript \
    dvisvgm \
    texlive-latex-base \
    git \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /work
