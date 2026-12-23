include ../../all/cores/cores.mk

# tg5050's toolchain has no KHR/khrplatform.h (its GLES2 headers include it):
# the Khronos header is vendored in all/cores/flycast_legacy/include. Its
# libGLESv2 is a stub whose symbols live in libmali, so link that too (the
# fork links with --no-undefined).
flycast_legacy_MAKE = CPATH=$(CURDIR)/../../all/cores/flycast_legacy/include make platform=arm64 ARCH=aarch64 TARGET_NAME=flycast_legacy HAVE_VULKAN=1 HAVE_OPENMP=0 CC_AS="$(CC)" GL_LIB="-lGLESv2 -lmali"

include ../../all/cores/Makefile
