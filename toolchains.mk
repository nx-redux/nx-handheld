# Toolchain images, pinned by multi-arch index digest. To update: run
# docker buildx imagetools inspect ghcr.io/loveretro/<plat>-toolchain:latest
# and copy its top-level Digest here. In its own file because the release
# workflow's cache keys hash it: a new image must rebuild every core and prebuilt.
TOOLCHAIN_IMAGE_tg5040=ghcr.io/loveretro/tg5040-toolchain@sha256:f131c6af64029a8723d0ce8d3c2682642f5f091b04714f6beedda9bec18477ab
TOOLCHAIN_IMAGE_tg5050=ghcr.io/loveretro/tg5050-toolchain@sha256:ed4aa21844feb84561abfeb05136c8a46f9c44d1d70c30f0984c11accb34a873
